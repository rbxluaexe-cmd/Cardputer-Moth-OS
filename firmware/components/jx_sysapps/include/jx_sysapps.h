// System apps shared by SCHOOL and STUDIO (and partly MENU): alarms, settings, background work.
#pragma once
#include "jx_ui.h"

namespace jx::sysapps {

ui::Screen *make_alarms();
ui::Screen *make_settings();
ui::Screen *make_wifi();
ui::Screen *make_customize();  // boot screen, theme, status light, moth.conf

// Runs work(arg) on a worker task while a themed "busy" screen shows a spinner, so the UI never
// freezes (Wi-Fi scans and connects take seconds). done(ctx, result) is called on the UI task after
// the busy screen has popped itself, so it may push screens or toast.
using Work = int (*)(void *arg);
using Done = void (*)(void *ctx, int result);
void run_busy(const char *message, Work work, void *arg, Done done, void *ctx);

// A screen for features that arrive in a later phase: says so plainly instead of faking it.
ui::Screen *make_coming_soon(const char *name, const char *when);

}  // namespace jx::sysapps
