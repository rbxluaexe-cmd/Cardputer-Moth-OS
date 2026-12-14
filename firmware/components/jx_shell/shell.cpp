#include "jx_shell.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "jx_hal.h"
#include "jx_core.h"
#include "jx_console.h"
#include "jx_led.h"
#include "jx_splash.h"
#include "jx_userconf.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

namespace jx::hal { extern volatile uint32_t g_key_posted, g_key_dropped, g_usb_drops, g_usb_drop_at_s, g_usb_drop_len_s; }

namespace jx::power { extern volatile uint32_t g_usb_glitches; }

namespace jx::shell {

const ui::Theme *user_theme_resolve(const ui::Theme *base);  // user_theme.cpp

static const char *TAG = "shell";
static jx_app_t s_self;
bool s_ringing;  // set by the alarm ring screen while it exists
static uint32_t s_boot_ms;
static uint32_t s_fps_frames, s_fps_t0, s_fps_last;
static uint32_t s_frame_us_max, s_frame_us_sum, s_avg_last, s_max_last, s_draw_sum, s_draw_last, s_push_sum, s_push_last;

jx_app_t self() { return s_self; }
uint32_t boot_ms() { return s_boot_ms; }

// The charging screen opens by itself when a USB host is plugged in (after 10 s without one: a glitch of the
// link must not pop it up), on the home screen only (never over an app, a dialog or a ringing alarm).
// Setting chg_scr: 1 = on (default), 0 = off.
static void charge_screen_check(bool usb)
{
    static bool known, last;
    static uint32_t off_since;
    uint32_t now = hal::millis();
    if (!known) {
        known = true;
        last = usb;
        off_since = now;
        return;
    }
    if (usb == last) return;
    last = usb;
    if (!usb) { off_since = now; return; }
    if (now - off_since < 10000 || s_ringing || ui::depth() != 1 || !settings::get_i("chg_scr", 1)) return;
    power::activity();  // wake the screen to show it
    ui::push(make_charge_screen(true), ui::Transition::Fade);
}

static void update_status()
{
    ui::Status st = {};
    struct tm t = clock::local();
    clock::fmt_time(st.time, sizeof st.time, t);
    strncpy(st.ampm, clock::ampm(t), sizeof st.ampm - 1);
    auto b = hal::battery_read();
    st.battery = b.percent;
    st.charging = b.charging;
    st.usb = b.usb;
    st.wifi = wifi::state() == wifi::State::Connected;
    st.alarm = alarms::next() != 0;
    st.timer = timer::state() == timer::State::Running;
    st.sd = hal::sd_state() == hal::SdState::Mounted;
    led::set_power(b.usb, b.charging, b.percent);
    charge_screen_check(b.usb);
    st.time_valid = clock::valid();
    ui::set_status(st);
}

static bool global_keys(const KeyEvent &e)
{
    if (!e.down()) return false;
    // G0 long press anywhere: power menu (sleep, night clock, switch system).
    if (e.key == K_G0 && (e.flags & KF_LONG)) {
        ui::push(make_power_menu(), ui::Transition::SlideUp);
        return true;
    }
    // G0 short press: back to this system's home screen.
    if (e.key == K_G0 && ui::depth() > 1 && !ui::top()->modal()) {
        ui::pop_to_root();
        return true;
    }
    return false;
}

static uint32_t s_key_got;

static void cmd_usb(int, char **)
{
    console::reply("ok usb=%d glitches=%lu drops=%lu last_drop_at=%lus last_drop_len=%lus", hal::battery_read().usb,
                   (unsigned long)power::g_usb_glitches,
                   (unsigned long)hal::g_usb_drops, (unsigned long)hal::g_usb_drop_at_s,
                   (unsigned long)hal::g_usb_drop_len_s);
}

static void cmd_fps(int, char **)
{
    console::reply("keys posted=%lu got=%lu dropped=%lu", (unsigned long)hal::g_key_posted, (unsigned long)s_key_got,
                   (unsigned long)hal::g_key_dropped);
    console::reply("ok fps=%lu frame_avg_us=%lu frame_max_us=%lu draw_us=%lu push_us=%lu boot_ms=%lu",
                   (unsigned long)s_fps_last,
                   (unsigned long)s_avg_last, (unsigned long)s_max_last, (unsigned long)s_draw_last,
                   (unsigned long)s_push_last, (unsigned long)s_boot_ms);
}

static Canvas *s_canvas;
static Rect mk(int x, int y, int w, int h)
{
    Rect r;
    r.x = (int16_t)x; r.y = (int16_t)y; r.w = (int16_t)w; r.h = (int16_t)h;
    return r;
}
// prof: time the background and the top screen's draw separately (20 runs each, frame lock held).
static void cmd_prof(int, char **)
{
    if (!s_canvas || !ui::top()) { console::reply("err no ui"); return; }
    console::frame_lock();
    const ui::Theme &th = ui::theme();
    Rect full = mk(0, 0, hal::W, hal::H);
    Rect body = ui::top()->fullscreen() ? full : mk(0, th.status_h, hal::W, hal::H - th.status_h);
    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < 20; i++) ui::draw_bg(*s_canvas, full, hal::millis());
    int64_t t1 = esp_timer_get_time();
    for (int i = 0; i < 20; i++) ui::top()->draw(*s_canvas, body);
    int64_t t2 = esp_timer_get_time();
    for (int i = 0; i < 20; i++) ui::draw_status_bar(*s_canvas, mk(0, 0, hal::W, th.status_h));
    int64_t t3 = esp_timer_get_time();
    s_canvas->markAllDirty();
    ui::request_redraw();
    console::frame_unlock();
    console::reply("ok bg_us=%ld screen_us=%ld status_us=%ld", (long)((t1 - t0) / 20), (long)((t2 - t1) / 20),
                   (long)((t3 - t2) / 20));
}

