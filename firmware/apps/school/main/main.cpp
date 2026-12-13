// JANUS SCHOOL: calm, clean, quiet by default.
#include <stdio.h>
#include "jx_shell.h"
#include "jx_themes.h"
#include "jx_widgets.h"
#include "jx_sysapps.h"
#include "jx_core.h"
#include "school_apps.h"

using namespace jx;
using namespace jx::ui;

namespace {

enum App { Notes, Calc, Timer, Timetable, Reminders, Alarms, Night, Settings, Count };

class Home : public CarouselScreen {
public:
    Home() : CarouselScreen(Count)
    {
        add("Notes", "", IconId::Notes);
        add("Calculator", "Scientific", IconId::Calculator);
        add("Timer", "", IconId::Timer);
        add("Timetable", "", IconId::Timetable);
        add("Reminders", "", IconId::Reminder);
        add("Alarms", "", IconId::Alarm);
        add("Night clock", "Dim bedside clock", IconId::Moon);
        add("Settings", "Wi-Fi, time, display", IconId::Settings);
        set_on_open(this, open);
        select(Timetable);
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
        school::notes_subtitle(s, sizeof s);
        set_subtitle(Notes, s);
        school::timer_subtitle(s, sizeof s);
        set_subtitle(Timer, s);
        school::timetable_subtitle(s, sizeof s);
        set_subtitle(Timetable, s);
        school::reminders_subtitle(s, sizeof s);
        set_subtitle(Reminders, s);
    }
    static void open(void *, int i)
    {
        switch (i) {
            case Alarms: ui::push(sysapps::make_alarms()); break;
            case Night: ui::push(shell::make_night_clock(), Transition::Fade); break;
            case Settings: ui::push(sysapps::make_settings()); break;
            case Notes: ui::push(school::make_notes()); break;
            case Calc: ui::push(school::make_calculator()); break;
            case Timer: ui::push(school::make_timer()); break;
            case Timetable: ui::push(school::make_timetable()); break;
            case Reminders: ui::push(school::make_reminders()); break;
        }
    }
    uint32_t t_ = 0;
};

Screen *make_home() { return new Home(); }

}  // namespace

extern "C" void app_main(void)
{
    shell::Config cfg = {};
    cfg.self = JX_APP_SCHOOL;
    cfg.theme = &ui::theme_school;
    cfg.make_home = make_home;
    shell::run(cfg);
}
