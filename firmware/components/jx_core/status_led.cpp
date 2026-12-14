// Status light on the RGB LED. See jx_led.h.
#include "jx_led.h"
#include "jx_core.h"
#include "jx_hal.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace jx::led {

namespace {

constexpr uint32_t kTickUs = 25 * 1000;

struct Pulse {
    uint32_t rgb;
    uint16_t on_ms, off_ms;  // one blink = on then off
    uint8_t blinks;
    uint8_t prio;
};

// Event -> look. Longer, rarer events win over short frequent ones while they run.
Pulse look(Event e)
{
    switch (e) {
        case Event::Sd: return {colour(Colour::Sd), 40, 30, 1, 1};
        case Event::Link: return {colour(Colour::Link), 30, 30, 1, 1};
        case Event::Ir: return {colour(Colour::Ir), 120, 40, 1, 2};
        case Event::Error: return {colour(Colour::Error), 160, 140, 3, 3};
        case Event::Notice: return {colour(Colour::Link), 200, 100, 1, 2};
        default: return {0, 0, 0, 0, 0};
    }
}

const struct {
    const char *key, *name;
    uint32_t def;
} kColours[(int)Colour::Count] = {
    {"led_c_sd", "microSD", 0x2050FF},  {"led_c_link", "USB link", 0x00D0FF}, {"led_c_ir", "IR send", 0xB030FF},
    {"led_c_err", "Error", 0xFF1010},   {"led_c_chg", "Charging", 0xFF7000},  {"led_c_full", "Charged", 0x30FF40},
    {"led_c_low", "Low battery", 0xFF1010},
};

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
esp_timer_handle_t s_timer;
bool s_ready, s_on = true, s_chg_show = true, s_held;
uint8_t s_bri = 20;
uint32_t s_col[(int)Colour::Count];
// Current pulse
Pulse s_p;
uint32_t s_p_t0;
bool s_p_live;
// Background
bool s_usb, s_charging;
uint8_t s_pct = 100;
// What the LED shows now (0xFFFFFFFF = unknown, forces a write)
uint32_t s_shown = 0xFFFFFFFF;
// Something changed since the timer last looked (see tick(): a change must never be lost while it stops)
bool s_dirty;
// Settings > Status light: a colour shown steadily while the user picks it (kNoPreview = none)
constexpr uint32_t kNoPreview = 0xFF000000;
uint32_t s_preview = kNoPreview;

uint32_t now_ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

uint32_t scale(uint32_t rgb)
{
    if (!rgb) return 0;
    uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    r = r * s_bri / 100; g = g * s_bri / 100; b = b * s_bri / 100;
    // Never round a lit colour down to black.
    if (!r && !g && !b) { r = ((rgb >> 16) & 0xFF) ? 1 : 0; g = ((rgb >> 8) & 0xFF) ? 1 : 0; b = (rgb & 0xFF) ? 1 : 0; }
    return (r << 16) | (g << 8) | b;
}

// What the LED should show at time t; *animating = it changes by itself later (keep the timer).
uint32_t target(uint32_t t, bool *animating)
{
    *animating = false;
    if (s_preview != kNoPreview) return scale(s_preview);  // picking a colour: show it, even with the light off
    if (!s_on) return 0;
    if (s_p_live) {
        uint32_t cyc = (uint32_t)s_p.on_ms + s_p.off_ms, el = t - s_p_t0;
        if (el < cyc * s_p.blinks) {
            *animating = true;
            return (el % cyc) < s_p.on_ms ? scale(s_p.rgb) : 0;
        }
        s_p_live = false;
    }
    if (s_usb && s_chg_show) {
        // Dimmer than a pulse: it stays on for hours. On USB the battery is either charging or charged: the HAL
        // calls it charging below 4150 mV, and "charged" used to need 98 % (about 4160 mV), so 4150..4159 mV
        // showed nothing at all.
        uint32_t c = scale(s_charging ? s_col[(int)Colour::Charging] : s_col[(int)Colour::Full]);
        return ((c >> 1) & 0x7F7F7F) | (c & 0x010101);
    }
    if (!s_usb && s_pct <= 5) {
        *animating = true;  // a short red blink every 4 s
        return (t % 4000) < 80 ? scale(s_col[(int)Colour::Low]) : 0;
    }
    return 0;
}

void tick(void *)
{
    bool anim;
    uint32_t want;
    portENTER_CRITICAL(&s_mux);
    bool held = s_held;
    s_dirty = false;
    want = target(now_ms(), &anim);
    portEXIT_CRITICAL(&s_mux);
    if (held) { esp_timer_stop(s_timer); return; }
    // The LED takes its power from the backlight pin (Cardputer ADV) and can lose its colour when the screen is
    // dim, so a lit colour is sent again twice a second (an unchanged colour does not flicker).
    static uint32_t s_sent_ms;
    uint32_t t_now = now_ms();
    if (want != s_shown || (want && t_now - s_sent_ms >= 500)) {
        s_shown = want;
        s_sent_ms = t_now;
        hal::led_set((uint8_t)(want >> 16), (uint8_t)(want >> 8), (uint8_t)want);
    }
    if (anim || want) return;  // a lit colour keeps the timer: it is resent twice a second
    // Still and drawn: stop until the next change. A change made between reading the state above and this stop
    // saw the timer still running, so kick() did not restart it: look again and restart it ourselves, or that
    // change (the charging colour at boot, a pulse) would never reach the LED.
    esp_timer_stop(s_timer);
    portENTER_CRITICAL(&s_mux);
    bool again = s_dirty && !s_held;
    portEXIT_CRITICAL(&s_mux);
    if (again && !esp_timer_is_active(s_timer)) esp_timer_start_periodic(s_timer, kTickUs);
}

void kick()
{
    portENTER_CRITICAL(&s_mux);
    s_dirty = true;
    portEXIT_CRITICAL(&s_mux);
    if (!s_ready || s_held) return;
    if (!esp_timer_is_active(s_timer)) esp_timer_start_periodic(s_timer, kTickUs);
}

}  // namespace

