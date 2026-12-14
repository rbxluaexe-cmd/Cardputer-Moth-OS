// The JANUS boot selector: both faces on one screen, split by a diagonal.
#include "boot_screen.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "jx_ui.h"
#include "jx_themes.h"
#include "jx_assets.h"
#include "jx_core.h"
#include "jx_hal.h"
#include "jx_boot.h"
#include "jx_shell.h"
#include "drive_screen.h"

using namespace jx;
using namespace jx::ui;
using namespace jx::fonts;

namespace {

const Theme &S = theme_school;
const Theme &T = theme_studio;
constexpr int kSkew = 16;

// Small original glyphs for the two faces (the full icon set lives in jx_icons).
void glyph_school(Canvas &c, float cx, float cy, float s, Color ink, Color accent)
{
    // an open notebook: two pages and a pencil stroke
    c.line(cx - s, cy - s * 0.55f, cx, cy - s * 0.35f, ink, 1.6f);
    c.line(cx, cy - s * 0.35f, cx + s, cy - s * 0.55f, ink, 1.6f);
    c.line(cx - s, cy - s * 0.55f, cx - s, cy + s * 0.55f, ink, 1.6f);
    c.line(cx + s, cy - s * 0.55f, cx + s, cy + s * 0.55f, ink, 1.6f);
    c.line(cx - s, cy + s * 0.55f, cx, cy + s * 0.75f, ink, 1.6f);
    c.line(cx, cy + s * 0.75f, cx + s, cy + s * 0.55f, ink, 1.6f);
    c.line(cx, cy - s * 0.35f, cx, cy + s * 0.75f, ink, 1.6f);
    for (int i = 0; i < 3; i++) c.line(cx - s * 0.75f, cy - s * 0.2f + i * s * 0.28f, cx - s * 0.2f, cy - s * 0.08f + i * s * 0.28f, accent, 1.3f);
}

void glyph_studio(Canvas &c, float cx, float cy, float s, Color fill, float t)
{
    // a spark: four-point star with a lightning cut, slowly pulsing
    float k = 1.0f + 0.06f * sinf(t * 3.0f);
    float r = s * k, q = s * 0.28f * k;
    const float star[] = {cx, cy - r, cx + q, cy - q, cx + r, cy, cx + q, cy + q, cx, cy + r, cx - q, cy + q, cx - r, cy, cx - q, cy - q};
    c.fillPolygon(star, 8, fill);
    c.fillCircle(cx + s * 0.95f, cy - s * 0.85f, s * 0.16f, T.accent2);
}

class BootScreen : public Screen {
public:
    explicit BootScreen(bool allow_autoboot)
    {
        jx_mailbox_t *m = jx_boot_mailbox();
        int def = settings::get_i("def_sys", 0);  // 0 = whichever was used last
        if (def == 0) def = settings::get_i("last_sys", 1);
        sel_ = def == 2 ? 1 : 0;
        split_.snap(target_split());
        boot_s_ = settings::get_i("boot_to", 5);
        autoboot_ = allow_autoboot && boot_s_ > 0 && !(m->boot_flags & JX_BOOTF_NO_AUTOBOOT);
        if (m->crashed != JX_APP_NONE && m->crashed != JX_APP_MENU) {
            snprintf(banner_, sizeof banner_, "%s crashed and was restarted safely.", jx_app_name((jx_app_t)m->crashed));
            autoboot_ = false;
        } else if (m->booted != JX_APP_MENU && m->booted != JX_APP_NONE) {
            snprintf(banner_, sizeof banner_, "%s is not installed or damaged.", jx_app_name((jx_app_t)m->booted));
            autoboot_ = false;
        }
        m->crashed = JX_APP_NONE;
        m->boot_flags = 0;
        jx_boot_commit();
        t0_ = hal::millis();
    }
    bool fullscreen() const override { return true; }
    bool animating() const override { return true; }  // idle glyph pulse + countdown

    bool key(const KeyEvent &e) override
    {
        if (!e.down()) return true;
        autoboot_ = false;  // any key stops the countdown
        if (leaving_) return true;
        if (JX_DRIVE_MODE_VISIBLE && (e.key == 'u' || e.key == 'U')) {  // USB drive mode (the hint sits in the top bar)
            sound::blip(sound::Blip::Select);
            ui::replace(make_drive_screen(), Transition::Fade);  // the drive screen is always the root
            return true;
        }
        Nav n = nav_of(e);
        if (n == Nav::Left || e.key == '1' || e.key == 's') select(0);
        else if (n == Nav::Right || e.key == '2' || e.key == 't') select(1);
        else if (n == Nav::Up || n == Nav::Down || e.key == K_TAB) select(sel_ ^ 1);
        else if (n == Nav::Ok) go();
        if (e.key == '1' || e.key == '2') go();
        return true;
    }

    void update(uint32_t dt) override
    {
        split_.step(dt);
        if (leaving_) {
            if (split_.done()) {
                int target = sel_ == 0 ? JX_APP_SCHOOL : JX_APP_STUDIO;
                settings::set_i("last_sys", target);
                jx_boot_switch((jx_app_t)target, JX_BOOTF_SWITCHED, 0);
            }
            return;
        }
        if (autoboot_ && hal::millis() - t0_ > (uint32_t)boot_s_ * 1000) go();
    }

