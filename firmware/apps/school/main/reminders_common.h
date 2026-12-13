// REMINDERS: shared helpers (due text, sections) and the screens built in reminders_edit.cpp.
// Platform-free: only jx::clock / jx::reminders / jx::ui.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "jx_core.h"
#include "jx_widgets.h"

namespace school::rem {

using jx::reminders::Reminder;

constexpr const char *kRingKey = "rem_ring";            // setting: ringtone ("built-in:<name>")
constexpr const char *kRingDefault = "built-in:soft";
constexpr int kTextMax = 71;                            // Reminder::text is 72 bytes with the NUL

enum class Sec : uint8_t { Overdue, Today, Upcoming, NoDate, Done };

// End of the local day that contains `now` (23:59:59).
time_t end_of_day(time_t now);
// Which list section a reminder belongs to. `valid` = clock::valid(): without it timed reminders go to Upcoming.
Sec section_of(const Reminder &r, time_t now, time_t eod, bool valid);
// "Today 15:30", "Tomorrow 8:00", "Tue 16 Dec 9:00", "Every weekday 7:30", "Every month, 5th 9:00". "" for no date.
void due_text(const Reminder &r, char *out, size_t cap);
// "Tue 16 Dec" (the year is added when it is not the current one), always absolute.
void date_text(time_t when, char *out, size_t cap);
// "Today" / "Tomorrow" / "Tue 16 Dec"
void day_text(time_t when, char *out, size_t cap);
// "15:30" or "3:30 PM" (follows the 24 h setting)
void hm_text(int hour, int minute, char *out, size_t cap);
const char *repeat_name(uint8_t repeat);               // "None" "Daily" ...
// Days since 1970-01-01 of a local calendar date (month 1..12). Used for day differences.
long day_number(int year, int month, int day);
int days_in_month(int year, int month);
// Default time-of-day for a freshly dated reminder: the next full hour (23:59 late in the evening).
void default_time(int *hour, int *minute);
// Truncates `s` to at most `max_bytes` bytes on a UTF-8 boundary, appending "..." if it was cut.
void clip_text(const char *s, char *out, size_t cap, size_t max_bytes);

// Screens (reminders_edit.cpp)
jx::ui::Screen *make_editor(uint32_t id);
// Calendar date picker. Done gets the chosen date; the screen pops itself first.
using DateDone = void (*)(void *ctx, int year, int month, int day);
jx::ui::Screen *make_calendar(int year, int month, int day, DateDone done, void *ctx);
// A list of choices with the current one selected. Calls done(ctx, index) after popping itself.
using ChoiceDone = void (*)(void *ctx, int index);
jx::ui::Screen *make_choice(const char *title, const char *const *labels, int n, int current, ChoiceDone done, void *ctx);
// Reminder sound picker with preview (reminders_options in reminders_app.cpp uses it).
jx::ui::Screen *make_sound_picker(const char *current, void (*pick)(void *ctx, const char *ringtone), void *ctx);

}  // namespace school::rem
