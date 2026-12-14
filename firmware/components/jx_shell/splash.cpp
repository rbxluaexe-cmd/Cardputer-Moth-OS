// Boot screen: Moth logo splash or scrolling boot messages. See jx_splash.h.
#include "jx_splash.h"
#include <stdio.h>
#include <string.h>
#include "jx_hal.h"
#include "jx_core.h"
#include "jx_console.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

namespace jx::shell {

// ================================================================ boot screen
namespace splash {
namespace {

enum Mode : uint8_t { Logo = 0, Log = 1, Off = 2 };
constexpr int kLines = 14, kLineLen = BootLine::kLen;
constexpr uint32_t kLogoMinMs = 1300, kLogMinMs = 600, kOpenMs = 650;
constexpr int kExpectedSteps = 12;

// The splash survives a software reset (console "reset") without showing again; garbage after power-on.
RTC_NOINIT_ATTR uint32_t s_seen;
constexpr uint32_t kSeen = 0x4D4F5448;  // "MOTH"

bool s_active;
Mode s_mode;
const ui::Theme *s_th;
uint32_t s_t0;
int s_steps;
char s_now[40];
BootLine s_lines[kLines];
int s_head, s_count;  // ring buffer
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
uint16_t s_bl;

uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

void push_line(const char *text, BootLine::Kind k)
{
    portENTER_CRITICAL(&s_mux);
    BootLine &l = s_lines[(s_head + s_count) % kLines];
    if (s_count < kLines) s_count++;
    else s_head = (s_head + 1) % kLines;
    strncpy(l.text, text, kLineLen - 1);
    l.text[kLineLen - 1] = 0;
    l.kind = k;
    l.ok = false;
    portEXIT_CRITICAL(&s_mux);
}

// ESP-IDF log line -> "W tag: message" without colour codes and the timestamp.
void log_tap(const char *raw)
{
    char out[kLineLen];
    int n = 0;
    char lvl = 0;
    const char *p = raw;
    while (*p && n < kLineLen - 1) {
        if (*p == '\033') {  // skip "\033[...m"
            while (*p && *p != 'm') p++;
            if (*p) p++;
            continue;
        }
        if (*p == '\n' || *p == '\r') { p++; continue; }
        if (!lvl && (*p == 'I' || *p == 'W' || *p == 'E' || *p == 'D') && p[1] == ' ' && p[2] == '(') {
            lvl = *p;
            const char *q = strchr(p, ')');  // drop "(1234) "
            if (q) { p = q + 1; while (*p == ' ') p++; continue; }
        }
        out[n++] = *p++;
    }
    out[n] = 0;
    if (!n) return;
    push_line(out, lvl == 'E' ? BootLine::Err : lvl == 'W' ? BootLine::Warn : BootLine::Info);
}

void draw()
{
    static Canvas c(hal::framebuffer(), hal::W, hal::H);
    uint32_t el = ms() - s_t0;
    if (s_mode == Logo) {
        float k = el >= kOpenMs ? 1.0f : (float)el / kOpenMs;
        char v[40];
        snprintf(v, sizeof v, "v%s", esp_app_get_description()->version);
        int st = s_steps > kExpectedSteps ? kExpectedSteps : s_steps;
        draw_logo_screen(c, *s_th, k, s_now, v, st, kExpectedSteps);
    } else {
        BootLine copy[kLines];
        int n;
        portENTER_CRITICAL(&s_mux);
        n = s_count;
        for (int i = 0; i < n; i++) copy[i] = s_lines[(s_head + i) % kLines];
        portEXIT_CRITICAL(&s_mux);
        draw_log_screen(c, *s_th, copy, n);
    }
    hal::display_wait();
    hal::display_push_rows(0, hal::H);
    hal::display_wait();
}

}  // namespace

bool active() { return s_active; }

bool begin(const ui::Theme &th, bool cold_boot)
{
    int style = settings::get_i("boot_style", 0);
    if (style < 0 || style > 2) style = 0;
    bool seen = s_seen == kSeen;
    s_seen = kSeen;
    esp_reset_reason_t why = esp_reset_reason();
    bool fresh = why == ESP_RST_POWERON || why == ESP_RST_EXT || !seen;
    if (style == Off || !cold_boot || !fresh) return false;
    s_mode = (Mode)style;
    s_th = &th;
    s_t0 = ms();
    s_active = true;
    s_steps = 0;
    s_count = s_head = 0;
    snprintf(s_now, sizeof s_now, "Starting");
    if (s_mode == Log) {
        char l[48];
        snprintf(l, sizeof l, "Moth OS %s", esp_app_get_description()->version);
        push_line(l, BootLine::Info);
        console::set_log_tap(log_tap);
    }
    draw();
    s_bl = (uint16_t)settings::get_i("bl", 170);
    hal::backlight_set((uint8_t)s_bl, 200);
    return true;
}

void step(const char *what)
{
    if (!s_active) return;
    s_steps++;
    snprintf(s_now, sizeof s_now, "%s", what);
    if (s_mode == Log) {
        portENTER_CRITICAL(&s_mux);
        for (int i = s_count - 1; i >= 0; i--) {  // the previous step is done
            BootLine &l = s_lines[(s_head + i) % kLines];
            if (l.kind == BootLine::Step) { l.ok = true; break; }
        }
        portEXIT_CRITICAL(&s_mux);
        push_line(what, BootLine::Step);
    }
    draw();
}

void finish()
{
    if (!s_active) return;
    step(s_mode == Log ? "Starting the desktop" : "Ready");
    s_steps = kExpectedSteps;
    uint32_t min_ms = s_mode == Logo ? kLogoMinMs : kLogMinMs;
    // Hold (animating the wings) until the minimum time; any key skips the rest.
    while (ms() - s_t0 < min_ms) {
        KeyEvent e;
        if (hal::key_get(&e, pdMS_TO_TICKS(33)) && e.down()) break;
        if (s_mode == Logo) draw();
    }
    if (s_mode == Log) {
        portENTER_CRITICAL(&s_mux);
        if (s_count) s_lines[(s_head + s_count - 1) % kLines].ok = true;
        portEXIT_CRITICAL(&s_mux);
        draw();
        console::set_log_tap(nullptr);
    }
    s_active = false;
}

}  // namespace splash
}  // namespace jx::shell
