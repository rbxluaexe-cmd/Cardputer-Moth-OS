#include "jx_console.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_app_desc.h"
#include "jx_hal.h"
#include "jx_boot.h"
#include "esp_log.h"
#include "link.h"

namespace jx::console {

struct Cmd { const char *name; const char *help; Handler fn; };
static Cmd s_cmds[48];
static int s_ncmds;
static SemaphoreHandle_t s_out;

void add(const char *name, const char *help, Handler fn)
{
    for (int i = 0; i < s_ncmds; i++)
        if (strcmp(s_cmds[i].name, name) == 0) { s_cmds[i] = {name, help, fn}; return; }
    if (s_ncmds < (int)(sizeof(s_cmds) / sizeof(s_cmds[0]))) s_cmds[s_ncmds++] = {name, help, fn};
}

// ESP-IDF log lines go through the output mutex too, so they never land inside a reply line or a binary frame
// of the PC link. A line logged by the task that holds the mutex (mid-frame) is dropped, and so is one that would
// wait more than 500 ms (a long frame is going out): the UI must not stall on a log line.
static void (*volatile s_log_tap)(const char *line);

void set_log_tap(void (*fn)(const char *line)) { s_log_tap = fn; }

static int log_vprintf(const char *fmt, va_list ap)
{
    if (auto tap = s_log_tap) {
        if (!xPortInIsrContext()) {
            char line[96];
            va_list cp;
            va_copy(cp, ap);
            vsnprintf(line, sizeof line, fmt, cp);
            va_end(cp);
            tap(line);
        }
    }
    if (!s_out || xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return vprintf(fmt, ap);
    if (xSemaphoreGetMutexHolder(s_out) == xTaskGetCurrentTaskHandle()) return 0;
    if (xSemaphoreTake(s_out, pdMS_TO_TICKS(500)) != pdTRUE) return 0;
    int r = vprintf(fmt, ap);
    fflush(stdout);
    xSemaphoreGive(s_out);
    return r;
}

void reply(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    xSemaphoreTake(s_out, portMAX_DELAY);
    printf("%s\n", buf);
    fflush(stdout);
    xSemaphoreGive(s_out);
}

// ---- base64 blob streaming ----
static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static uint8_t s_pend[3];
static int s_npend, s_linelen;

static void emit4(const uint8_t *b, int n)
{
    char o[4];
    uint32_t v = (b[0] << 16) | ((n > 1 ? b[1] : 0) << 8) | (n > 2 ? b[2] : 0);
    o[0] = kB64[(v >> 18) & 63];
    o[1] = kB64[(v >> 12) & 63];
    o[2] = n > 1 ? kB64[(v >> 6) & 63] : '=';
    o[3] = n > 2 ? kB64[v & 63] : '=';
    fwrite(o, 1, 4, stdout);
    s_linelen += 4;
    if (s_linelen >= 76) { fputc('\n', stdout); s_linelen = 0; }
}

void blob_begin(const char *tag, const char *meta)
{
    xSemaphoreTake(s_out, portMAX_DELAY);
    printf("\n@@%s %s\n", tag, meta ? meta : "");
    s_npend = 0;
    s_linelen = 0;
}

void blob_chunk(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    while (len--) {
        s_pend[s_npend++] = *p++;
        if (s_npend == 3) { emit4(s_pend, 3); s_npend = 0; }
    }
}

void blob_end()
{
    if (s_npend) emit4(s_pend, s_npend);
    s_npend = 0;
    printf("\n@@END\n");
    fflush(stdout);
    xSemaphoreGive(s_out);
}

void send_blob(const char *tag, const char *meta, const void *data, size_t len)
{
    blob_begin(tag, meta);
    blob_chunk(data, len);
    blob_end();
}

// ---- built-in commands ----
static void cmd_help(int, char **)
{
    for (int i = 0; i < s_ncmds; i++) reply("  %-10s %s", s_cmds[i].name, s_cmds[i].help);
    reply("ok");
}

static void cmd_stat(int, char **)
{
    auto b = jx::hal::battery_read();
    auto *m = jx_boot_mailbox();
    reply("ok app=%s ver=%s up=%lus heap=%u min=%u largest=%u frames=%lu bat=%umV/%u%% usb=%d sd=%s cstack=%u",
          jx_app_name((jx_app_t)m->running), esp_app_get_description()->version,
          (unsigned long)(esp_timer_get_time() / 1000000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
          (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned long)jx::hal::display_frames(),
          b.mv, b.percent, b.usb, jx::hal::sd_state_text(),
          (unsigned)uxTaskGetStackHighWaterMark(nullptr));  // console task: bytes of stack never used so far
}

// Stack never used so far by every task that may exist (ours and ESP-IDF's): the numbers to right-size stacks with.
// Run it after using the apps that load each task (music for mp3dec, Lab for nimble_host, a game for game).
static void cmd_tasks(int, char **)
{
    static const char *const kNames[] = {"main", "console", "kbd", "sound", "mp3dec", "late", "busy", "luau", "code",
                                         "game", "lab", "IDLE0", "IDLE1", "Tmr Svc", "esp_timer", "ipc0", "ipc1",
                                         "sys_evt", "tiT", "wifi", "nimble_host", "btController", "usbd"};
    for (const char *n : kNames) {
        TaskHandle_t h = xTaskGetHandle(n);
        if (h) reply("  %-12s free %5u B", n, (unsigned)uxTaskGetStackHighWaterMark(h));
    }
    reply("ok tasks=%u", (unsigned)uxTaskGetNumberOfTasks());
}

static SemaphoreHandle_t s_frame_mx;
static SemaphoreHandle_t frame_mx()
{
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    if (!s_frame_mx) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        taskENTER_CRITICAL(&mux);
        if (!s_frame_mx) { s_frame_mx = m; m = nullptr; }
        taskEXIT_CRITICAL(&mux);
        if (m) vSemaphoreDelete(m);
    }
    return s_frame_mx;
}
void frame_lock() { xSemaphoreTake(frame_mx(), portMAX_DELAY); }
void frame_unlock() { xSemaphoreGive(frame_mx()); }
bool frame_try_lock(int ms) { return xSemaphoreTake(frame_mx(), pdMS_TO_TICKS(ms)) == pdTRUE; }

static void cmd_shot(int, char **)
{
    using namespace jx::hal;
    // A whole frame, never a torn one. A running game holds the lock for as long as it runs (its frames are not in
    // the framebuffer): waiting forever would block the console, keys included, until someone quits it by hand.
    if (!frame_try_lock(1500)) {
        reply("err display busy (a game is running? use: game shot)");
        return;
    }
    // Rows are converted from the byte-swapped framebuffer to little-endian RGB565.
    char meta[32];
    snprintf(meta, sizeof meta, "%d %d rgb565le", W, H);
    blob_begin("SHOT", meta);
    const uint16_t *fb = framebuffer();
    uint16_t row[W];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) { uint16_t v = fb[y * W + x]; row[x] = (uint16_t)((v >> 8) | (v << 8)); }
        blob_chunk(row, sizeof row);
    }
    frame_unlock();
    blob_end();
}

