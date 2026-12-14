// Settings > Customize: boot screen, theme, status light, and the moth.conf file on the card.
#include "jx_sysapps.h"
#include <stdio.h>
#include <string.h>
#include "jx_widgets.h"
#include "jx_core.h"
#include "jx_led.h"
#include "jx_userconf.h"

namespace jx::sysapps {

using namespace jx::ui;

namespace {

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ------------------------------------------------ status light
const struct { const char *name; uint32_t rgb; } kPalette[] = {
    {"Blue", 0x2050FF},  {"Cyan", 0x00D0FF},   {"Green", 0x30FF40}, {"Purple", 0xB030FF}, {"Pink", 0xFF60A0},
    {"Red", 0xFF1010},   {"Orange", 0xFF7000}, {"Yellow", 0xFFD000}, {"White", 0xFFFFFF}, {"Off", 0x000000},
};
constexpr int kNPal = sizeof kPalette / sizeof kPalette[0];

void colour_text(uint32_t rgb, char *out, size_t cap)
{
    for (const auto &p : kPalette)
        if (p.rgb == rgb) { snprintf(out, cap, "%s", p.name); return; }
    snprintf(out, cap, "#%06lX", (unsigned long)rgb);  // set from moth.conf
}

// One status-light colour: a preset, or R/G/B 0..255 with the arrows or typed digits. The light shows it live.
class ColourEdit : public Screen {
public:
    ColourEdit(led::Colour c) : c_(c), rgb_(led::colour(c)) { led::preview(rgb_); }
    ~ColourEdit() override { led::preview_end(); }
    const char *title() const override { return led::colour_name(c_); }
    void enter() override { led::preview(rgb_); }
    bool key(const KeyEvent &e) override
    {
        if (!e.down()) return false;
        if (row_ > 0 && e.ch >= '0' && e.ch <= '9' && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT))) {
            int v = typed_ ? get(row_) * 10 + (e.ch - '0') : e.ch - '0';
            if (v > 255) v = e.ch - '0';  // a fourth digit starts over
            typed_ = true;
            put(row_, v);
            return true;
        }
        Nav n = nav_of(e);
        typed_ = false;
        if (n == Nav::Up || n == Nav::Down) {
            row_ = (row_ + (n == Nav::Up ? 4 - 1 : 1)) % 4;
            sound::blip(sound::Blip::Move);
        } else if (n == Nav::Left || n == Nav::Right) {
            int dir = n == Nav::Right ? 1 : -1;
            if (row_ == 0) {
                int k = -1;
                for (int p = 0; p < kNPal; p++) if (kPalette[p].rgb == rgb_) k = p;
                k = k < 0 ? (dir > 0 ? 0 : kNPal - 1) : (k + (dir > 0 ? 1 : kNPal - 1)) % kNPal;
                rgb_ = kPalette[k].rgb;
                led::preview(rgb_);
            } else {
                // Held arrows speed up: 1 per press, 8 per repeat.
                put(row_, clampi(get(row_) + dir * ((e.flags & KF_REPEAT) ? 8 : 1), 0, 255));
            }
            sound::blip(sound::Blip::Move);
        } else if (n == Nav::Ok) {
            settings::set_i(led::colour_key(c_), (int32_t)rgb_);
            led::reload();
            sound::blip(sound::Blip::Select);
            ui::toast("Saved");
            ui::pop();
        } else if (n == Nav::Back || n == Nav::Home) {
            ui::pop();
        } else {
            return false;
        }
        invalidate();
        return true;
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const Font &f = *th.f_small;
        c.clear(th.bg);
        int hint_y = a.y + a.h - f.line_height - 3;
        int top = a.y + 4, body = hint_y - 3 - top, rh = body / 4;
        // Swatch on the left, rows on the right.
        int sw = 60;
        c.fillRoundRect(a.x + 8, top, sw, rh * 4 - 2, th.radius + 2, rgb_ ? hex(rgb_) : th.bg2);
        c.roundRect(a.x + 8, top, sw, rh * 4 - 2, th.radius + 2, th.line);
        if (!rgb_) c.text(f, a.x + 8 + sw / 2, top + rh * 2 - f.line_height / 2, "Off", th.text_dim, Align::Center);
        int x = a.x + sw + 18, w = a.x + a.w - 10 - x;
        static const char *const kLbl[] = {"Preset", "Red", "Green", "Blue"};
        static const Color kBar[] = {0, rgb(255, 60, 60), rgb(60, 220, 60), rgb(70, 110, 255)};
        for (int r = 0; r < 4; r++) {
            int y = top + r * rh;
            bool on = r == row_;
            if (on) c.fillRoundRect(x - 5, y, w + 10, rh - 2, th.radius, th.surface);
            int ty = r == 0 ? y + (rh - 2 - f.line_height) / 2 : y + 1;
            c.text(f, x, ty, kLbl[r], on ? th.text : th.text_dim);
            char v[16];
            if (r == 0) {
                const char *nm = "Custom";
                for (const auto &p : kPalette) if (p.rgb == rgb_) nm = p.name;
                snprintf(v, sizeof v, "< %s >", nm);
            } else {
                snprintf(v, sizeof v, "%d", get(r));
                int by = y + rh - 7, val = get(r);
                c.fillRoundRect(x, by, w, 3, 1, th.bg2);
                if (val) c.fillRoundRect(x, by, 3 + (w - 3) * val / 255, 3, 1, kBar[r]);
            }
            c.text(f, x + w, ty, v, on ? th.accent : th.text, Align::Right);
        }
        c.textFit(f, a.x + 8, hint_y, a.w - 16,
                  row_ ? "Arrows or type 0-255, Enter saves" : "Arrows pick, Enter saves, Esc back", th.text_dim);
    }

private:
    int get(int r) const { return (int)(rgb_ >> (8 * (3 - r))) & 0xFF; }
    void put(int r, int v)
    {
        int sh = 8 * (3 - r);
        rgb_ = (rgb_ & ~(0xFFu << sh)) | ((uint32_t)v << sh);
        led::preview(rgb_);
    }
    led::Colour c_;
    uint32_t rgb_;
    int row_ = 0;
    bool typed_ = false;
};

