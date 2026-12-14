// Device glue shared by MENU, SCHOOL and STUDIO: startup, the UI loop, status bar feed,
// alarm checks, idle power policy, and the system screens every face has
// (alarm ringing, night clock, power menu).
#pragma once
#include "jx_boot.h"
#include <stdint.h>
#include "jx_ui.h"

namespace jx::shell {

struct Config {
    jx_app_t self;
    const ui::Theme *theme;
    ui::Screen *(*make_home)();   // builds the home screen after hardware is up
    void (*on_ready)();           // optional: after the first frame (register console cmds, etc.)
    void (*on_frame)(uint32_t dt_ms);  // optional: every frame, before drawing, under the frame lock (background
                                       // work such as the music queue; must be quick)
};

// Never returns. Boot to first frame is kept minimal; SD and the rest come up after.
void run(const Config &cfg) __attribute__((noreturn));

jx_app_t self();
uint32_t boot_ms();               // ms from reset to the first visible frame

// System screens (themed with the current theme)
ui::Screen *make_alarm_ring(int slot);
ui::Screen *make_timer_ring();
ui::Screen *make_reminder_ring(uint32_t id);
ui::Screen *make_night_clock();
ui::Screen *make_power_menu();
// Charging screen: battery level, an animated bolt, "Charging" / "Charged". Any key closes it.
// auto_close: also closes when USB goes away (opened because USB was plugged in).
ui::Screen *make_charge_screen(bool auto_close);

}  // namespace jx::shell
