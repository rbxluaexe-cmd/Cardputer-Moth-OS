// Settings: Wi-Fi, date & time, display, sound, power, startup, about.
// Numeric settings change with Left/Right right in the list (no extra screens), and apply at once.
#include "jx_sysapps.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "jx_widgets.h"
#include "jx_core.h"
#include "jx_hal.h"
#include "jx_boot.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"

namespace jx::sysapps {
using namespace jx::ui;

namespace {

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Steps for "after N seconds" settings; 0 = never.
int step_in(const int *steps, int n, int cur, int dir)
{
    int i = 0;
    while (i < n - 1 && steps[i] < cur) i++;
    if (steps[i] != cur && dir < 0) {  // value between steps: snap downwards first
        return steps[i > 0 ? i - 1 : 0];
    }
    return steps[clampi(i + dir, 0, n - 1)];
}

void secs_text(int s, char *out, size_t cap)
{
    if (s <= 0) snprintf(out, cap, "Never");
    else if (s < 60) snprintf(out, cap, "%d s", s);
    else snprintf(out, cap, "%d min", s / 60);
}

// ------------------------------------------------ Date & time
struct Tz { const char *name; const char *posix; };
const Tz kTz[] = {
    {"Italy / Central Europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"UK / Portugal", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Eastern Europe", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"UTC", "UTC0"},
    {"US Eastern", "EST5EDT,M3.2.0,M11.1.0"},
    {"US Central", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Mountain", "MST7MDT,M3.2.0,M11.1.0"},
    {"US Pacific", "PST8PDT,M3.2.0,M11.1.0"},
    {"India", "IST-5:30"},
    {"China / Singapore", "CST-8"},
    {"Japan / Korea", "JST-9"},
    {"Australia East", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
};
constexpr int kNTz = sizeof kTz / sizeof kTz[0];

class TzList : public ListScreen {
public:
    TzList() : ListScreen("Time zone", kNTz)
    {
        for (int i = 0; i < kNTz; i++) {
            add(kTz[i].name);
            if (!strcmp(clock::tz(), kTz[i].posix)) set_selected(i);
        }
        set_callbacks(this, [](void *, int i) {
            clock::set_tz(kTz[i].posix);
            ui::pop();
            ui::toast(kTz[i].name);
        });
    }
};

// Manual date entry: year -> month -> day, then the time keeps its hour/minute.
struct DateDraft { int y, m, d; } s_date;

void apply_local(struct tm t)
{
    t.tm_isdst = -1;
    time_t e = mktime(&t);
    if (e > 0) clock::set(e, "manual");
}

void pick_day()
{
    static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int y = s_date.y, m = s_date.m;
    int max = mdays[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
    ui::push(new NumberPickerScreen("Day", clampi(s_date.d, 1, max), 1, max, 1, "",
                                    [](void *, int v) {
                                        s_date.d = v;
                                        struct tm t = clock::local();
                                        if (!clock::valid()) t.tm_hour = 12, t.tm_min = 0, t.tm_sec = 0;
                                        t.tm_year = s_date.y - 1900;
                                        t.tm_mon = s_date.m - 1;
                                        t.tm_mday = s_date.d;
                                        apply_local(t);
                                        ui::toast("Date set");
                                    },
                                    nullptr, nullptr));
}

class TimeSettings : public ListScreen {
public:
    TimeSettings() : ListScreen("Date & time", 8)
    {
        i_now_ = add_value("Now", "", IconId::Clock);
        i_time_ = add("Set time", ItemKind::Submenu, IconId::Edit);
        i_date_ = add("Set date", ItemKind::Submenu, IconId::Timetable);
        i_wifi_ = add("Set from internet", ItemKind::Action, IconId::Wifi);
        i_tz_ = add_submenu("Time zone", IconId::Info);
        i_h24_ = add_toggle("24-hour clock", settings::get_i("h24", 1) != 0, IconId::Clock);
        i_sync_ = add_value("Last set", "", IconId::Check);
        set_callbacks(this, on_select, [](void *c, int i, bool on) {
            if (i == ((TimeSettings *)c)->i_h24_) settings::set_i("h24", on);
        });
    }
    void enter() override { refresh(); }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        if ((t_ += dt) >= 1000) { t_ = 0; refresh(); }
    }

private:
    void refresh()
    {
        char v[32], hm[8], d[24];
        if (clock::valid()) {
            struct tm t = clock::local();
            clock::fmt_time(hm, sizeof hm, t);
            clock::fmt_date(d, sizeof d, t);
            snprintf(v, sizeof v, "%s %s", d, hm);
        } else {
            snprintf(v, sizeof v, "Not set");
        }
        set_value(i_now_, v);
        time_t ls = clock::last_sync();
        if (ls) {
            struct tm t = clock::local(ls);
            clock::fmt_date(d, sizeof d, t);
            snprintf(v, sizeof v, "%s, %s", clock::last_sync_source(), d);
        } else {
            snprintf(v, sizeof v, "Never");
        }
        set_value(i_sync_, v);
        const char *tzn = "Custom";
        for (auto &z : kTz) if (!strcmp(z.posix, clock::tz())) tzn = z.name;
        set_value(i_tz_, tzn);
    }
    static void on_select(void *c, int i)
    {
        auto *s = (TimeSettings *)c;
        if (i == s->i_time_) {
            struct tm t = clock::local();
            ui::push(new TimePickerScreen("Set time", t.tm_hour, t.tm_min, [](void *, int h, int m) {
                struct tm t = clock::local();
                t.tm_hour = h;
                t.tm_min = m;
                t.tm_sec = 0;
                apply_local(t);
                ui::toast(clock::valid() ? "Time set" : "Time set. Now set the date too");
            }, nullptr, nullptr));
        } else if (i == s->i_date_) {
            struct tm t = clock::local();
            s_date = {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday};
            if (s_date.y < 2025) s_date.y = 2026;
            ui::push(new NumberPickerScreen("Year", s_date.y, 2025, 2099, 1, "", [](void *, int y) {
                s_date.y = y;
                ui::push(new NumberPickerScreen("Month", s_date.m, 1, 12, 1, "", [](void *, int m) {
                    s_date.m = m;
                    pick_day();
                }, nullptr, nullptr));
            }, nullptr, nullptr));
        } else if (i == s->i_wifi_) {
            ui::push(make_wifi());
        } else if (i == s->i_tz_) {
            ui::push(new TzList());
        }
    }
    int i_now_, i_time_, i_date_, i_wifi_, i_tz_, i_h24_, i_sync_;
    uint32_t t_ = 0;
};

// ------------------------------------------------ Display / Sound / Power / Startup (one adjustable list each)
const int kDimSteps[] = {0, 10, 15, 30, 60, 120, 300};
const int kSleepSteps[] = {0, 60, 120, 300, 600, 1800};
const int kBootSteps[] = {0, 2, 3, 5, 10};

enum Key : uint8_t { K_BL, K_DIM, K_VOL, K_UISND, K_SLEEP, K_DEF, K_BOOTTO };

class AdjList : public ListScreen {
public:
    AdjList(const char *title, const Key *keys, int n) : ListScreen(title, 6), n_(n)
    {
        for (int i = 0; i < n; i++) {
            keys_[i] = keys[i];
            if (keys[i] == K_UISND) add_toggle(label(keys[i]), settings::get_i(uisnd_key(), 0) != 0, icon(keys[i]));
            else add_value(label(keys[i]), "", icon(keys[i]));
        }
        refresh();
        set_callbacks(this,
                      [](void *c, int i) { ((AdjList *)c)->adjust(i, +1); },  // Enter steps forward too
                      [](void *c, int i, bool on) {
                          auto *s = (AdjList *)c;
                          if (s->keys_[i] == K_UISND) {
                              settings::set_i(uisnd_key(), on);
                              sound::set_ui_sounds(on);
                              sound::blip(sound::Blip::Toggle);
                          }
                      },
                      [](void *c, int i, int dir) { ((AdjList *)c)->adjust(i, dir); });
    }

private:
    static const char *uisnd_key()
    {
        uint8_t r = jx_boot_mailbox()->running;
        return (r == JX_APP_STUDIO || r == JX_APP_MOTH) ? "snd_ui_st" : "snd_ui_sc";
    }
    static const char *label(Key k)
    {
        switch (k) {
            case K_BL: return "Brightness";
            case K_DIM: return "Dim after";
            case K_VOL: return "Volume";
            case K_UISND: return "Key sounds";
            case K_SLEEP: return "Sleep after";
            case K_DEF: return "Start in";
            case K_BOOTTO: return "Choose for";
        }
        return "";
    }
    static IconId icon(Key k)
    {
        switch (k) {
            case K_BL: return IconId::Sun;
            case K_DIM: return IconId::Moon;
            case K_VOL: return IconId::Music;
            case K_UISND: return IconId::Media;
            case K_SLEEP: return IconId::Sleep;
            case K_DEF: return IconId::Swap;
            case K_BOOTTO: return IconId::Timer;
        }
        return IconId::None;
    }
    void adjust(int i, int dir)
    {
        switch (keys_[i]) {
            case K_BL: {
                int pct = (settings::get_i("bl", 170) * 100 + 127) / 255;
                pct = clampi((pct + 5) / 10 * 10 + dir * 10, 10, 100);
                int v = pct * 255 / 100;
                settings::set_i("bl", v);
                hal::backlight_set((uint8_t)v, 120);
                break;
            }
            case K_DIM: settings::set_i("dim_s", step_in(kDimSteps, 7, settings::get_i("dim_s", 30), dir)); break;
            case K_SLEEP: settings::set_i("sleep_s", step_in(kSleepSteps, 6, settings::get_i("sleep_s", 120), dir)); break;
            case K_VOL: {
                int v = clampi(settings::get_i("vol", 60) + dir * 10, 0, 100);
                settings::set_i("vol", v);
                hal::audio_set_volume((uint8_t)v);
                sound::tone(880, 70, 100);  // hear the new level
                break;
            }
            case K_DEF: {  // 0 = last used, 1 = SCHOOL, 2 = STUDIO
                int v = (settings::get_i("def_sys", 0) + (dir > 0 ? 1 : 2)) % 3;
                settings::set_i("def_sys", v);
                break;
            }
            case K_BOOTTO: settings::set_i("boot_to", step_in(kBootSteps, 5, settings::get_i("boot_to", 5), dir)); break;
            case K_UISND: {
                bool on = !get_toggle(i);
                set_toggle(i, on);
                settings::set_i(uisnd_key(), on);
                sound::set_ui_sounds(on);
                break;
            }
        }
        refresh();
    }
    void refresh()
    {
        char v[24];
        for (int i = 0; i < n_; i++) {
            switch (keys_[i]) {
                case K_BL: snprintf(v, sizeof v, "%d%%", (int)((settings::get_i("bl", 170) * 100 + 127) / 255)); break;
                case K_DIM: secs_text(settings::get_i("dim_s", 30), v, sizeof v); break;
                case K_SLEEP: secs_text(settings::get_i("sleep_s", 120), v, sizeof v); break;
                case K_VOL: snprintf(v, sizeof v, "%d%%", (int)settings::get_i("vol", 60)); break;
                case K_DEF: {
                    static const char *const n[] = {"Last used", "SCHOOL", "STUDIO"};
                    snprintf(v, sizeof v, "%s", n[clampi(settings::get_i("def_sys", 0), 0, 2)]);
                    break;
                }
                case K_BOOTTO: {
                    int s = settings::get_i("boot_to", 5);
                    if (s) snprintf(v, sizeof v, "%d s", s);
                    else snprintf(v, sizeof v, "Wait for me");
                    break;
                }
                default: continue;
            }
            set_value(i, v);
        }
    }
    Key keys_[6];
    int n_;
};

// ------------------------------------------------ About
class About : public ListScreen {
public:
    About() : ListScreen("About", 10)
    {
        const esp_app_desc_t *d = esp_app_get_description();
        jx_app_t run = (jx_app_t)jx_boot_mailbox()->running;
        add_value("System", run == JX_APP_MOTH ? "Moth OS Lite" : jx_app_name(run), IconId::Info);
        add_value("Version", d->version, IconId::Code);
        i_bat_ = add_value("Battery", "", IconId::Battery);
        i_mem_ = add_value("Free memory", "", IconId::Gpio);
        i_sd_ = add_value("microSD", "", IconId::Sdcard);
        {  // internal storage (/data: notes, timetable, ...): read once, the FAT free count is cached
            uint64_t fr = 0, tot = 0;
            char s[24];
            if (storage::data_ok() && storage::space("/data", &fr, &tot) && tot)
                snprintf(s, sizeof s, "%u KB free of %u", (unsigned)(fr / 1024), (unsigned)(tot / 1024));
            else
                snprintf(s, sizeof s, "not available");
            add_value("Device storage", s, IconId::Files);
        }
        uint8_t mac[6] = {};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char m[24];
        snprintf(m, sizeof m, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        add_value("Wi-Fi MAC", m, IconId::Wifi);
        add_value("Board", "Cardputer ADV", IconId::Info);
        set_callbacks(this, nullptr);
        refresh();
    }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        if ((t_ += dt) >= 1000) { t_ = 0; refresh(); }
    }

private:
    void refresh()
    {
        char v[24];
        auto b = hal::battery_read();
        snprintf(v, sizeof v, "%u%% %u.%02uV%s", b.percent, b.mv / 1000, (b.mv % 1000) / 10, b.charging ? " +" : "");
        set_value(i_bat_, v);
        snprintf(v, sizeof v, "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        set_value(i_mem_, v);
        set_value(i_sd_, hal::sd_state_text());
    }
    int i_bat_, i_mem_, i_sd_;
    uint32_t t_ = 0;
};

// ------------------------------------------------ Settings home
class SettingsHome : public ListScreen {
public:
    SettingsHome() : ListScreen("Settings", 8)
    {
        add_submenu("Wi-Fi", IconId::Wifi);
        add_submenu("Date & time", IconId::Clock);
        add_submenu("Display", IconId::Sun);
        add_submenu("Sound", IconId::Music);
        add_submenu("Power", IconId::Battery);
        add_submenu("Startup", IconId::Swap);
        add_submenu("Customize", IconId::Edit);
        add_submenu("About", IconId::Info);
        set_callbacks(this, [](void *, int i) {
            static const Key disp[] = {K_BL, K_DIM};
            static const Key snd[] = {K_VOL, K_UISND};
            static const Key pwr[] = {K_SLEEP};
            static const Key start[] = {K_DEF, K_BOOTTO};
            switch (i) {
                case 0: ui::push(make_wifi()); break;
                case 1: ui::push(new TimeSettings()); break;
                case 2: ui::push(new AdjList("Display", disp, 2)); break;
                case 3: ui::push(new AdjList("Sound", snd, 2)); break;
                case 4: ui::push(new AdjList("Power", pwr, 1)); break;
                case 5: ui::push(new AdjList("Startup", start, 2)); break;
                case 6: ui::push(make_customize()); break;
                case 7: ui::push(new About()); break;
            }
        });
    }
};

}  // namespace

Screen *make_settings() { return new SettingsHome(); }

}  // namespace jx::sysapps