class LedSettings : public ListScreen {
public:
    LedSettings() : ListScreen("Status light", 12)
    {
        i_on_ = add_toggle("Status light", settings::get_i("led_on", 1) != 0, IconId::Sun);
        i_bri_ = add_value("Brightness", "", IconId::Sun);
        i_chg_ = add_toggle("Charging light", settings::get_i("led_chg", 1) != 0, IconId::Battery);
        for (int c = 0; c < (int)led::Colour::Count; c++) i_col_[c] = add_value(led::colour_name((led::Colour)c), "", IconId::Edit);
        i_test_ = add("Test the light", ItemKind::Action, IconId::Check);
        refresh();
        set_callbacks(
            this,
            [](void *ctx, int i) {
                auto *s = (LedSettings *)ctx;
                if (i == s->i_test_) {
                    led::pulse(led::Event::Error);  // three blinks: easy to see
                    return;
                }
                for (int c = 0; c < (int)led::Colour::Count; c++)
                    if (i == s->i_col_[c]) { ui::push(new ColourEdit((led::Colour)c)); return; }
                s->adjust(i, +1);
            },
            [](void *ctx, int i, bool on) {
                auto *s = (LedSettings *)ctx;
                if (i == s->i_on_) settings::set_i("led_on", on);
                else if (i == s->i_chg_) settings::set_i("led_chg", on);
                led::reload();
                if (on && i == s->i_on_) led::pulse(led::Event::Notice);
            },
            [](void *ctx, int i, int dir) { ((LedSettings *)ctx)->adjust(i, dir); });
    }

    ~LedSettings() override { led::preview_end(); }
    // Hovering a colour shows it on the light; anything else lets the light go back to normal.
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        int c = hovered();
        if (c != shown_) {
            shown_ = c;
            if (c >= 0) led::preview(led::colour((led::Colour)c));
            else led::preview_end();
        }
    }
    void enter() override { ListScreen::enter(); shown_ = -2; refresh(); }
    void leave() override { ListScreen::leave(); led::preview_end(); shown_ = -2; }
    bool animating() const override { return ListScreen::animating() || hovered() != shown_; }
    bool key(const KeyEvent &e) override
    {
        bool r = ListScreen::key(e);
        if (hovered() != shown_) invalidate();  // update() runs next frame
        return r;
    }

