// STUDIO Lab app (phase 5): hardware experiments (Wi-Fi scan, Bluetooth LE, IR remote, motion, sound meter, Grove
// pins, I2C scan). Every experiment starts its hardware when opened and releases it when closed.
//   #include "lab_app.h"      then      case Lab: ui::push(studio::make_lab()); break;
#pragma once
#include "jx_ui.h"

namespace studio {

jx::ui::Screen *make_lab();

}  // namespace studio
