// USB drive mode, the hardware half. See drive_usb.h.
//
// What this relies on (ESP32-S3, ESP-IDF v5.5.6, espressif/esp_tinyusb 3.0.x):
//  1. PHY hand-over. tinyusb_driver_install() -> usb_new_phy(OTG, internal PHY) sets RTC_CNTL_USB_CONF
//     SW_HW_USB_PHY_SEL = 1 and SW_USB_PHY_SEL = 1: the chip's one internal USB PHY is now wired to the USB-OTG
//     controller (TinyUSB) instead of the USB-Serial-JTAG (USJ) console. The PC sees COM7 go away and the drive
//     arrive.
//  2. Getting COM7 back. Measured on the device 2026-12-12, all FAILED to bring COM7 back (only a power cycle did):
//       - routing the PHY back with the IDF helpers, then esp_restart();
//       - the same, then a 1 s deep sleep;
//       - writing RTC_CNTL_USB_CONF = 0 (its documented reset value) - done at every menu boot, this even killed
//         COM7 after a plain esptool flash, whose reset leaves that register non-zero.
//     RTC_CNTL_USB_CONF lives in the RTC domain, which esp_restart() and deep sleep keep. What a power cycle does
//     and those do not is reset the RTC domain, after which the boot ROM sets the USB up from scratch. The RTC
//     watchdog can do that reset itself (stage action RESET_RTC). So leaving drive mode = hard_hop(): save what
//     must survive (clock, target system, IO counters) to NVS, detach from the PC, RTC-watchdog reset. The menu
//     boots (the bootloader takes that reset for a crash), finish_hop() restores the clock and switches on to the
//     system the user came from. NOT YET VERIFIED ON THE DEVICE (2026-12-13): see docs/dev/PROGRESS.md.
//  3. Safety net: if a crash during drive mode left the PHY with OTG, the next menu boot sees SW_HW_USB_PHY_SEL = 1
//     and SW_USB_PHY_SEL = 1 (nothing else sets both) and does the same hard hop. Any other value is left alone.
//  4. While TinyUSB owns the PHY, nothing may wait on the console: ESP-IDF logging is set to NONE (the console's
//     writers also skip when the USJ sees no PC). TinyUSB's own debug printf is compiled out (DEBUG_LEVEL 0).
//  5. The card stays initialised by jx_hal (sdmmc_card_t over SPI2); only the VFS/FatFs layer is removed, so the
//     firmware cannot touch the FAT while the PC owns it. esp_tinyusb's MSC storage reads/writes whole sectors with
//     sdmmc_read_sectors / sdmmc_write_sectors (it works with an SDSPI card: same sdmmc_card_t API). Its
//     "auto mount to the app" is switched off and do_not_format is set, so it never mounts or formats anything.
#include "drive_usb.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_rom_sys.h"
#include "esp_vfs_fat.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "ff.h"
#include "sdmmc_cmd.h"
#include "soc/rtc_cntl_struct.h"
#include "hal/wdt_hal.h"
#include "tinyusb.h"
#include "tinyusb_msc.h"
#include "jx_hal.h"
#include "jx_core.h"
#include "jx_boot.h"

extern const char start_here_txt_start[] asm("_binary_start_here_txt_start");  // EMBED_TXTFILES: NUL-terminated