// bench: per-primitive cost on the device (us per call), to guide renderer optimisation.
static void cmd_bench(int, char **)
{
    if (!s_canvas) return;
    Canvas &c = *s_canvas;
    console::frame_lock();
    auto T = [](auto fn) {
        int64_t t0 = esp_timer_get_time();
        for (int i = 0; i < 50; i++) fn(i);
        return (long)((esp_timer_get_time() - t0) / 50);
    };
    const float hexa[12] = {90, 20, 140, 20, 150, 30, 150, 80, 100, 80, 90, 70};
    long poly = T([&](int) { c.fillPolygon(hexa, 6, 0x1234); });
    long polya = T([&](int) { c.fillPolygon(hexa, 6, 0x1234, 128); });
    long line1 = T([&](int i) { c.line(20, 20 + (i & 7), 80, 60, 0xFFFF, 1.0f); });
    long line2 = T([&](int i) { c.line(20, 20 + (i & 7), 80, 60, 0xFFFF, 2.2f); });
    long rect = T([&](int) { c.fillRect(0, 0, 240, 135, 0x0000); });
    long circ = T([&](int) { c.fillCircle(120, 60, 20, 0xFFFF); });
    long rr = T([&](int) { c.fillRoundRect(80, 30, 80, 60, 8, 0xFFFF); });
    const ui::Theme &th = ui::theme();
    long txt = T([&](int) { c.text(*th.f_title, 120, 60, "SETTINGS", 0xFFFF, Align::Center); });
    s_canvas->markAllDirty();
    ui::request_redraw();
    console::frame_unlock();
    console::reply("ok poly=%ld poly_a=%ld line1=%ld line2=%ld fullfill=%ld circle20=%ld rrect80=%ld title=%ld",
                   poly, polya, line1, line2, rect, circ, rr, txt);
}

// panic: deliberate crash, to test that a crashed system restarts into the boot menu with a notice
// charge: open the charging screen (to look at it on the device)
static volatile bool s_open_charge;
static void cmd_charge(int, char **)
{
    s_open_charge = true;
    console::reply("ok");
}

static void cmd_panic(int, char **)
{
    console::reply("ok crashing on purpose");
    vTaskDelay(pdMS_TO_TICKS(50));
    abort();
}

// Rings the first thing that is due: an alarm, then the timer, then a reminder. Each is marked as rung before
// its screen opens, so it can never ring twice. Nothing new rings over a ringing screen.
static void check_due(ui::Transition tr)
{
    if (s_ringing) return;
    time_t now = clock::now();
    int slot = alarms::due(now);
    if (slot >= 0) {
        power::activity();
        alarms::ring_started(slot);
        ui::push(make_alarm_ring(slot), tr);
        return;
    }
    if (timer::due(now)) {
        power::activity();
        timer::ring_started();
        ui::push(make_timer_ring(), tr);
        return;
    }
    uint32_t id = reminders::due(now);
    if (id) {
        power::activity();
        reminders::ring_started(id);
        ui::push(make_reminder_ring(id), tr);
    }
}

// Set from other tasks, handled by the UI loop under the frame lock.
static volatile bool s_theme_dirty;
static char s_conf_note[64];
static volatile bool s_conf_note_ready;
static const ui::Theme *s_base_theme;

