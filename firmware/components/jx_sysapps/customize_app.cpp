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

private:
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
                // Show the colour: the matching event, or a notice for the background colours.
                led::Event e = c == (int)led::Colour::Sd ? led::Event::Sd : c == (int)led::Colour::Ir ? led::Event::Ir
                             : c == (int)led::Colour::Error ? led::Event::Error : led::Event::Notice;
                if (c <= (int)led::Colour::Error) led::pulse(e);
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