static uint8_t parse_mods(int argc, char **argv, int from)
{
    uint8_t m = 0;
    for (int i = from; i < argc; i++) {
        if (!strcasecmp(argv[i], "shift")) m |= jx::hal::MOD_SHIFT;
        else if (!strcasecmp(argv[i], "fn")) m |= jx::hal::MOD_FN;
        else if (!strcasecmp(argv[i], "ctrl")) m |= jx::hal::MOD_CTRL;
        else if (!strcasecmp(argv[i], "alt")) m |= jx::hal::MOD_ALT;
        else if (!strcasecmp(argv[i], "opt")) m |= jx::hal::MOD_OPT;
    }
    return m;
}

static void cmd_key(int argc, char **argv)
{
    if (argc < 2) { reply("err usage: key <name> [shift|fn|ctrl|alt|opt|long ...] (names: ENTER ESC UP DOWN LEFT RIGHT BKSP TAB SPACE G0 F1.. or a char)"); return; }
    uint16_t k = jx::hal::key_from_name(argv[1]);
    if (!k) { reply("err unknown key '%s'", argv[1]); return; }
    bool lng = false;
    for (int i = 2; i < argc; i++) lng |= !strcasecmp(argv[i], "long");
    jx::hal::key_inject(k, parse_mods(argc, argv, 2), true, lng ? jx::KF_LONG : 0);
    reply("ok");
}

