// "USB drive" screen: shows the microSD card to the PC as a USB drive (hardware half in drive_usb.cpp).
//
// Phases: wait for the card (jx_shell mounts it in a late task) -> prepare (START HERE.txt, unmount /sd, start
// TinyUSB) -> live (waiting for the PC / connected / reading / writing / ejected). No card: a clear message,
// ENTER retries, ESC goes back to the boot screen. Once USB has started, ESC restarts the device (asks first if the
// PC still has the drive).
#include "drive_screen.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "jx_ui.h"
#include "jx_widgets.h"
#include "jx_icons.h"
#include "jx_core.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "boot_screen.h"
#include "drive_usb.h"
#include "esp_err.h"

using namespace jx;
using namespace jx::ui;

namespace {

constexpr uint32_t kAutoLeaveMs = 2000;  // after an eject, return to normal by itself
constexpr uint32_t kCardWaitMs = 10000;  // the late SD mount normally takes well under a second
constexpr uint32_t kActivityMs = 250;    // "reading" / "writing" lingers this long after the last command

enum class Phase : uint8_t { WaitCard, NoCard, Retry, Preparing, Live, Failed };

class DriveScreen : public Screen {
public:
    DriveScreen()
    {
        power::hold("drive");  // never dim or deep-sleep while the PC may own the card
        led::hold(true);       // this screen shows the drive state on the LED itself
        t0_ = hal::millis();
    }
    ~DriveScreen() override
    {
        // Only reached when USB never started (ESC back to the boot screen): nothing to undo but the LED.
        hal::led_set(0, 0, 0);
        led::hold(false);
        power::release("drive");
    }

    bool animating() const override { return true; }  // spinner, activity light, link state polling

    bool key(const KeyEvent &e) override
    {
        if (!e.down() || (e.flags & KF_REPEAT)) return true;
        Nav n = nav_of(e);
        switch (phase_) {
            case Phase::WaitCard:
            case Phase::NoCard:
                if (n == Nav::Back) back_to_menu();
                else if (n == Nav::Ok && phase_ == Phase::NoCard) set_phase(Phase::Retry);
                break;
            case Phase::Retry:
            case Phase::Preparing:
                break;  // a few hundred ms of work: keys wait
            case Phase::Failed:
                if (n == Nav::Back || n == Nav::Ok) {
                    if (vfs_released_) drive::leave();  // /sd is gone: only a restart brings it back
                    back_to_menu();
                }
                break;
            case Phase::Live:
                if (n == Nav::Back) ask_leave();
                break;
        }
        return true;
    }

