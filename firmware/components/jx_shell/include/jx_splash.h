// Boot screen: the Moth logo splash, or the boot messages scrolling by ("verbose boot"), or nothing.
//
// Setting boot_style (also "boot.screen" in /sd/janus/moth.conf): 0 = logo (default), 1 = log, 2 = off.
// It shows on a cold start only (power switch, reset button, a restart from the console): not when a system wakes
// from deep sleep for an alarm, and not when the dual-boot menu hands over to SCHOOL or STUDIO (the menu showed it).
// Lives in the app, after the bootloader: the routing bootloader stays as small and safe as it is.
#pragma once
#include <stdint.h>
#include "jx_ui.h"

namespace jx::shell {

// The Moth logo, vector-drawn (scales cleanly). cx, cy = centre; width_px = wingspan; open = 0..1 (wings fold in
// toward the body at 0, fully open at 1). Colours: wings / body, veins (usually the background), accent marks.
void draw_moth_logo(Canvas &c, float cx, float cy, float width_px, float open, Color wing,
                    Color vein, Color accent);

// What the boot screen draws, without the device around it (the simulator renders these too).
struct BootLine {
    static constexpr int kLen = 44;
    enum Kind : uint8_t { Step, Info, Warn, Err };
    char text[kLen];
    Kind kind;
    bool ok;  // a step that finished
};
// open = 0..1 wing animation; now = current stage; steps of expected fill the progress line.
void draw_logo_screen(Canvas &c, const ui::Theme &th, float open, const char *now, const char *version, int steps,
                      int expected);
void draw_log_screen(Canvas &c, const ui::Theme &th, const BootLine *lines, int n);  // oldest first; shows the last

namespace splash {
bool begin(const ui::Theme &th, bool cold_boot);  // after display_init; true = a boot screen is showing
void step(const char *what);                      // a boot stage starts (log line / progress), redraws
void finish();                                    // holds the logo for its minimum time, then returns
bool active();
}  // namespace splash

}  // namespace jx::shell