uint32_t default_colour(Colour c) { return kColours[(int)c].def; }
const char *colour_key(Colour c) { return kColours[(int)c].key; }
const char *colour_name(Colour c) { return kColours[(int)c].name; }
uint32_t colour(Colour c) { return s_col[(int)c]; }

void reload()
{
    bool on = settings::get_i("led_on", 1) != 0;
    int bri = settings::get_i("led_bri", 20);
    bool chg = settings::get_i("led_chg", 1) != 0;
    uint32_t col[(int)Colour::Count];
    for (int i = 0; i < (int)Colour::Count; i++)
        col[i] = (uint32_t)settings::get_i(kColours[i].key, (int32_t)kColours[i].def) & 0xFFFFFF;
    portENTER_CRITICAL(&s_mux);
    s_on = on;
    s_bri = (uint8_t)(bri < 1 ? 1 : bri > 100 ? 100 : bri);
    s_chg_show = chg;
    for (int i = 0; i < (int)Colour::Count; i++) s_col[i] = col[i];
    s_shown = 0xFFFFFFFF;
    portEXIT_CRITICAL(&s_mux);
    kick();
}

void init()
{
    if (s_ready) return;
    for (int i = 0; i < (int)Colour::Count; i++) s_col[i] = kColours[i].def;
    esp_timer_create_args_t a = {};
    a.callback = tick;
    a.name = "led";
    a.dispatch_method = ESP_TIMER_TASK;
    if (esp_timer_create(&a, &s_timer) != ESP_OK) return;
    s_ready = true;
    reload();
}

void pulse(Event e)
{
    if (!s_ready || !s_on) return;
    Pulse p = look(e);
    uint32_t t = now_ms();
    portENTER_CRITICAL(&s_mux);
    bool busy = s_p_live && (t - s_p_t0) < ((uint32_t)s_p.on_ms + s_p.off_ms) * s_p.blinks;
    if (!busy || p.prio >= s_p.prio) {
        // A burst of the same short event (a file copy) keeps the light blinking instead of restarting each call.
        if (!(busy && p.prio == s_p.prio && p.rgb == s_p.rgb && (t - s_p_t0) < s_p.on_ms)) {
            s_p = p;
            s_p_t0 = t;
            s_p_live = true;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    kick();
}

void hold(bool held)
{
    portENTER_CRITICAL(&s_mux);
    s_held = held;
    s_shown = 0xFFFFFFFF;  // whoever held it left it in an unknown state
    portEXIT_CRITICAL(&s_mux);
    if (!held) kick();
}

void preview(uint32_t rgb)
{
    portENTER_CRITICAL(&s_mux);
    s_preview = rgb & 0xFFFFFF;
    s_p_live = false;  // a pulse would hide the colour being picked
    portEXIT_CRITICAL(&s_mux);
    kick();
}

void preview_end()
{
    portENTER_CRITICAL(&s_mux);
    bool was = s_preview != kNoPreview;
    s_preview = kNoPreview;
    portEXIT_CRITICAL(&s_mux);
    if (was) kick();
}

void set_power(bool usb, bool charging, uint8_t percent)
{
    bool changed;
    portENTER_CRITICAL(&s_mux);
    changed = usb != s_usb || charging != s_charging || (percent >= 98) != (s_pct >= 98) || (percent <= 5) != (s_pct <= 5);
    s_usb = usb;
    s_charging = charging;
    s_pct = percent;
    portEXIT_CRITICAL(&s_mux);
    if (changed) kick();
}

}  // namespace jx::led
