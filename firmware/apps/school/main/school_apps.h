// SCHOOL apps (phase 2). Each app lives in its own files (<app>_*.cpp) and builds both on the device and in
// the PC simulator (tools/sim/app.ps1), so app code must NOT include jx_hal.h, FreeRTOS or ESP-IDF headers:
// use Screen::update(dt) for animation time, jx::clock for wall time, jx::storage for files.
//
// Data locations (internal storage, always present; never depends on the microSD card):
//   /data/notes/*.txt              notes (plain UTF-8 text, first line = title)
//   /data/school/calc.txt          calculator history + memory
//   /data/school/timetable.txt     timetable (text format, see timetable_app.cpp; the PC app writes it too)
//   /data/school/reminders.bin     reminders (owned by jx::reminders in jx_core)
#pragma once
#include <stddef.h>
#include "jx_ui.h"

namespace school {

jx::ui::Screen *make_notes();
jx::ui::Screen *make_calculator();
jx::ui::Screen *make_timer();
jx::ui::Screen *make_timetable();
jx::ui::Screen *make_reminders();

// One-line subtitles for the home carousel. Called every second while the home screen shows, so they must be
// cheap: no file reads on each call (cache, reload only after an edit or at most once a minute).
void notes_subtitle(char *out, size_t cap);      // "12 notes" / "Write something"
void timer_subtitle(char *out, size_t cap);      // "12:41 left" / "Paused 3:10" / "Countdown, stopwatch"
void timetable_subtitle(char *out, size_t cap);  // "Now Maths, room 12" / "Next History 10:00" / "No lessons today"
void reminders_subtitle(char *out, size_t cap);  // "2 due today" / "Nothing due" / "Set the clock first"

}  // namespace school