static void late_init_task(void *)
{
    // The light first: mounting the card can take seconds (a slow or missing card), and it was dark until then.
    esp_err_t le = hal::led_init();
    if (le != ESP_OK) ESP_LOGE(TAG, "status light: RMT init failed: %s", esp_err_to_name(le));
    led::init();
    hal::SdState sd = hal::sd_mount();
    if (sd == hal::SdState::Error) led::pulse(led::Event::Error);
    // /sd/janus/moth.conf: applied when it changed since last time (settings made on the device stay otherwise).
    userconf::Report r;
    if (sd == hal::SdState::Mounted && userconf::apply_file(false, &r) && !r.skipped) {
        if (r.unknown || r.bad) {
            snprintf(s_conf_note, sizeof s_conf_note, "moth.conf: %d problem%s", r.unknown + r.bad,
                     r.unknown + r.bad == 1 ? "" : "s");
            led::pulse(led::Event::Error);
        } else {
            snprintf(s_conf_note, sizeof s_conf_note, "moth.conf applied");
            led::pulse(led::Event::Notice);
        }
        s_conf_note_ready = true;
    }
    vTaskDelete(nullptr);
}

static void (*s_cfg_on_frame)(uint32_t) = nullptr;

void run(const Config &cfg)
{
    s_self = cfg.self;
    jx_mailbox_t *mb = jx_boot_init(cfg.self);
    console::start();
    core_console_register();
    settings::init();
    hal::board_init();
    hal::display_init();
    // Boot screen (logo or boot messages): cold starts only, never on an alarm wake or a hand-over from the menu.
    s_base_theme = cfg.theme;
    const ui::Theme *theme = user_theme_resolve(cfg.theme);
    hal::Wake wake = hal::wake_cause();
    splash::begin(*theme, wake == hal::Wake::PowerOn && !(mb->boot_flags & JX_BOOTF_SWITCHED));
    splash::step("Keyboard");
    hal::keyboard_init();
    splash::step("Battery monitor");
    hal::battery_init();
    splash::step("Clock");
    clock::init();
    splash::step("Alarms");
    alarms::init();
    splash::step("Internal storage");
    storage::init();
    splash::step("Timer and reminders");
    timer::init();
    reminders::init();
    splash::step("Audio codec");
    hal::audio_init();
    splash::step("Sound");
    sound::init();
    splash::step("Power manager");
    power::init();
    if (cfg.self != JX_APP_MENU && settings::get_i("last_sys", 0) != cfg.self) settings::set_i("last_sys", cfg.self);

    static Canvas canvas(hal::framebuffer(), hal::W, hal::H);
    ui::set_theme(theme);
    userconf::set_theme_hook([] { s_theme_dirty = true; });
    userconf::register_console();
    sound::set_ui_sounds(settings::get_i(((cfg.theme->id[0] == 's' && cfg.theme->id[1] == 't') || (cfg.theme->id[0] == 'm' && cfg.theme->id[1] == 'o')) ? "snd_ui_st" : "snd_ui_sc",
                                         cfg.theme->ui_sounds_default ? 1 : 0) != 0);
    ui::set_key_hook(global_keys);
    splash::step("Home screen");
    update_status();
    ui::push(cfg.make_home(), ui::Transition::None);
    splash::finish();

    // Whatever woke us from deep sleep (or is due right now) rings immediately.
    check_due(ui::Transition::None);

    // First frame, then light up.
    uint32_t now = hal::millis();
    ui::step(canvas, nullptr, 0, now);
    hal::display_push_rows(0, hal::H);
    hal::display_wait();
    hal::backlight_set((uint8_t)settings::get_i("bl", 170), wake == hal::Wake::PowerOn ? 250 : 120);
    s_boot_ms = hal::millis();
    ESP_LOGI(TAG, "%s first frame at %lu ms (wake=%d, mailbox flags=0x%02x)", jx_app_name(cfg.self),
             (unsigned long)s_boot_ms, (int)wake, mb->boot_flags);
    console::add("fps", "UI frame stats", cmd_fps);
    console::add("usb", "PC link: drops of the USB connection (idle-policy diagnostics)", cmd_usb);
    console::add("prof", "time bg / screen / status bar drawing", cmd_prof);
    console::add("bench", "renderer primitive costs", cmd_bench);
    console::add("charge", "show the charging screen", cmd_charge);
    console::add("panic", "crash on purpose (tests crash recovery)", cmd_panic);
    s_canvas = &canvas;
    xTaskCreatePinnedToCore(late_init_task, "late", 4096, nullptr, 3, nullptr, 0);
    s_cfg_on_frame = cfg.on_frame;
    if (cfg.on_ready) cfg.on_ready();

    uint32_t last = hal::millis(), last_sec = 0;
    uint32_t ui_last = last;  // time the UI clock was last advanced (see ui::advance)
    s_fps_t0 = last;
    for (;;) {
        // Wait for a key: no wait while animating (frame pacing ~60 fps), else until the next second.
        uint32_t t = hal::millis();
        uint32_t wait_ms;
        if (ui::needs_frame()) wait_ms = (t - last) >= 16 ? 0 : 16 - (t - last);
        else {
            wait_ms = 1000 - (t % 1000);
            uint32_t w = ui::wake_in_ms();  // a slow animation (the charging screen) wants a frame sooner
            if (w && w < wait_ms) wait_ms = w;
        }
        // Take every key that is waiting and draw one frame after them: drawing a frame per key capped input at
        // ~15 presses/s, so fast typing or a slow frame (a flash save) overflowed the queue and lost keys.
        KeyEvent e;
        int nkeys = 0;
        bool have = hal::key_get(&e, pdMS_TO_TICKS(wait_ms));
        if (have) {
            // Let the UI catch up on the time we slept BEFORE the key starts an animation; stepping the new
            // animation by the idle gap made it skip to its end, so most single presses jumped instead of moving.
            uint32_t kn = hal::millis();
            console::frame_lock();
            ui::advance(kn - ui_last, kn);
            console::frame_unlock();
            ui_last = kn;
        }
        while (have) {
            if (e.flags & KF_DOWN) s_key_got++;
            bool swallow = power::dimmed() && e.down();  // first key on a dimmed screen just wakes it
            power::activity();
            if (!swallow) {
                console::frame_lock();
                ui::feed(e);
                console::frame_unlock();
                nkeys++;
            }
            if (nkeys >= 24) break;  // keep drawing even under a flood
            have = hal::key_get(&e, 0);
        }

        now = hal::millis();
        uint32_t dt = now - last;
        if (now / 1000 != last_sec) {
            last_sec = now / 1000;
            console::frame_lock();  // console commands (timer/rem) touch the same state
            update_status();
            check_due(ui::Transition::Fade);
            console::frame_unlock();
        } else if (!s_ringing && timer::due(clock::now())) {
            console::frame_lock();
            check_due(ui::Transition::Fade);  // the timer is checked every frame: it should end on time
            console::frame_unlock();
        }
        power::tick();

        int64_t f0 = esp_timer_get_time();
        console::frame_lock();
        hal::display_wait();  // never draw while the DMA still reads the framebuffer
        if (s_theme_dirty) {  // a theme was picked (Settings, moth.conf, Moth Link): redraw everything with it
            s_theme_dirty = false;
            ui::set_theme(user_theme_resolve(s_base_theme));
            canvas.markAllDirty();
            ui::request_redraw();
        }
        if (s_open_charge) {
            s_open_charge = false;
            power::activity();
            if (!s_ringing) ui::push(make_charge_screen(false), ui::Transition::Fade);
        }
        if (s_conf_note_ready) {
            s_conf_note_ready = false;
            ui::toast(s_conf_note, 2500);
        }
        if (s_cfg_on_frame) s_cfg_on_frame(dt);
        int64_t d0 = esp_timer_get_time();
        bool drew = ui::step(canvas, nullptr, now - ui_last, now);
        ui_last = now;
        int64_t d1 = esp_timer_get_time();
        last = now;
        if (drew) {
            Rect d = canvas.takeDirty();
            if (!d.empty()) hal::display_push_changed(d.y, d.y + d.h);  // only rows that really changed
            hal::display_wait();
            s_draw_sum += (uint32_t)(d1 - d0);
            s_push_sum += (uint32_t)(esp_timer_get_time() - d1);
            uint32_t us = (uint32_t)(esp_timer_get_time() - f0);
            s_frame_us_sum += us;
            if (us > s_frame_us_max) s_frame_us_max = us;
            s_fps_frames++;
        }
        console::frame_unlock();
        if (now - s_fps_t0 >= 1000) {
            s_fps_last = s_fps_frames * 1000 / (now - s_fps_t0);
            s_avg_last = s_fps_frames ? s_frame_us_sum / s_fps_frames : 0;
            s_max_last = s_frame_us_max;
            s_draw_last = s_fps_frames ? s_draw_sum / s_fps_frames : 0;
            s_push_last = s_fps_frames ? s_push_sum / s_fps_frames : 0;
            s_draw_sum = s_push_sum = 0;
            s_fps_t0 = now;
            s_fps_frames = 0;
            s_frame_us_sum = 0;
            s_frame_us_max = 0;
        }
    }
}

}  // namespace jx::shell