    void draw(Canvas &c, Rect a) override
    {
        float t = hal::millis() / 1000.0f;
        float xs = split_.value;  // x of the diagonal at mid-height
        // --- SCHOOL face (left): paper + ruled lines + margin
        c.fillRect(a.x, a.y, a.w, a.h, S.bg);
        for (int y = 28; y < 135; y += 17) c.hline(0, y, 240, S.bg2);
        c.vline(12, 0, 135, hex(0xEAD9CF));
        // --- STUDIO face (right): night + dot grid, clipped by the diagonal
        const float poly[] = {xs + kSkew, 0, 240, 0, 240, 135, xs - kSkew, 135};
        c.fillPolygon(poly, 4, T.bg);
        for (int y = 6; y < 135; y += 12) {
            float edge = xs + kSkew - (2.0f * kSkew) * y / 135.0f;
            for (int x = 6; x < 240; x += 12) if (x > edge + 2) c.pixel(x, y, T.bg2);
        }
        // diagonal seam: a thin accent line in the selected face's colour
        c.line(xs + kSkew, 0, xs - kSkew, 135, sel_ == 0 ? S.accent : T.accent, 2.0f);

        // --- face contents, centred in each region
        float lc = xs * 0.5f - 4, rc = xs + (240 - xs) * 0.5f + 4;
        float ls = sel_ == 0 ? 1.0f : 0.72f, rs = sel_ == 1 ? 1.0f : 0.72f;
        uint8_t la = sel_ == 0 ? 255 : 120, ra = sel_ == 1 ? 255 : 120;
        glyph_school(c, lc, 50, 15 * ls, mix(S.bg, S.text, la), mix(S.bg, S.accent, la));
        glyph_studio(c, rc, 50, 15 * rs, mix(T.bg, T.accent, ra), t);
        c.text(sel_ == 0 ? school_b20 : school_b15, (int)lc, 74, "SCHOOL", mix(S.bg, S.text, la), Align::Center);
        c.text(sel_ == 1 ? studio_b22 : studio_b16, (int)rc, 72, "STUDIO", mix(T.bg, T.text, ra), Align::Center);
        if (sel_ == 0) c.text(school_12, (int)lc, 98, "notes · calc · timer", S.text_dim, Align::Center);
        else c.text(studio_12, (int)rc, 98, "LAB · MEDIA · CODE", T.text_dim, Align::Center);

        // --- top bar: clock over paper, battery over night
        const ui::Status &st = ui::status();
        int tw = c.text(status_10, 18, 3, st.time_valid ? st.time : "--:--", S.text);
        if (JX_DRIVE_MODE_VISIBLE) draw_usb_hint(c, 18 + tw + 9);
        draw_battery(c, 214, 4, st.battery, st.charging, T.text);
        char pct[8];
        snprintf(pct, sizeof pct, "%u%%", st.battery);
        c.text(status_10, 210 - Canvas::textWidth(status_10, pct), 3, pct, T.text_dim);
        c.text(status_10, 120, 3, "MOTH OS", hex(0x9A9AA0), Align::Center);

        // --- bottom: countdown bar under the selected face, or key hints / banner
        if (banner_[0]) {
            c.fillRect(0, 117, 240, 18, T.danger);
            draw_marquee(c, status_10, 4, 120, 232, banner_, hex(0xFFFFFF), Align::Center, 255, 0);  // long: scrolls, no "..."
        } else if (autoboot_) {
            float p = (hal::millis() - t0_) / (boot_s_ * 1000.0f);
            if (p > 1) p = 1;
            int x0 = sel_ == 0 ? 16 : (int)xs + 20, x1 = sel_ == 0 ? (int)xs - 20 : 228;
            Color base = sel_ == 0 ? S.bg2 : T.surface2, fill = sel_ == 0 ? S.accent : T.accent;
            c.fillRoundRect(x0, 120, x1 - x0, 4, 2, base);
            c.fillRoundRect(x0, 120, (int)((x1 - x0) * p) + 1, 4, 2, fill);
        } else {
            c.text(status_10, (int)lc, 118, "1 / ENTER", S.text_dim, Align::Center);
            c.text(status_10, (int)rc, 118, "2 / ENTER", T.text_dim, Align::Center);
        }
    }

private:
    // "[U] USB drive" key hint in the top bar, on paper (the seam never reaches this far left at the top).
    static void draw_usb_hint(Canvas &c, int x)
    {
        int limit = 120 - Canvas::textWidth(status_10, "MOTH OS") / 2 - 6;  // stay clear of the centred name
        const char *label = "USB drive";
        if (x + 15 + Canvas::textWidth(status_10, label) > limit) label = "USB";
        if (x + 15 + Canvas::textWidth(status_10, label) > limit) return;
        c.roundRect(x, 2, 12, 12, 3, S.text_dim);
        c.text(status_10, x + 6, 3, "U", S.text, Align::Center);
        c.text(status_10, x + 15, 3, label, S.text_dim);
    }
    float target_split() const { return sel_ == 0 ? 146.0f : 94.0f; }
    void select(int s)
    {
        if (s == sel_) return;
        sel_ = s;
        split_.start(target_split(), 260, Ease::OutBack);
        sound::blip(sound::Blip::Move);
    }
    void go()
    {
        if (leaving_) return;
        leaving_ = true;
        autoboot_ = false;
        sound::blip(sound::Blip::Select);
        // the chosen face sweeps over the whole screen, then we restart into it
        split_.start(sel_ == 0 ? 270.0f : -30.0f, 230, Ease::InOutCubic);
    }

    int sel_ = 0;
    Tween split_;
    bool autoboot_ = false, leaving_ = false;
    int boot_s_ = 5;
    uint32_t t0_ = 0;
    char banner_[64] = {};
};

}  // namespace

jx::ui::Screen *make_boot_screen(bool allow_autoboot) { return new BootScreen(allow_autoboot); }
