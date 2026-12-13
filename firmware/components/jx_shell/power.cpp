// Idle policy + deep sleep entry. Lives in jx_shell because it needs the display, sound and alarms.
#include "jx_core.h"
#include "jx_hal.h"
#include "jx_boot.h"
#include <string.h>
#include "esp_log.h"

namespace jx::power {

static const char *TAG = "power";
static uint32_t s_last;
static bool s_dimmed, s_screen_off;
static const char *s_holds[8];
static int32_t s_dim_s, s_sleep_s;

void init()
{
    s_dim_s = settings::get_i("dim_s", 30);
    s_sleep_s = settings::get_i("sleep_s", 120);
    s_last = hal::millis();
}

static int holds()
{
    int n = 0;
    for (auto h : s_holds) n += h != nullptr;
    return n;
}

void hold(const char *who)
{
    for (auto &h : s_holds) if (h && !strcmp(h, who)) return;
    for (auto &h : s_holds) if (!h) { h = who; break; }
    activity();
}

void release(const char *who)
{
    for (auto &h : s_holds) if (h && !strcmp(h, who)) h = nullptr;
    s_last = hal::millis();
}

bool dimmed() { return s_dimmed; }

void activity()
{
    s_last = hal::millis();
    if (s_dimmed) {
        s_dimmed = false;
        if (s_screen_off) { hal::display_sleep(false); s_screen_off = false; }
        hal::backlight_set((uint8_t)settings::get_i("bl", 170), 150);
    }
}

// The PC link as the idle policy sees it. One "no PC" reading must never deep-sleep the device: the link is
// only gone after kUsbGoneMs without it (counts every glitch for the console `usb` diagnostics).
static constexpr uint32_t kUsbGoneMs = 10000;
static uint32_t s_usb_seen_ms;
static bool s_usb_prev = true;
volatile uint32_t g_usb_glitches;

static bool pc_connected(uint32_t now)
{
    bool u = hal::battery_read().usb;
    if (u) s_usb_seen_ms = now;
    else if (s_usb_prev) g_usb_glitches++;
    s_usb_prev = u;
    return u || (s_usb_seen_ms && now - s_usb_seen_ms < kUsbGoneMs);
}

void tick()
{
    uint32_t now = hal::millis();
    bool pc = pc_connected(now);
    uint32_t key_t = hal::key_last_activity_ms();
    if ((int32_t)(key_t - s_last) > 0) s_last = key_t;
    if (holds() || sound::playing()) { s_last = now; return; }
    uint32_t idle = now - s_last;
    // settings can change at runtime
    s_dim_s = settings::get_i("dim_s", 30);
    s_sleep_s = settings::get_i("sleep_s", 120);
    if (!s_dimmed && s_dim_s > 0 && idle > (uint32_t)s_dim_s * 1000) {
        s_dimmed = true;
        hal::backlight_set(14, 600);
    }
    if (s_sleep_s > 0 && idle > (uint32_t)(s_dim_s + s_sleep_s) * 1000) {
        if (pc) {
            // A PC is connected (maybe the JANUS app): keep running, only switch the panel off.
            if (!s_screen_off) { hal::display_sleep(true); s_screen_off = true; s_dimmed = true; }
        } else {
            sleep_now();
        }
    }
}

void sleep_now()
{
    time_t now = clock::now();
    time_t next = next_wake();  // alarm, timer or reminder
    uint32_t wake_in = 0;
    if (next > now) wake_in = (uint32_t)(next - now) > 2 ? (uint32_t)(next - now) - 2 : 1;
    ESP_LOGI(TAG, "sleeping; next wake-up in %lu s", (unsigned long)wake_in);
    sound::stop();
    wifi::stop();
    jx_boot_prepare_sleep(wake_in ? JX_BOOTF_ALARM_WAKE : 0);
    hal::deep_sleep(wake_in);
}

}  // namespace jx::power
