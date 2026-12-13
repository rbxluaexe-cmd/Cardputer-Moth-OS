#pragma once
#include "jx_ui.h"
// allow_autoboot = false: no countdown (coming back from the USB drive screen without having used it).
jx::ui::Screen *make_boot_screen(bool allow_autoboot = true);
