// The charging screen's picture, without the device around it (the simulator renders it too).
#pragma once
#include <stdint.h>
#include "jx_ui.h"

namespace jx::shell {

// Battery outline with the level filled in, a lightning bolt, the percentage and "Charging" / "Charged".
// pct = 0..100 (estimated from the voltage); charging = on USB and not full yet; usb = power from USB at all;
// area = the whole screen (moved during transitions); t_ms drives the animation (the bolt glows, a shine sweeps across the fill), anim = false draws a still frame.
void draw_charge_screen(Canvas &c, Rect area, const ui::Theme &th, int pct, bool charging, bool usb, uint32_t t_ms, bool anim);

}  // namespace jx::shell