namespace drive {

namespace {

const char *const kDir = "/sd/JANUS";
const char *const kAppDir = "/sd/JANUS/PC app";
const char *const kFile = "/sd/JANUS/START HERE.txt";
const char *const kTmp = "/sd/JANUS/START HERE.tmp";
// A START HERE.txt whose first line starts with this is ours and may be rewritten. The lead's start_here.txt
// begins with this line; a user who changes that first line keeps their copy.
const char kMarker[] = "JANUS START HERE";

tinyusb_msc_storage_handle_t s_storage;
bool s_started;
std::atomic<bool> s_attached{false}, s_suspended{false}, s_ejected{false};
std::atomic<uint32_t> s_read_ms{0}, s_write_ms{0};
std::atomic<bool> s_read_any{false}, s_write_any{false};

uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

void on_usb_event(tinyusb_event_t *ev, void *)
{
    switch (ev->id) {
        case TINYUSB_EVENT_ATTACHED:  // SET_CONFIGURATION from the PC
            s_attached = true;
            s_suspended = false;
            break;
        case TINYUSB_EVENT_DETACHED:  // unplugged or deconfigured: a new attach starts fresh
            s_attached = false;
            s_suspended = false;
            s_ejected = false;
            break;
        case TINYUSB_EVENT_SUSPENDED: s_suspended = true; break;
        case TINYUSB_EVENT_RESUMED: s_suspended = false; break;
    }
}

void on_msc_event(tinyusb_msc_storage_handle_t, tinyusb_msc_event_t *, void *) {}  // never mounts to the app

// An esp_restart() while drive mode runs (a system switch from somewhere) would keep the PHY with OTG: hop instead.
void shutdown_handler()
{
    jx_mailbox_t *m = jx_boot_mailbox();
    hard_hop(m->request != JX_APP_NONE ? (jx_app_t)m->request : JX_APP_MENU);
}

}  // namespace

void save_io_stats();
void card_io_init();

jx_app_t last_system_app()
{
    int def = jx::settings::get_i("def_sys", 0);  // 0 = whichever was used last (same rule as the boot menu)
    if (def == 0) def = jx::settings::get_i("last_sys", 1);
    return def == 2 ? JX_APP_STUDIO : JX_APP_SCHOOL;
}

namespace {

// Compares the file at `f` (already positioned at 0) with `want` of length n. True if identical.
bool same_content(FILE *f, const char *want, size_t n)
{
    char buf[256];
    size_t at = 0;
    for (;;) {
        size_t r = fread(buf, 1, sizeof buf, f);
        if (r == 0) break;
        if (at + r > n || memcmp(buf, want + at, r) != 0) return false;
        at += r;
    }
    return at == n;
}

}  // namespace

bool phy_left_with_otg()
{
    return RTCCNTL.usb_conf.sw_hw_usb_phy_sel && RTCCNTL.usb_conf.sw_usb_phy_sel;
}

void hard_hop(jx_app_t target)
{
    save_io_stats();
    jx::clock::carry_save();
    jx::settings::set_i("hop_to", (int32_t)target);
    jx::hal::led_set(0, 0, 0);
    jx::hal::display_sleep(true);
    if (s_started) {
        tud_disconnect();               // the PC sees the drive unplugged now, not at the reset
        vTaskDelay(pdMS_TO_TICKS(300)); // lets a sector write in flight finish
    }
    // RTC watchdog, stage 0 = reset the main system AND the RTC domain (what a power cycle does to the USB setup).
    wdt_hal_context_t rwdt = RWDT_HAL_CONTEXT_DEFAULT();
    wdt_hal_init(&rwdt, WDT_RWDT, 0, false);
    wdt_hal_write_protect_disable(&rwdt);
    wdt_hal_config_stage(&rwdt, WDT_STAGE0, 10000, WDT_STAGE_ACTION_RESET_RTC);  // ~70 ms on the RC slow clock
    wdt_hal_enable(&rwdt);
    wdt_hal_write_protect_enable(&rwdt);
    for (;;) esp_rom_delay_us(1000);
}

bool finish_hop()
{
    int32_t to = jx::settings::get_i("hop_to", 0);
    if (to == 0) return false;
    jx::settings::set_i("hop_to", 0);
    jx_mailbox_t *m = jx_boot_mailbox();  // the bootloader counted the watchdog reset as a menu crash: undo that
    m->crashed = JX_APP_NONE;
    m->crash_count = 0;
    jx_boot_commit();
    if (to == JX_APP_MENU) return true;  // stay in the boot menu
    jx_boot_switch((jx_app_t)to, 0, 0);  // the clock is back (clock::init), so a plain restart keeps it
}

bool card_info(CardInfo *out)
{
    if (jx::hal::sd_state() != jx::hal::SdState::Mounted) return false;
    auto *card = (sdmmc_card_t *)jx::hal::sd_card_handle();
    if (!card) return false;
    out->bytes = (uint64_t)card->csd.capacity * (uint64_t)card->csd.sector_size;
    memset(out->name, 0, sizeof out->name);
    memcpy(out->name, card->cid.name, sizeof out->name - 1);  // CID name: up to 7 chars, may lack a NUL
    return true;
}

bool write_start_here()
{
    if (jx::hal::sd_state() != jx::hal::SdState::Mounted) return false;
    mkdir(kDir, 0777);     // EEXIST is fine (FAT names are case-insensitive: an existing "janus" is reused)
    mkdir(kAppDir, 0777);
    struct stat st;
    bool ok = stat(kDir, &st) == 0 && stat(kAppDir, &st) == 0;

    const char *text = start_here_txt_start;
    size_t n = strlen(text);
    if (stat(kFile, &st) == 0) {
        FILE *f = fopen(kFile, "rb");
        if (!f) return false;
        char head[64] = {};
        size_t r = fread(head, 1, sizeof head - 1, f);
        const char *p = head;
        if (r >= 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;  // UTF-8 BOM
        bool ours = strncmp(p, kMarker, sizeof kMarker - 1) == 0;
        bool same = false;
        if (ours && (size_t)st.st_size == n) {
            fseek(f, 0, SEEK_SET);
            same = same_content(f, text, n);
        }
        fclose(f);
        if (!ours || same) return ok;  // the user's own copy, or already up to date: never write
    }
    // Write a temporary file, then swap it in: a cut-off write never leaves a half file behind under the real name.
    FILE *f = fopen(kTmp, "wb");
    if (!f) return false;
    bool w = fwrite(text, 1, n, f) == n;
    w = fflush(f) == 0 && w;
    w = fsync(fileno(f)) == 0 && w;
    w = fclose(f) == 0 && w;
    if (!w) { remove(kTmp); return false; }
    remove(kFile);  // FAT rename() does not replace an existing file
    if (rename(kTmp, kFile) != 0) { remove(kTmp); return false; }
    return ok;
}

bool release_vfs()
{
    auto *card = (sdmmc_card_t *)jx::hal::sd_card_handle();
    if (!card) return false;
    // Same steps as esp_vfs_fat_sdcard_unmount(), minus the SDSPI device removal and free(card): the card stays
    // initialised for raw sectors. Open files (if any) become invalid; drive_screen stops sound playback first.
    BYTE pdrv = ff_diskio_get_pdrv_card(card);
    if (pdrv != 0xFF) {
        char drv[3] = {(char)('0' + pdrv), ':', 0};
        f_mount(nullptr, drv, 0);
        ff_diskio_unregister(pdrv);
    }
    esp_err_t e = esp_vfs_fat_unregister_path("/sd");
    return pdrv != 0xFF && e == ESP_OK;
}

esp_err_t start_usb()
{
    if (s_started) return ESP_OK;
    auto *card = (sdmmc_card_t *)jx::hal::sd_card_handle();
    if (!card) return ESP_ERR_INVALID_STATE;

    // The console port leaves with the PHY: from here on nothing may log (see point 4 at the top).
    esp_log_level_set("*", ESP_LOG_NONE);

    card_io_init();  // card lock + raw SPI device for recovering a stuck card

    tinyusb_msc_driver_config_t mcfg = {};
    mcfg.user_flags.auto_mount_off = 1;  // never mount the card's FAT for the firmware (eject / unplug included)
    mcfg.callback = on_msc_event;
    esp_err_t err = tinyusb_msc_install_driver(&mcfg);
    if (err != ESP_OK) return err;

    tinyusb_msc_storage_config_t scfg = {};
    scfg.medium.card = card;
    scfg.fat_fs.base_path = (char *)"/usbsd";  // unused (never mounted to the app); not /data, which is ours
    scfg.fat_fs.do_not_format = true;          // user rule: never format the card
    scfg.mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB;
    err = tinyusb_msc_new_storage_sdmmc(&scfg, &s_storage);
    if (err != ESP_OK) return err;

    // Registered before the PHY moves, so every esp_restart() from now on hands it back cleanly.
    esp_register_shutdown_handler(shutdown_handler);

    tinyusb_config_t cfg = {};
    cfg.port = TINYUSB_PORT_FULL_SPEED_0;
    cfg.phy.skip_setup = false;  // let esp_tinyusb take the internal PHY (this is the hand-over)
    cfg.phy.self_powered = false;
    cfg.phy.vbus_monitor_io = -1;
    cfg.task.size = 4096;
    cfg.task.priority = 5;
    cfg.task.xCoreID = 1;  // the UI loop runs on core 0
    cfg.event_cb = on_usb_event;
    err = tinyusb_driver_install(&cfg);
    if (err != ESP_OK) return err;
    s_started = true;
    return ESP_OK;
}

bool usb_started() { return s_started; }

Link link()
{
    if (!s_started) return Link::Off;
    if (s_ejected) return Link::Ejected;
    if (!s_attached) return Link::Waiting;
    if (s_suspended) return Link::Suspended;
    return Link::Connected;
}

uint32_t ms_since_read() { return s_read_any ? now_ms() - s_read_ms : UINT32_MAX; }
uint32_t ms_since_write() { return s_write_any ? now_ms() - s_write_ms : UINT32_MAX; }

void leave() { hard_hop(last_system_app()); }

}  // namespace drive

// ============================ TinyUSB MSC callbacks (the ones esp_tinyusb leaves to us) ============================
// esp_tinyusb's tinyusb_msc.c owns read10/write10/capacity/start_stop/scsi. The callbacks below have only weak
// stubs in TinyUSB, so these definitions win. They run in the TinyUSB task.
extern "C" {

// Name shown by the PC (device manager / disk utility).
uint32_t tud_msc_inquiry2_cb(uint8_t lun, scsi_inquiry_resp_t *r, uint32_t bufsize)
{
    (void)lun;
    (void)bufsize;
    memcpy(r->vendor_id, "JANUS   ", 8);
    memcpy(r->product_id, "Cardputer SD    ", 16);
    memcpy(r->product_rev, "1.0 ", 4);
    return sizeof(scsi_inquiry_resp_t);
}

void tud_msc_read10_complete_cb(uint8_t)
{
    drive::s_read_ms = drive::now_ms();
    drive::s_read_any = true;
}

void tud_msc_write10_complete_cb(uint8_t)
{
    drive::s_write_ms = drive::now_ms();
    drive::s_write_any = true;
}

// Every other SCSI command ends here, START STOP UNIT included: that is how an eject is seen.
void tud_msc_scsi_complete_cb(uint8_t lun, uint8_t const cmd[16])
{
    (void)lun;
    if (cmd[0] == SCSI_CMD_START_STOP_UNIT) {
        bool start = cmd[4] & 0x01, load_eject = cmd[4] & 0x02;
        // An eject sticks until drive mode ends or the cable is replugged (DETACHED). Measured 2026-12-12: honouring
        // a later LOAD let Windows see the medium come back again and again, and AutoPlay popped up every time.
        if (load_eject && !start) drive::s_ejected = true;
    }
}

// After an eject the drive must report "no medium", or Windows/macOS may mount it again. esp_tinyusb defines
// tud_msc_test_unit_ready_cb itself, so the linker redirects TinyUSB's call here (-Wl,--wrap, see CMakeLists.txt)
// and we pass through to esp_tinyusb's version while not ejected.
bool __real_tud_msc_test_unit_ready_cb(uint8_t lun);
bool __wrap_tud_msc_test_unit_ready_cb(uint8_t lun)
{
    if (drive::s_ejected) {
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3A, 0x00);  // MEDIUM NOT PRESENT
        return false;
    }
    return __real_tud_msc_test_unit_ready_cb(lun);
}

}  // extern "C"

