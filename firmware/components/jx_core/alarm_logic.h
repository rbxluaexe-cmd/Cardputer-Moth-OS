// Pure alarm scheduling logic (no ESP-IDF includes; host-testable). Uses the process TZ via mktime/localtime.
#pragma once
#include <stdint.h>
#include <time.h>

namespace jx::alarm_logic {

constexpr int kMax = 8;
struct Spec { uint8_t used, enabled, hour, minute, days; };  // days: bit0 Mon .. bit6 Sun, 0 = one-shot
struct State {
    int64_t fired[kMax];   // epoch of the occurrence that already rang, per slot
    int64_t snooze_at;     // 0 = none
    int32_t snooze_slot;
};

// First occurrence of hh:mm (on a matching weekday, any day if days==0) strictly after `after`. Local time.
time_t next_occurrence(uint8_t hour, uint8_t minute, uint8_t days, time_t after);
// Next ring across all enabled slots + snooze (not-yet-fired occurrences in [now-59, ...)). 0 = none.
time_t next(const Spec *s, int n, const State &st, time_t now, int *slot_out);
// Slot due now (occurrence in [now-59, now], not yet fired; or snooze due). -1 = none. Drops an expired snooze.
int due(const Spec *s, int n, State &st, time_t now);
// Mark the currently due occurrence of `slot` as fired. Returns true if a one-shot just fired.
bool mark_fired(const Spec *s, int n, State &st, int slot, time_t now);
// Treat an occurrence in the last 59 s as already consumed (call after add/enable/edit).
void consume_past(const Spec *s, State &st, int slot, time_t now);
void set_snooze(State &st, int slot, time_t now, int minutes);

}  // namespace jx::alarm_logic