    void update(uint32_t) override
    {
        switch (phase_) {
            case Phase::WaitCard: {
                hal::SdState s = hal::sd_state();
                if (s == hal::SdState::Mounted) set_phase(Phase::Preparing);
                else if (s != hal::SdState::Unmounted || hal::millis() - t0_ > kCardWaitMs) set_phase(Phase::NoCard);
                break;
            }
            case Phase::Retry:
                if (!drawn_) break;  // show "Checking..." before blocking on the card
                hal::sd_mount();     // the late mount task finished long ago (we were in NoCard)
                set_phase(hal::sd_state() == hal::SdState::Mounted ? Phase::Preparing : Phase::NoCard);
                break;
            case Phase::Preparing:
                if (!drawn_) break;
                prepare();
                break;
            case Phase::Live:
                update_led();
                // Ejected on the PC: go back by itself after a moment (the screen shows "Ejected" first), so
                // nobody has to reach for ESC. ESC still works.
                if (test_leave_s_ && hal::millis() - t0_ > test_leave_s_ * 1000) drive::leave();
                if (drive::link() == drive::Link::Ejected) {
                    if (!ejected_at_) ejected_at_ = hal::millis() | 1;
                    else if (hal::millis() - ejected_at_ > kAutoLeaveMs) drive::leave();
                } else {
                    ejected_at_ = 0;
                }
                break;
            default: break;
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        drawn_ = true;
        const Theme &th = theme();
        float t = hal::millis() / 1000.0f;

        // --- what to say
        const char *state = "", *sub = "", *rule = nullptr;
        Color sc = th.text, light = th.text_dim;
        bool light_on = false, spinner = false;
        switch (phase_) {
            case Phase::WaitCard:
                state = "Looking for the card";
                sub = "One moment...";
                spinner = true;
                break;
            case Phase::Retry:
                state = "Checking the card";
                sub = "One moment...";
                spinner = true;
                break;
            case Phase::NoCard:
                state = "No microSD card";
                sc = th.danger;
                sub = hal::sd_state() == hal::SdState::Error ? "This card cannot be read." : "Insert a card, then press ENTER.";
                break;
            case Phase::Preparing:
                state = "Getting the card ready";
                sub = "One moment...";
                spinner = true;
                break;
            case Phase::Failed:
                state = "USB drive did not start";
                sc = th.danger;
                sub = err_;
                rule = vfs_released_ ? "Press ESC to restart" : nullptr;
                break;
            case Phase::Live: {
                drive::Link l = drive::link();
                uint32_t rd = drive::ms_since_read(), wr = drive::ms_since_write();
                rule = "Eject the drive on the PC, then press ESC";
                switch (l) {
                    case drive::Link::Waiting:
                        state = "Waiting for the PC";
                        sub = "Plug the USB cable into your PC.";
                        light_on = fmodf(t, 1.6f) < 0.25f;  // slow blink: alive, nobody there
                        break;
                    case drive::Link::Connected:
                        if (wr < kActivityMs) { state = "Writing"; sc = th.accent2; light = th.accent2; light_on = true; }
                        else if (rd < kActivityMs) { state = "Reading"; sc = th.ok; light = th.ok; light_on = true; }
                        else { state = "Connected"; sc = th.ok; light = th.ok; light_on = fmodf(t, 3.0f) < 0.12f; }
                        sub = "Open it in your file manager.";
                        break;
                    case drive::Link::Suspended:
                        state = "PC not using the drive";
                        sub = "Asleep or safely removed.";
                        rule = "Press ESC to leave";
                        break;
                    case drive::Link::Ejected:
                        state = "Ejected";
                        sc = th.accent;
                        sub = "Safe to unplug.";
                        rule = "Going back...";
                        break;
                    case drive::Link::Off: break;
                }
                break;
            }
        }

        // --- left: the card on a plate, with a drive light in its corner
        int px = a.x + 10, py = a.y + 8, pw = 58, ph = 66;
        c.fillRoundRect(px, py, pw, ph, th.radius + 2, th.surface);
        Color ic = phase_ == Phase::NoCard || phase_ == Phase::Failed ? th.danger : th.text;
        icon(c, IconId::Sdcard, px + pw / 2.0f, py + ph / 2.0f + 2, 34, ic, t, th.surface);
        float lx = px + pw - 9.0f, ly = py + 9.0f;
        if (light_on) c.fillCircle(lx, ly, 6.0f, light, 70);  // glow
        c.fillCircle(lx, ly, 3.0f, light_on ? light : mix(th.surface, th.text_dim, 110));
        if (spinner) draw_spinner(c, px + pw / 2.0f, py + ph + 14, 6, t);

        // --- right: title, card, state
        int rx = a.x + 80, rw = a.x + a.w - rx - 6;
        c.text(*th.f_title, rx, a.y + 4, "USB drive", th.text);
        // long lines scroll (marquee), never end in "..."
        draw_marquee(c, *th.f_small, rx, a.y + 28, rw, card_line_, th.text_dim);
        draw_marquee(c, *th.f_bold, rx, a.y + 46, rw, state, sc);
        draw_marquee(c, *th.f_small, rx, a.y + 64, rw, sub, th.text_dim);

        // --- bottom: the rule, then the keys
        int by = a.y + a.h - 36;
        if (rule) {
            int w = Canvas::textWidth(*th.f_small, rule) + 16;
            if (w > a.w - 8) w = a.w - 8;
            int x = a.x + (a.w - w) / 2;
            c.fillRoundRect(x, by - 2, w, th.f_small->line_height + 4, (th.f_small->line_height + 4) / 2, th.surface);
            draw_marquee(c, *th.f_small, x + 8, by, w - 16, rule, th.text, Align::Center);
        }
        KeyHint h[2];
        int nh = 0;
        switch (phase_) {
            case Phase::NoCard: h[nh++] = {"ENTER", "try again"}; h[nh++] = {"ESC", "back"}; break;
            case Phase::WaitCard: h[nh++] = {"ESC", "back"}; break;
            case Phase::Failed: h[nh++] = {"ESC", vfs_released_ ? "restart" : "back"}; break;
            case Phase::Live: h[nh++] = {"ESC", "leave (restarts)"}; break;
            default: break;
        }
        if (nh) draw_key_hints(c, a, a.y + a.h - kKeyHintH - 3, h, nh);
    }

private:
    void set_phase(Phase p)
    {
        phase_ = p;
        drawn_ = false;
        if (p == Phase::Preparing || p == Phase::Live) fill_card_line();
        invalidate();
    }

    void fill_card_line()
    {
        drive::CardInfo ci;
        if (!drive::card_info(&ci)) return;  // keep the last text (Live: /sd is already unmounted)
        uint64_t tenths = ci.bytes * 10 / (1024ull * 1024 * 1024);  // GiB, as the PC shows it ("29.7 GB")
        if (tenths >= 10)
            snprintf(card_line_, sizeof card_line_, "microSD  ·  %llu.%llu GB", (unsigned long long)(tenths / 10),
                     (unsigned long long)(tenths % 10));
        else
            snprintf(card_line_, sizeof card_line_, "microSD  ·  %llu MB", (unsigned long long)(ci.bytes >> 20));
    }

    // Runs once, in the UI loop (frame lock held): the PC cannot see the card yet, so nothing races us.
    void prepare()
    {
        sound::stop();  // a ringtone could be playing from /sd
        if (!drive::write_start_here()) ui::toast("Could not write JANUS/START HERE.txt");
        vfs_released_ = true;  // from here on /sd is (being) taken away: errors mean "restart"
        if (!drive::release_vfs()) {
            snprintf(err_, sizeof err_, "Could not release the card.");
            set_phase(Phase::Failed);
            return;
        }
        esp_err_t e = drive::start_usb();
        if (e != ESP_OK) {
            snprintf(err_, sizeof err_, "USB error: %s", esp_err_to_name(e));
            set_phase(Phase::Failed);
            return;
        }
        set_phase(Phase::Live);
    }

    void update_led()
    {
        // The RGB LED mirrors the drive light: green = reading, orange = writing, off otherwise (kept dim).
        uint8_t want = 0;
        if (drive::link() == drive::Link::Connected) {
            if (drive::ms_since_write() < kActivityMs) want = 2;
            else if (drive::ms_since_read() < kActivityMs) want = 1;
        }
        if (want == led_) return;
        led_ = want;
        if (want == 1) hal::led_set(0, 14, 4);
        else if (want == 2) hal::led_set(16, 6, 0);
        else hal::led_set(0, 0, 0);
    }

    void ask_leave()
    {
        drive::Link l = drive::link();
        if (l != drive::Link::Connected) drive::leave();  // never connected, unplugged, suspended or ejected
        static const char *const kBtn[] = {"Stay", "Leave"};
        ui::push(new DialogScreen("Leave USB drive?",
                                  "The PC still has the drive. Eject it on the PC first, or files being copied "
                                  "can be damaged.",
                                  kBtn, 2, on_leave_choice, this, 0),
                 Transition::None);
    }
    static void on_leave_choice(void *, int choice)
    {
        if (choice == 1) drive::leave();
    }

    void back_to_menu() { ui::replace(make_boot_screen(false), Transition::Fade); }

    Phase phase_ = Phase::WaitCard;
    bool drawn_ = false, vfs_released_ = false;
    uint8_t led_ = 0;
    uint32_t t0_ = 0;
    uint32_t ejected_at_ = 0;

public:
    uint32_t test_leave_s_ = 0;
    char card_line_[40] = "microSD";
    char err_[48] = "";
};

}  // namespace

jx::ui::Screen *make_drive_screen(uint32_t test_leave_s)
{
    auto *s = new DriveScreen();
    s->test_leave_s_ = test_leave_s;
    return s;
}
