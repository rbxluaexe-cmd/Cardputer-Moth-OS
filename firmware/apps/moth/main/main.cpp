// Moth OS Lite: one system with every app (no SCHOOL / STUDIO split, no boot menu).
#include <stdio.h>
#include <strings.h>
#include "jx_shell.h"
#include "jx_themes.h"
#include "jx_widgets.h"
#include "jx_sysapps.h"
#include "jx_core.h"
#include "school_apps.h"
#include "media_app.h"
#include "files_app.h"
#include "lab_app.h"
#include "remote_app.h"
#include "jx_lab.h"
#include "jx_luau.h"
#include "jx_3d.h"
#include "game_app.h"

using namespace jx;
using namespace jx::ui;

namespace {

// Order: everyday tools first, then media and files, then making and experimenting, then the system.
enum App { Notes, Calc, Timer, Timetable, Reminders, Media, Files, Remote, Games, Code, World3d, Lab, Alarms, Night, Settings, Count };

class Home : public CarouselScreen {
public:
    Home() : CarouselScreen(Count)
    {
        add("Notes", "", IconId::Notes);
        add("Calculator", "Scientific", IconId::Calculator);
        add("Timer", "", IconId::Timer);
        add("Timetable", "", IconId::Timetable);
        add("Reminders", "", IconId::Reminder);
        add("Media", "MP3 + WAV player", IconId::Media);
        add("Files", "microSD", IconId::Files);
        add("Remote", "TV remote, any brand", IconId::Infrared);
        add("Games", "3D engine", IconId::Games);
        add("Code", "Luau scripts", IconId::Code);
        add("3D", "Low-poly scenes", IconId::Cube3d);
        add("Lab", "Wi-Fi, IR, BT, sensors", IconId::Sensor);
        add("Alarms", "", IconId::Alarm);
        add("Night clock", "Dim bedside clock", IconId::Moon);
        add("Settings", "Wi-Fi, time, display", IconId::Settings);
        set_on_open(this, open);
    }
    void enter() override { refresh(); }
    static void open_app(int i) { open(nullptr, i); }
    void update(uint32_t dt) override
    {
        CarouselScreen::update(dt);
        if ((t_ += dt) >= 1000) { t_ = 0; refresh(); }
    }

private:
    void refresh()
    {
        char s[48], hm[8];
        time_t nx = alarms::next();
        if (!clock::valid()) snprintf(s, sizeof s, "Set the clock first");
        else if (nx) {
            struct tm t = clock::local(nx);
            clock::fmt_time(hm, sizeof hm, t);
            snprintf(s, sizeof s, "Next at %s", hm);
        } else snprintf(s, sizeof s, alarms::count() ? "All off" : "None set");
        set_subtitle(Alarms, s);
        school::notes_subtitle(s, sizeof s);
        set_subtitle(Notes, s);
        school::timer_subtitle(s, sizeof s);
        set_subtitle(Timer, s);
        school::timetable_subtitle(s, sizeof s);
        set_subtitle(Timetable, s);
        school::reminders_subtitle(s, sizeof s);
        set_subtitle(Reminders, s);
        studio::media_subtitle(s, sizeof s);
        set_subtitle(Media, s);
    }
    static void open(void *, int i)
    {
        switch (i) {
            case Notes: ui::push(school::make_notes()); break;
            case Calc: ui::push(school::make_calculator()); break;
            case Timer: ui::push(school::make_timer()); break;
            case Timetable: ui::push(school::make_timetable()); break;
            case Reminders: ui::push(school::make_reminders()); break;
            case Media: ui::push(studio::make_media()); break;
            case Files: ui::push(studio::make_files()); break;
            case Remote: ui::push(studio::make_remote()); break;
            case Games: ui::push(studio::make_games()); break;
            case Code: ui::push(studio::make_code()); break;
            case World3d: ui::push(studio::make_3d()); break;
            case Lab: ui::push(studio::make_lab()); break;
            case Alarms: ui::push(sysapps::make_alarms()); break;
            case Night: ui::push(shell::make_night_clock(), Transition::Fade); break;
            case Settings: ui::push(sysapps::make_settings()); break;
        }
    }
    uint32_t t_ = 0;
};

Screen *make_home() { return new Home(); }

// "startup.app" in /sd/janus/moth.conf (setting start_app): open that app right after boot. Names are the home
// screen labels, any case ("notes", "night clock"); "home" or an unknown name stays on the home screen.
void open_start_app()
{
    // name -> app pairs, not an array indexed by App: a new home app must not shift or overrun the names (with the
    // Remote app from #7 the old kNames[Count] read a null name: a boot loop on every start)
    static const struct { const char *name; App app; } kNames[] = {
        {"notes", Notes}, {"calculator", Calc}, {"timer", Timer}, {"timetable", Timetable}, {"reminders", Reminders},
        {"media", Media}, {"files", Files}, {"remote", Remote}, {"games", Games}, {"code", Code}, {"3d", World3d}, {"lab", Lab},
        {"alarms", Alarms}, {"night clock", Night}, {"settings", Settings}};
    char want[16];
    settings::get_s("start_app", want, sizeof want, "home");
    if (ui::depth() != 1) return;  // something rings: leave it alone
    for (const auto &n : kNames)
        if (!strcasecmp(want, n.name)) { Home::open_app(n.app); return; }
}

}  // namespace

extern "C" void app_main(void)
{
    shell::Config cfg = {};
    cfg.self = JX_APP_MOTH;
    cfg.theme = &ui::theme_moth;
    cfg.make_home = make_home;
    cfg.on_frame = studio::media_service;  // the music queue moves on from any screen
    cfg.on_ready = [] {
        jx::lab::register_console();
        jx::luau::register_console();
        jx::g3d::register_console();
        studio::game_register_console();
        open_start_app();
    };
    shell::run(cfg);
}