static void cmd_type(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        for (const char *p = argv[i]; *p; p++) jx::hal::key_inject((uint8_t)*p, 0);
        if (i + 1 < argc) jx::hal::key_inject(' ', 0);
    }
    reply("ok");
}

static void cmd_boot(int argc, char **argv)
{
    jx_app_t t = JX_APP_NONE;
    if (argc > 1) {
        if (!strcasecmp(argv[1], "menu")) t = JX_APP_MENU;
        else if (!strcasecmp(argv[1], "school")) t = JX_APP_SCHOOL;
        else if (!strcasecmp(argv[1], "studio")) t = JX_APP_STUDIO;
    }
    if (jx_boot_mailbox()->running == JX_APP_MOTH) {
        // Lite is the only system on the flash: "boot" just restarts it.
        if (t == JX_APP_NONE && !(argc > 1 && !strcasecmp(argv[1], "moth"))) { reply("err usage: boot moth"); return; }
        t = JX_APP_MOTH;
    }
    if (t == JX_APP_NONE) { reply("err usage: boot menu|school|studio"); return; }
    reply("ok switching to %s", jx_app_name(t));
    vTaskDelay(pdMS_TO_TICKS(50));
    jx_boot_switch(t, (argc > 2 && !strcasecmp(argv[2], "stay")) ? JX_BOOTF_NO_AUTOBOOT : 0, 0);
}

static void cmd_mailbox(int, char **)
{
    auto *m = jx_boot_mailbox();
    reply("ok running=%s booted=%s crashed=%s sleeper=%s last_reset=%u boots=%lu crashes=%u flags=0x%02x",
          jx_app_name((jx_app_t)m->running), jx_app_name((jx_app_t)m->booted), jx_app_name((jx_app_t)m->crashed),
          jx_app_name((jx_app_t)m->sleeper), m->last_reset, (unsigned long)m->boot_count, m->crash_count,
          m->boot_flags);
}

static void cmd_reset(int, char **)
{
    reply("ok");
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_restart();
}

// ---- reader ----
static void dispatch(char *line)
{
    char *argv[16];
    int argc = jx::link::tokenize(line, argv, 16);  // "quoted args" with \" and \\ escapes, same as the PC link
    if (argc < 0) { reply("err unterminated quote"); return; }
    if (!argc) return;
    for (int i = 0; i < s_ncmds; i++) {
        if (!strcmp(s_cmds[i].name, argv[0])) { s_cmds[i].fn(argc, argv); return; }
    }
    reply("err unknown command '%s' (try: help)", argv[0]);
}

// Received bytes not consumed yet. The PC link's put reads its raw data from here first (ConsoleIo::read), so
// bytes that arrived together with the command line are never lost.
static uint8_t s_rx[256];
static int s_rpos, s_rlen;

