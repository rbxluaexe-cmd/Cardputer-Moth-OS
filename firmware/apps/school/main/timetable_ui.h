// Shared helpers between timetable_app.cpp (main screen) and timetable_edit.cpp (pickers, setup, subjects).
#pragma once
#include <stddef.h>
#include "jx_ui.h"
#include "jx_widgets.h"
#include "timetable_store.h"

namespace school::ttui {

bool bold();                                   // STUDIO face?
jx::Color pal(int i);                          // subject colour (mid tone, works on paper and on night)
jx::Color pal_text(int i);                     // same, pulled toward the ink colour for text
jx::Color pal_tint(int i);                     // soft background tint
const char *colour_name(int i);
extern const char *const kDayName[7];          // Monday..Sunday
extern const char *const kDayAbb[7];
void fmt_min(int minutes, char *out, size_t cap, bool pad = false);  // "8:00" (pad: "08:00"), honours the 12/24 h setting
void fmt_dur(int minutes, char *out, size_t cap);                    // "12 min", "1 h 10 min"
void copy(char *dst, size_t cap, const char *src);

// Screens (all push themselves with jx::ui::push).
void open_picker(int day, int period);         // choose the subject for one cell
void open_setup();                             // options: bell times, subjects, Saturday, clear
void open_bell_times();
void open_subjects();

}  // namespace school::ttui
