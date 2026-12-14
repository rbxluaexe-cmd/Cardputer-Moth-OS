#include "jx_shell.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "jx_core.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "jx_charge.h"
#include "jx_assets.h"
#include "jx_widgets.h"
#include "esp_pm.h"

namespace jx::shell {
using namespace jx::ui;
extern bool s_ringing;

// =============================== ringing: alarms, the timer, reminders ===============================
// One screen for everything that rings. Alarms: ENTER stops, other keys snooze. Timer: ENTER stops, other keys
// add a minute (Pomodoro: ENTER starts the next phase, ESC ends the session). Reminders: ENTER ticks it off,
// other keys snooze 10 min, ESC closes it (it stays in the list as overdue).
enum class RingKind : uint8_t { Alarm, Timer, Reminder };

class RingScreen : public Screen {
public:
    RingScreen(RingKind k, int slot, uint32_t id) : kind_(k), slot_(slot), id_(id) {}
    bool fullscreen() const override { return true; }
    bool animating() const override { return true; }
    void enter() override
    {
        if (started_) return;
        started_ = true;
        s_ringing = true;
        power::hold("ring");
        const char *rt = "built-in:chime";
        uint8_t vol = 0;
        uint32_t ramp = 0;
        bool loop = true;
        switch (kind_) {
            case RingKind::Alarm: {
                alarms::Alarm a = alarms::get(slot_ < 0 ? 0 : slot_);
                snooze_ = a.snooze_min;
                jx_cpy(title_, sizeof title_, a.label[0] ? a.label : "Alarm");
                rt = a.ringtone[0] ? a.ringtone : "built-in:dawn";
                vol = a.volume;
                ramp = a.ramp ? 30000 : 0;
                limit_ms_ = 10 * 60 * 1000;
                break;
            }
            case RingKind::Timer:
                pomo_ = timer::pomodoro_phase() != 0;
                jx_cpy(title_, sizeof title_, timer::label()[0] ? timer::label() : "Timer");
                if (pomo_) {
                    int p = timer::pomodoro_phase();
                    bool next_break = p % 2 == 1;
                    jx_cpy(sub_, sizeof sub_, next_break ? "Time for a break" : "Back to focus");
                } else jx_cpy(sub_, sizeof sub_, "Time's up");
                settings::get_s("tmr_ring", ring_, sizeof ring_, "built-in:chime");
                rt = ring_;
                limit_ms_ = 10 * 60 * 1000;
                break;
            case RingKind::Reminder: {
                reminders::Reminder r = reminders::get(reminders::find(id_));
                jx_cpy(title_, sizeof title_, r.text[0] ? r.text : "Reminder");
                jx_cpy(sub_, sizeof sub_, "Reminder");
                settings::get_s("rem_ring", ring_, sizeof ring_, "built-in:soft");
                rt = ring_;
                limit_ms_ = 2 * 60 * 1000;  // a reminder is a nudge, not an alarm: it goes quiet and stays overdue
                break;
            }
        }
        // a missing SD file must never mean silence: fall back to a built-in
        if (!sound::play_ramp(rt, loop, vol, ramp)) sound::play_ramp("built-in:dawn", loop, vol, ramp);
        t0_ = hal::millis();
        led::hold(true);  // the ring screen breathes the LED itself
    }
    ~RingScreen() override
    {
        sound::stop();
        hal::led_set(0, 0, 0);
        led::hold(false);
        power::release("ring");
        s_ringing = false;
    }
    bool key(const KeyEvent &e) override
    {
        if (!e.down() || (e.flags & KF_REPEAT)) return true;
        bool ok = e.key == K_ENTER;
        bool esc = e.key == K_G0 || e.key == K_ESC || e.key == K_BACKSPACE || e.base == '`';
        char m[48] = "";
        switch (kind_) {
            case RingKind::Alarm:
                if (ok || esc || !snooze_) {
                    if (!ok && !esc) return true;  // no snooze: only ENTER / ESC stop it
                    if (slot_ >= 0) alarms::dismiss(slot_);
                    jx_cpy(m, sizeof m, "Alarm off");
                } else {
                    if (slot_ >= 0) alarms::snooze(slot_);
                    snprintf(m, sizeof m, "Snoozed %u min", snooze_);
                }
                break;
            case RingKind::Timer:
                if (pomo_) {
                    if (ok) {
                        timer::next_pomodoro_phase();
                        snprintf(m, sizeof m, "%s · %lu min", timer::label(), (unsigned long)(timer::total_s() / 60));
                    } else if (esc) {
                        timer::cancel();
                        jx_cpy(m, sizeof m, "Pomodoro ended");
                    } else return true;
                } else if (ok || esc) {
                    timer::cancel();
                    jx_cpy(m, sizeof m, "Timer off");
                } else {
                    timer::start(60, title_);
                    jx_cpy(m, sizeof m, "One more minute");
                }
                break;
            case RingKind::Reminder:
                if (ok) {
                    reminders::set_done(id_, true);
                    jx_cpy(m, sizeof m, "Done");
                } else if (esc) {
                    jx_cpy(m, sizeof m, "Kept in Reminders");
                } else {
                    reminders::snooze(id_, 10);
                    jx_cpy(m, sizeof m, "Again in 10 min");
                }
                break;
        }
        ui::pop(Transition::Fade);
        if (m[0]) ui::toast(m);
        return true;
    }
    void update(uint32_t) override
    {
        uint32_t el = hal::millis() - t0_;
        float k = 0.5f + 0.5f * sinf(el / 300.0f);  // LED breathes
        if (kind_ == RingKind::Reminder) hal::led_set(0, (uint8_t)(18 * k), (uint8_t)(30 * k));
        else hal::led_set((uint8_t)(40 * k), (uint8_t)(12 * k), 0);
        if (el > limit_ms_) {  // unanswered: never ring forever
            switch (kind_) {
                case RingKind::Alarm:
                    if (slot_ >= 0) { if (snooze_) alarms::snooze(slot_); else alarms::dismiss(slot_); }
                    break;
                case RingKind::Timer: timer::cancel(); break;
                case RingKind::Reminder: break;  // already marked rung: stays overdue in the list
            }
            ui::pop(Transition::Fade);
        }
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        float t = (hal::millis() - t0_) / 1000.0f;
        c.fillRect(a.x, a.y, a.w, a.h, th.bg);
        float speed = kind_ == RingKind::Reminder ? 0.35f : 0.6f;
        for (int i = 0; i < 3; i++) {  // expanding rings behind the clock
            float p = fmodf(t * speed + i / 3.0f, 1.0f);
            float r = 20 + p * 90;
            c.ring(a.x + a.w / 2.0f, a.y + 52, r, 2.0f, mix(th.accent, th.bg, (uint8_t)(p * 255)));
        }
        struct tm lt = clock::local();
        char hm[8];
        clock::fmt_time(hm, sizeof hm, lt);
        const Font &f = *th.f_small;
        const int hint_y = a.y + a.h - f.line_height - 6;
        // The label / reminder text is what the user must read: wrapped on the lines that fit above the hint (in the
        // smaller bold font if the big one needs too many), or, longer still, one line that keeps scrolling while it
        // rings. Never cut with "...".
        if (kind_ == RingKind::Alarm) {
            c.text(*th.f_clock, a.x + a.w / 2, a.y + 22, hm, th.text, Align::Center);
            int y0 = a.y + 64;
            Rect box = {(int16_t)(a.x + 10), (int16_t)y0, (int16_t)(a.w - 20), (int16_t)(hint_y - 2 - y0)};
            draw_text_lines(c, title_font(th, box), box, title_, th.accent, Align::Center, 0);
        } else {
            char top[48];
            snprintf(top, sizeof top, "%s  ·  %s", sub_, hm);
            c.textClip(f, a.x + 10, a.y + 14, a.w - 20, top, th.text_dim, Align::Center);
            int y0 = a.y + 32;
            Rect box = {(int16_t)(a.x + 10), (int16_t)y0, (int16_t)(a.w - 20), (int16_t)(hint_y - 2 - y0)};
            draw_text_lines(c, title_font(th, box), box, title_, th.accent, Align::Center, 0);
        }
        const char *hint = nullptr;
        char s[64];
        switch (kind_) {
            case RingKind::Alarm:
                if (snooze_) { snprintf(s, sizeof s, "ENTER stop  ·  keys snooze %u min", snooze_); hint = s; }
                else hint = "ENTER stop";
                break;
            case RingKind::Timer:
                hint = pomo_ ? (timer::pomodoro_phase() % 2 == 1 ? "ENTER start break  ·  ESC end"
                                                                 : "ENTER start focus  ·  ESC end")
                             : "ENTER stop  ·  other keys +1 min";
                break;
            case RingKind::Reminder: hint = "ENTER done  ·  ESC close  ·  keys snooze"; break;
        }
        draw_hint_line(c, f, a.x + 4, hint_y, a.w - 8, hint, th.text_dim, Align::Center);  // drops whole parts, never "..."
    }

private:
    // The big title font when the text wraps into the box with it, else the bold body font when that fits, else the
    // title font again (draw_text_lines then scrolls it on one line).
    const Font &title_font(const Theme &th, Rect box) const
    {
        const Font *fonts[2] = {th.f_title, th.f_bold};
        for (const Font *f : fonts)
            if (Canvas::textBoxMeasure(*f, box.w, title_) <= box.h / f->line_height) return *f;
        return *th.f_title;
    }
    static void jx_cpy(char *d, size_t cap, const char *src)
    {
        size_t n = strlen(src);
        if (n >= cap) n = cap - 1;
        memcpy(d, src, n);
        d[n] = 0;
    }
    RingKind kind_;
    int slot_;
    uint32_t id_;
    char title_[72] = "", sub_[32] = "", ring_[64] = "";
    uint8_t snooze_ = 0;
    bool pomo_ = false, started_ = false;
    uint32_t t0_ = 0, limit_ms_ = 0;
};

Screen *make_alarm_ring(int slot) { return new RingScreen(RingKind::Alarm, slot, 0); }
Screen *make_timer_ring() { return new RingScreen(RingKind::Timer, -1, 0); }
Screen *make_reminder_ring(uint32_t id) { return new RingScreen(RingKind::Reminder, -1, id); }

// =============================== night clock ===============================
// Big dim digits in a warm colour, backlight near minimum, CPU at 80 MHz, radios off.
class NightClock : public Screen {
public:
    bool fullscreen() const override { return true; }
    void enter() override
    {
        if (on_) return;
        on_ = true;
        wifi::stop();
        power::hold("night");
        level_ = (uint8_t)settings::get_i("night_bl", 6);
        hal::backlight_set(level_, 800);
        esp_pm_config_t pm = {};
        pm.max_freq_mhz = 80;
        pm.min_freq_mhz = 80;
        pm.light_sleep_enable = false;  // light sleep would stop the backlight PWM clock (visible flicker)
        esp_pm_configure(&pm);
    }
    ~NightClock() override
    {
        esp_pm_config_t pm = {};
        pm.max_freq_mhz = 240;
        pm.min_freq_mhz = 240;
        esp_pm_configure(&pm);
        settings::set_i("night_bl", level_);
        hal::backlight_set((uint8_t)settings::get_i("bl", 170), 300);
        power::release("night");
    }
    bool key(const KeyEvent &e) override
    {
        if (!e.down()) return true;
        Nav n = nav_of(e);
        if (n == Nav::Up || n == Nav::Down) {
            int v = level_ + (n == Nav::Up ? 3 : -3);
            level_ = (uint8_t)(v < 1 ? 1 : v > 60 ? 60 : v);
            hal::backlight_set(level_);
            return true;
        }
        if (n == Nav::Back || n == Nav::Ok || e.key == K_G0) ui::pop(Transition::Fade);
        return true;
    }
    void update(uint32_t) override
    {
        int m = clock::local().tm_min;
        if (m != last_min_) { last_min_ = m; invalidate(); }
    }
    void draw(Canvas &c, Rect a) override
    {
        const Color warm = hex(0xB0421F), dim = hex(0x4A2216);
        c.fillRect(a.x, a.y, a.w, a.h, 0);
        struct tm lt = clock::local();
        char hm[8], d[24];
        clock::fmt_time(hm, sizeof hm, lt);
        clock::fmt_date(d, sizeof d, lt);
        const Font &big = jx::fonts::studio_clock;
        c.text(big, a.x + a.w / 2, a.y + 30, hm, warm, Align::Center);
        c.text(jx::fonts::studio_12, a.x + a.w / 2, a.y + 82, d, dim, Align::Center);
        time_t nx = alarms::next();
        if (nx) {
            struct tm at = clock::local(nx);
            char s[32], tt[8];
            clock::fmt_time(tt, sizeof tt, at);
            static const char *const kDay[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
            if (at.tm_yday == lt.tm_yday && at.tm_year == lt.tm_year) snprintf(s, sizeof s, "alarm %s", tt);
            else if (nx - clock::now() < 24 * 3600) snprintf(s, sizeof s, "alarm %s tomorrow", tt);
            else snprintf(s, sizeof s, "alarm %s %s", kDay[at.tm_wday % 7], tt);
            c.text(jx::fonts::studio_12, a.x + a.w / 2, a.y + 104, s, dim, Align::Center);
        }
    }

private:
    bool on_ = false;
    uint8_t level_ = 6;
    int last_min_ = -1;
};

Screen *make_night_clock() { return new NightClock(); }

// =============================== charging ===============================
// Battery level, a glowing bolt and a shine across the fill while charging, "Charged" when full. Cheap: it is
// not animating() (that would redraw at 60 fps); update() asks for a frame every 70 ms (14 fps), and once the
// idle policy has dimmed the screen, one still frame a second. No power hold: the device dims and, on a PC,
// turns the panel off as usual. Any key closes it (on a dimmed screen the first key only wakes it, as anywhere).
// Charge state is what the HAL can know: USB host present (no charge-status pin; a wall charger is not seen),
// "charging" below 4150 mV, and the percentage from the voltage, which reads high while charging.
class ChargeScreen : public Screen {
public:
    explicit ChargeScreen(bool auto_close) : auto_close_(auto_close) { read(); }
    bool fullscreen() const override { return true; }
    uint32_t wake_in_ms() const override
    {
        if (power::dimmed()) return 0;  // the 1 s tick is enough
        return since_ >= kFrameMs ? 1 : kFrameMs - since_;
    }
    bool key(const KeyEvent &e) override
    {
        if (e.down() && !(e.flags & KF_LONG)) ui::pop(Transition::Fade);
        return true;
    }
    void update(uint32_t dt) override
    {
        t_ += dt;
        since_ += dt;
        sec_ += dt;
        if (sec_ >= 1000) {
            sec_ = 0;
            read();
            if (auto_close_ && !usb_) {
                if (++gone_s_ >= 3) { ui::pop(Transition::Fade); return; }  // unplugged
            } else gone_s_ = 0;
            if (power::dimmed()) invalidate();  // still frame, once a second
        }
        if (!power::dimmed() && since_ >= kFrameMs) {
            since_ = 0;
            invalidate();
        }
    }
    void draw(Canvas &c, Rect a) override
    {
        draw_charge_screen(c, a, theme(), pct_, charging_, usb_, t_, !power::dimmed());
    }

private:
    static constexpr uint32_t kFrameMs = 70;
    void read()
    {
        auto b = hal::battery_read();
        pct_ = b.percent;
        charging_ = b.charging;
        usb_ = b.usb;
    }
    bool auto_close_, charging_ = false, usb_ = false;
    int pct_ = 0, gone_s_ = 0;
    uint32_t t_ = 0, since_ = 0, sec_ = 0;
};

Screen *make_charge_screen(bool auto_close) { return new ChargeScreen(auto_close); }

// =============================== power menu ===============================
class PowerMenu : public Screen {
public:
    PowerMenu()
    {
        jx_app_t me = shell::self();
        items_[n_++] = {"Night clock", 0};
        items_[n_++] = {"Sleep now", 1};
        if (me == JX_APP_SCHOOL) items_[n_++] = {"Switch to STUDIO", 2};
        if (me == JX_APP_STUDIO) items_[n_++] = {"Switch to SCHOOL", 3};
        // USB drive mode lives in the menu app: restart into it (the SD card becomes a drive on the PC).
        if (JX_DRIVE_MODE_VISIBLE && me != JX_APP_MENU && me != JX_APP_MOTH) items_[n_++] = {"USB drive", 6};
        if (me != JX_APP_MOTH) items_[n_++] = {"Boot menu", 4};
        items_[n_++] = {"Restart", 5};
        sel_.snap(0);
        open_.snap(0);
        open_.start(1, 220, theme().ease_pop);
    }
    bool modal() const override { return true; }
    bool animating() const override { return !open_.done() || !sel_.done(); }
    void update(uint32_t dt) override { open_.step(dt); sel_.step(dt); }
    bool key(const KeyEvent &e) override
    {
        Nav n = nav_of(e);
        if (n == Nav::Up || n == Nav::Down) {
            cur_ = (cur_ + (n == Nav::Up ? n_ - 1 : 1)) % n_;
            sel_.start((float)cur_, 140, Ease::OutCubic);
            sound::blip(sound::Blip::Move);
        } else if (n == Nav::Back || n == Nav::Home) {
            ui::pop(Transition::None);
        } else if (n == Nav::Ok) {
            sound::blip(sound::Blip::Select);
            int id = items_[cur_].id;
            ui::pop(Transition::None);
            switch (id) {
                case 0: ui::push(make_night_clock(), Transition::Fade); break;
                case 1: power::sleep_now();
                case 2: jx_boot_switch(JX_APP_STUDIO, 0, 0);
                case 3: jx_boot_switch(JX_APP_SCHOOL, 0, 0);
                case 4: jx_boot_switch(JX_APP_MENU, JX_BOOTF_NO_AUTOBOOT, 0);
                case 5: jx_boot_switch(shell::self(), 0, 0);
                case 6: jx_boot_switch(JX_APP_MENU, JX_BOOTF_USB_DRIVE, 0);
            }
        }
        return true;
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        // Six items (SCHOOL/STUDIO with "USB drive") do not fit with the body font and the header: drop the header
        // and use the small font, so rows never get shorter than the text.
        bool tight = n_ * (th.f_body->line_height + 3) + 24 > a.h - 6;
        const Font &f = tight ? *th.f_small : *th.f_body;
        int top = tight ? 5 : 19;
        int rowh = f.line_height + 3;
        int h = n_ * rowh + top + 5;
        if (h > a.h - 6) { rowh = (a.h - 6 - top - 5) / n_; h = n_ * rowh + top + 5; }  // always fits the screen
        int w = 0;
        for (int i = 0; i < n_; i++) {
            int tw = Canvas::textWidth(f, items_[i].label);
            if (tw > w) w = tw;
        }
        w += 34;
        if (w < 130) w = 130;
        if (w > a.w - 12) w = a.w - 12;
        float k = open_.value;
        int x = a.x + (a.w - w) / 2;
        int y = a.y + (a.h - h) / 2 + (int)((1 - k) * 16);
        c.fillRoundRect(x, y, w, h, th.radius + 2, th.surface);
        c.roundRect(x, y, w, h, th.radius + 2, th.line);
        if (!tight) c.text(*th.f_small, x + 12, y + 4, "POWER", th.text_dim);
        int ly = y + top;
        float sy = ly + sel_.value * rowh;
        c.fillRoundRect(x + 6, (int)sy, w - 12, rowh - 2, th.radius, th.accent);
        for (int i = 0; i < n_; i++) {
            bool on = i == cur_;
            c.text(f, x + 16, ly + i * rowh + (rowh - 2 - f.line_height) / 2, items_[i].label, on ? th.on_accent : th.text);
        }
    }

private:
    struct Item { const char *label; int id; };
    Item items_[6];  // SCHOOL/STUDIO use all six
    int n_ = 0, cur_ = 0;
    Tween sel_, open_;
};

Screen *make_power_menu() { return new PowerMenu(); }

}  // namespace jx::shell