// The JXL1 transport on the USB-Serial-JTAG port (see link_io.h). Used only by the reader task.
class ConsoleIo final : public jx::link::Io {
public:
    int read(void *buf, size_t n, uint32_t timeout_ms) override
    {
        if (s_rpos < s_rlen) {
            int k = s_rlen - s_rpos;
            if ((size_t)k > n) k = (int)n;
            memcpy(buf, s_rx + s_rpos, (size_t)k);
            s_rpos += k;
            return k;
        }
        int r = usb_serial_jtag_read_bytes(buf, n, pdMS_TO_TICKS(timeout_ms));
        return r > 0 ? r : 0;
    }
    bool write(const void *buf, size_t n) override
    {
        // Raw bytes into the driver's TX ring buffer (no CRLF translation, unlike stdout). The ring buffer is
        // 4 KB and takes a piece only when it fits whole, so feed it 1 KB at a time. A PC that stops reading
        // for 1 s ends the frame (the PC side times out and retries).
        // Measured 2026-12-13: skipping the write whenever usb_serial_jtag_is_connected() said "no PC" lost one
        // "ack" of an 81 MB upload (that flag glitches now and then, see power.cpp), and the upload died after
        // 9 minutes. A link reply always answers a PC that just sent a command, so it is always written; when the
        // flag says "no PC" it only gets a shorter timeout.
        const uint8_t *p = (const uint8_t *)buf;
        while (n) {
            size_t k = n > 1024 ? 1024 : n;
            uint32_t ms = usb_serial_jtag_is_connected() ? 1000 : 200;
            if (usb_serial_jtag_write_bytes(p, k, pdMS_TO_TICKS(ms)) != (int)k) return false;
            p += k;
            n -= k;
        }
        return true;
    }
    void lock() override
    {
        xSemaphoreTake(s_out, portMAX_DELAY);
        fflush(stdout);  // anything printed before goes out first
    }
    void unlock() override { xSemaphoreGive(s_out); }
    void fs_lock() override { frame_lock(); }
    void fs_unlock() override { frame_unlock(); }
};
static ConsoleIo s_io;

static void reader_task(void *)
{
    static char line[jx::link::kMaxLine + 1];
    int n = 0;
    bool over = false, binary = false;
    for (;;) {
        if (s_rpos >= s_rlen) {
            s_rpos = 0;
            s_rlen = usb_serial_jtag_read_bytes(s_rx, sizeof s_rx, pdMS_TO_TICKS(100));
            if (s_rlen <= 0) { s_rlen = 0; continue; }
        }
        char c = (char)s_rx[s_rpos++];
        if (c == '\r') continue;
        if (c == '\n') {
            line[n] = 0;
            // A line with control bytes is not typed text: file data that arrived after an upload failed, or line
            // noise. Measured 2026-12-13: such data restarted the device (a "reset"/"boot" read out of an
            // AppImage). It is dropped without a reply, so nothing in a binary stream can run as a command.
            // "#<tag> ..." lines are the PC link (link.cpp); everything else is the classic console.
            if (!binary && !jx::link::handle_line(s_io, line, over)) dispatch(line);
            n = 0;
            over = binary = false;
        } else if (((unsigned char)c < 0x20 && c != '\t') || c == 0x7F) {
            binary = true;
        } else if (n < jx::link::kMaxLine) {
            line[n++] = c;
        } else {
            over = true;  // the classic console gets the first kMaxLine bytes, the link answers "err toolong"
        }
    }
}

void start()
{
    if (s_out) return;
    s_out = xSemaphoreCreateMutex();
    usb_serial_jtag_driver_config_t dc = {};
    dc.rx_buffer_size = 8192;  // the PC link's put sends 4 KB chunks (+ the next command line) per ack
    dc.tx_buffer_size = 4096;
    usb_serial_jtag_driver_install(&dc);
    usb_serial_jtag_vfs_use_driver();
    setvbuf(stdout, nullptr, _IOFBF, 1024);
    esp_log_set_vprintf(log_vprintf);
    add("help", "list commands", cmd_help);
    add("stat", "app, heap, fps counters, battery, sd", cmd_stat);
    add("tasks", "stack each task never used so far (bytes)", cmd_tasks);
    add("shot", "screenshot (base64 RGB565)", cmd_shot);
    add("key", "inject a key: key ENTER | key a shift", cmd_key);
    add("type", "inject text: type hello world", cmd_type);
    add("boot", "switch system: boot menu|school|studio [stay]", cmd_boot);
    add("mailbox", "show the boot mailbox", cmd_mailbox);
    add("reset", "restart (goes to the menu)", cmd_reset);
    xTaskCreatePinnedToCore(reader_task, "console", 6144, nullptr, 5, nullptr, 0);
}

}  // namespace jx::console
