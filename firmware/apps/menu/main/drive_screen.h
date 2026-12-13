#pragma once
#include "jx_ui.h"

// "USB drive" screen of the menu app (see drive_usb.h). Always used as the ROOT screen (ui::replace from the boot
// screen, or returned by make_home when JX_BOOTF_USB_DRIVE is set), so neither G0 nor ESC can pop it while the PC
// owns the card: once USB has started the only way out is a restart.
jx::ui::Screen *make_drive_screen(uint32_t test_leave_s = 0);  // > 0: leave by itself after that long (tests)
