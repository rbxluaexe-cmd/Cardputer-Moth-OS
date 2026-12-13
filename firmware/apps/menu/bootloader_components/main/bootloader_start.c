/*
 * JANUS second-stage bootloader.
 * Based on ESP-IDF's bootloader_start.c (Apache-2.0, Espressif Systems).
 * The only change: the boot partition is chosen from the RTC mailbox (jx_boot.h), not from otadata.
 *
 *   power-on / brown-out / bad mailbox  -> MENU (factory)
 *   software reset with mailbox.request -> that app
 *   wake from deep sleep                -> mailbox.sleeper
 *   any other reset (panic, WDT, ...)   -> MENU, with mailbox.crashed = mailbox.running
 * If the chosen image is invalid, IDF falls back to the factory app.
 */
#include <stdbool.h>
#include <string.h>
#include <sys/reent.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "bootloader_init.h"
#include "bootloader_utility.h"
#include "bootloader_common.h"
#include "soc/reset_reasons.h"
#include "jx_boot.h"

static const char *TAG = "janus";

static uint32_t mb_crc(const jx_mailbox_t *m)
{
    return esp_rom_crc32_le(0, (const uint8_t *)m, offsetof(jx_mailbox_t, crc));
}

static int app_to_index(uint8_t app)
{
    switch (app) {
        case JX_APP_SCHOOL: return 0;   // ota_0
        case JX_APP_STUDIO: return 1;   // ota_1
        default: return FACTORY_INDEX;  // menu
    }
}

static uint8_t choose(jx_mailbox_t *m, soc_reset_reason_t reason)
{
    bool valid = (m->magic == JX_MB_MAGIC) && (m->crc == mb_crc(m));
    if (reason == RESET_REASON_CHIP_POWER_ON || reason == RESET_REASON_SYS_BROWN_OUT || !valid) {
        memset(m, 0, sizeof(*m));
        m->magic = JX_MB_MAGIC;
        m->request = m->running = m->sleeper = m->crashed = JX_APP_NONE;
        return JX_APP_MENU;
    }
    uint8_t target = JX_APP_MENU;
    if (reason == RESET_REASON_CORE_DEEP_SLEEP) {
        if (m->sleeper != JX_APP_NONE) target = m->sleeper;
        m->sleeper = JX_APP_NONE;
    } else if ((reason == RESET_REASON_CORE_SW || reason == RESET_REASON_CPU0_SW) && m->request != JX_APP_NONE) {
        target = m->request;  // planned switch / restart
    } else if (m->running != JX_APP_NONE &&
               reason != RESET_REASON_CORE_USB_JTAG && reason != RESET_REASON_CORE_USB_UART) {
        // Unplanned: software reset without a request (panic) or a watchdog.
        // A USB reset (esptool / PC app) is deliberate, so it is not counted as a crash.
        m->crashed = m->running;
        if (m->crash_count < 255) m->crash_count++;
    }
    m->request = JX_APP_NONE;
    if (target != JX_APP_MENU) m->crashed = JX_APP_NONE;
    return target;
}

void __attribute__((noreturn)) call_start_cpu0(void)
{
    bootloader_state_t bs = {0};

    if (bootloader_init() != ESP_OK) {
        bootloader_reset();
    }

    jx_mailbox_t *m = (jx_mailbox_t *)bootloader_common_get_rtc_retain_mem()->custom;
    soc_reset_reason_t reason = esp_rom_get_reset_reason(0);
    uint8_t target = choose(m, reason);
    m->last_reset = (uint8_t)reason;
    m->booted = target;
    m->boot_count++;
    m->running = JX_APP_NONE;  // the app sets this when it starts
    m->crc = mb_crc(m);
    ESP_LOGI(TAG, "reset=%d -> %s", (int)reason,
             target == JX_APP_SCHOOL ? "SCHOOL" : target == JX_APP_STUDIO ? "STUDIO" : "MENU");

    if (!bootloader_utility_load_partition_table(&bs)) {
        ESP_LOGE(TAG, "load partition table error!");
        bootloader_reset();
    }
    // Tries the chosen index; on an invalid image IDF walks back to the factory app.
    bootloader_utility_load_boot_image(&bs, app_to_index(target));
}

#if CONFIG_LIBC_NEWLIB
struct _reent *__getreent(void)
{
    return _GLOBAL_REENT;
}
#endif
