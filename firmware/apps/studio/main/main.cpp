// JANUS STUDIO: bold. Lab, media, games and code.
#include <stdio.h>
#include "jx_shell.h"
#include "jx_themes.h"
#include "jx_widgets.h"
#include "jx_sysapps.h"
#include "jx_core.h"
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

enum App { Lab, Remote, Media, Games, Code, World3d, Files, Alarms, Night, Settings, Count };

class Home : public CarouselScreen {
public:
    Home() : CarouselScreen(Count)
    {
        add("Lab", "Wi-Fi, IR, BT, sensors", IconId::Sensor);
        add("Remote", "TV remote, any brand", IconId::Infrared);
        add("Media", "MP3 + WAV player", IconId::Media);
        add("Games", "3D engine", IconId::Games);
        add("Code", "Luau scripts", IconId::Code);
        add("3D", "Low-poly scenes", IconId::Cube3d);
        add("Files", "microSD", IconId::Files);
        add("Alarms", "", IconId::Alarm);
        add("Night clock", "Dim bedside clock", IconId::Moon);
        add("Settings", "Wi-Fi, time, display", IconId::Settings);
        set_on_open(this, open);
    }
    void enter() override { refresh(); }
    void update(uint32_t dt) override
    {
        CarouselScreen::update(dt);
        if ((t_ += dt) >= 1000) { t_ = 0; refresh(); }
    }

private:
    void refresh()
    {
        char s[32], hm[8];
        time_t nx = alarms::next();
        if (!clock::valid()) snprintf(s, sizeof s, "Set the clock first");
        else if (nx) {
            struct tm t = clock::local(nx);
            clock::fmt_time(hm, sizeof hm, t);
            snprintf(s, sizeof s, "Next at %s", hm);
        } else snprintf(s, sizeof s, alarms::count() ? "All off" : "None set");
        set_subtitle(Alarms, s);
        char m[48];
        studio::media_subtitle(m, sizeof m);
        set_subtitle(Media, m);
    }
    static void open(void *, int i)
    {
        switch (i) {
            case Alarms: ui::push(sysapps::make_alarms()); break;
            case Night: ui::push(shell::make_night_clock(), Transition::Fade); break;
            case Settings: ui::push(sysapps::make_settings()); break;
            case Lab: ui::push(studio::make_lab()); break;
            case Remote: ui::push(studio::make_remote()); break;
            case Media: ui::push(studio::make_media()); break;
            case Games: ui::push(studio::make_games()); break;
            case Code: ui::push(studio::make_code()); break;
            case World3d: ui::push(studio::make_3d()); break;
            case Files: ui::push(studio::make_files()); break;
        }
    }
    uint32_t t_ = 0;
};

Screen *make_home() { return new Home(); }

}  // namespace

extern "C" void app_main(void)
{
    shell::Config cfg = {};
    cfg.self = JX_APP_STUDIO;
    cfg.theme = &ui::theme_studio;
    cfg.make_home = make_home;
    cfg.on_frame = studio::media_service;  // the music queue moves on from any screen
    cfg.on_ready = [] { jx::lab::register_console(); jx::luau::register_console(); jx::g3d::register_console(); studio::game_register_console(); };
    shell::run(cfg);
}