private:
    int hovered() const
    {
        for (int c = 0; c < (int)led::Colour::Count; c++) if (selected() == i_col_[c]) return c;
        return -1;
    }
    int shown_ = -2;
    void adjust(int i, int dir)
    {
        if (i == i_bri_) {
            int v = settings::get_i("led_bri", 20);
            v = v < 10 && dir > 0 ? 10 : clampi((v + 5) / 10 * 10 + dir * 10, 5, 100);
            settings::set_i("led_bri", v);
            led::reload();
            led::pulse(led::Event::Notice);
        } else if (i == i_on_ || i == i_chg_) {
            bool on = !get_toggle(i);
            set_toggle(i, on);
            settings::set_i(i == i_on_ ? "led_on" : "led_chg", on);
            led::reload();
        } else {
            for (int c = 0; c < (int)led::Colour::Count; c++) {
                if (i != i_col_[c]) continue;
                uint32_t cur = led::colour((led::Colour)c);
                int k = -1;
                for (int p = 0; p < kNPal; p++) if (kPalette[p].rgb == cur) k = p;
                k = k < 0 ? 0 : (k + (dir > 0 ? 1 : kNPal - 1)) % kNPal;
                settings::set_i(led::colour_key((led::Colour)c), (int32_t)kPalette[k].rgb);
                led::reload();
                led::preview(kPalette[k].rgb);  // the light shows it while the row is selected
            }
        }
        refresh();
    }
    void refresh()
    {
        char v[24];
        snprintf(v, sizeof v, "%d%%", (int)settings::get_i("led_bri", 20));
        set_value(i_bri_, v);
        for (int c = 0; c < (int)led::Colour::Count; c++) {
            colour_text(led::colour((led::Colour)c), v, sizeof v);
            set_value(i_col_[c], v);
        }
    }
    int i_on_, i_bri_, i_chg_, i_col_[(int)led::Colour::Count], i_test_;
};

// ------------------------------------------------ Customize
class Customize : public ListScreen {
public:
    Customize() : ListScreen("Customize", 8)
    {
        i_boot_ = add_value("Boot screen", "", IconId::Power);
        i_theme_ = add_value("Theme", "", IconId::Edit);
        i_led_ = add_submenu("Status light", IconId::Sun);
        i_apply_ = add("Apply moth.conf", ItemKind::Action, IconId::Check);
        i_export_ = add("Save settings to card", ItemKind::Action, IconId::Sdcard);
        refresh();
        set_callbacks(
            this, [](void *ctx, int i) { ((Customize *)ctx)->select(i); }, nullptr,
            [](void *ctx, int i, int dir) { ((Customize *)ctx)->adjust(i, dir); });
    }
    void enter() override { refresh(); }

private:
    void select(int i)
    {
        if (i == i_led_) { ui::push(new LedSettings()); return; }
        if (i == i_apply_) {
            userconf::Report r;
            if (!userconf::apply_file(true, &r)) { ui::toast("No moth.conf in /sd/janus"); return; }
            char m[128];
            if (r.unknown || r.bad) snprintf(m, sizeof m, "%d set, %d problem(s): %s", r.applied, r.unknown + r.bad, r.first_problem);
            else snprintf(m, sizeof m, "moth.conf applied (%d settings)", r.applied);
            ui::toast(m, 3000);
            refresh();
            return;
        }
        if (i == i_export_) {
            ui::toast(userconf::export_file() ? "Saved /sd/janus/moth-export.conf" : "Could not write to the card", 2500);
            return;
        }
        adjust(i, +1);  // Enter steps forward on value items
    }
    void adjust(int i, int dir)
    {
        if (i == i_boot_) {
            settings::set_i("boot_style", (settings::get_i("boot_style", 0) + (dir > 0 ? 1 : 2)) % 3);
        } else if (i == i_theme_) {
            // "default" followed by every theme on the card, in the order the card lists them.
            static char names[12][24];
            int n = userconf::list_themes(names, 12);
            char cur[24];
            settings::get_s("theme", cur, sizeof cur, "default");
            int k = -1;  // -1 = default
            for (int j = 0; j < n; j++) if (!strcmp(names[j], cur)) k = j;
            if (n == 0) { ui::toast("No themes in /sd/janus/themes"); return; }
            k = ((k + 1) + (dir > 0 ? 1 : n)) % (n + 1) - 1;
            if (!userconf::use_theme(k < 0 ? "default" : names[k])) ui::toast("Could not read that theme");
        }
        refresh();
    }
    void refresh()
    {
        static const char *const kBoot[] = {"Moth logo", "Boot log", "Off"};
        set_value(i_boot_, kBoot[clampi(settings::get_i("boot_style", 0), 0, 2)]);
        char v[24];
        userconf::ThemeData d;
        if (userconf::current_theme(&d) && d.name[0]) snprintf(v, sizeof v, "%s", d.name);
        else snprintf(v, sizeof v, "Built-in");
        set_value(i_theme_, v);
    }
    int i_boot_, i_theme_, i_led_, i_apply_, i_export_;
};

}  // namespace

Screen *make_customize() { return new Customize(); }

}  // namespace jx::sysapps