// ============================ card IO: one lock, recovery, retries (linker --wrap, see CMakeLists.txt) =============
// Measured 2026-12-12/13: a 1.8 MB copy had its last 650 KB missing (0xFF) while Windows said OK; the next session
// counted 12 writes / 6 write retries / 2 failed writes, then 34690 read retries / 11563 failed reads (each failed
// read failed all 3 tries; last error 0x107 timeout) and Windows aborted the copy ("wrong diskette").
// Reading of ESP-IDF's sdspi_host.c: a multi-block write (CMD25) that fails part-way returns without sending the
// Stop Tran token, so the card keeps waiting for data blocks and ignores every command after it: one failed write
// turns every later access into a timeout - exactly that pattern. So, on any failure: send the Stop Tran token by
// hand (raw SPI device on the same bus, slow clock, CS by GPIO like sdspi does), wait for the card to finish, init
// the card again (CMD0...), then retry. All card access goes through one mutex. Counters are saved to NVS when
// drive mode ends: drv_wr, drv_wretry, drv_werr, drv_rretry, drv_rerr, drv_elast (last esp_err_t), drv_wfirst
// (esp_err_t of the first failed write), drv_recov (recoveries), drv_recfail (recoveries that failed).
namespace drive {
std::atomic<uint32_t> s_writes{0}, s_wretry{0}, s_werr{0}, s_rretry{0}, s_rerr{0}, s_recov{0}, s_recfail{0};
std::atomic<int32_t> s_elast{0}, s_wfirst{0};
static SemaphoreHandle_t s_card_lock;
static spi_device_handle_t s_raw;

void save_io_stats()
{
    jx::settings::set_i("drv_wr", (int32_t)s_writes.load());
    jx::settings::set_i("drv_wretry", (int32_t)s_wretry.load());
    jx::settings::set_i("drv_werr", (int32_t)s_werr.load());
    jx::settings::set_i("drv_rretry", (int32_t)s_rretry.load());
    jx::settings::set_i("drv_rerr", (int32_t)s_rerr.load());
    jx::settings::set_i("drv_elast", s_elast.load());
    jx::settings::set_i("drv_wfirst", s_wfirst.load());
    jx::settings::set_i("drv_recov", (int32_t)s_recov.load());
    jx::settings::set_i("drv_recfail", (int32_t)s_recfail.load());
}

void card_io_init()
{
    if (!s_card_lock) s_card_lock = xSemaphoreCreateMutex();
    if (!s_raw) {
        spi_device_interface_config_t dc = {};
        dc.clock_speed_hz = 400 * 1000;
        dc.mode = 0;
        dc.spics_io_num = -1;  // CS is a GPIO, driven by hand (as sdspi does)
        dc.queue_size = 1;
        if (spi_bus_add_device(SPI2_HOST, &dc, &s_raw) != ESP_OK) s_raw = nullptr;
    }
}

static uint8_t raw_byte(uint8_t out)
{
    spi_transaction_t t = {};
    t.length = 8;
    t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
    t.tx_data[0] = out;
    if (spi_device_polling_transmit(s_raw, &t) != ESP_OK) return 0;
    return t.rx_data[0];
}

// Card stuck in a multi-block write (or any odd state): Stop Tran token, wait until not busy, then init again.
static bool recover(sdmmc_card_t *card)
{
    s_recov++;
    if (s_raw) {
        gpio_set_level((gpio_num_t)jx::hal::pin::SD_CS, 0);
        raw_byte(0xFD);  // Stop Tran: ends a CMD25 the card is still in
        raw_byte(0xFF);
        int64_t until = esp_timer_get_time() + 600 * 1000;  // busy (MISO low) while the card programs
        while (raw_byte(0xFF) != 0xFF && esp_timer_get_time() < until) {}
        gpio_set_level((gpio_num_t)jx::hal::pin::SD_CS, 1);
        for (int i = 0; i < 4; i++) raw_byte(0xFF);
    }
    bool ok = sdmmc_card_init(&card->host, card) == ESP_OK;
    if (!ok) s_recfail++;
    return ok;
}
}  // namespace drive

extern "C" {
esp_err_t __real_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t start, size_t n);
esp_err_t __real_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t start, size_t n);

// Before card_io_init() (normal menu use, START HERE.txt) these pass straight through: FatFs has its own lock.
esp_err_t __wrap_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t start, size_t n)
{
    if (!drive::s_card_lock) return __real_sdmmc_write_sectors(card, src, start, n);
    xSemaphoreTake(drive::s_card_lock, portMAX_DELAY);
    drive::s_writes++;
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < 3; i++) {
        e = __real_sdmmc_write_sectors(card, src, start, n);
        if (e == ESP_OK) break;
        if (drive::s_wfirst.load() == 0) drive::s_wfirst = e;
        drive::s_wretry++;
        drive::s_elast = e;
        drive::recover(card);
    }
    if (e != ESP_OK) drive::s_werr++;
    xSemaphoreGive(drive::s_card_lock);
    return e;
}

esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t start, size_t n)
{
    if (!drive::s_card_lock) return __real_sdmmc_read_sectors(card, dst, start, n);
    xSemaphoreTake(drive::s_card_lock, portMAX_DELAY);
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < 3; i++) {
        e = __real_sdmmc_read_sectors(card, dst, start, n);
        if (e == ESP_OK) break;
        drive::s_rretry++;
        drive::s_elast = e;
        drive::recover(card);
    }
    if (e != ESP_OK) drive::s_rerr++;
    xSemaphoreGive(drive::s_card_lock);
    return e;
}
}  // extern "C"
