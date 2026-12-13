#include "alarm_logic.h"
#include <string.h>

namespace jx::alarm_logic {

static void local_of(time_t t, struct tm *out)
{
#ifdef _WIN32
    localtime_s(out, &t);
#else
    localtime_r(&t, out);
#endif
}

time_t next_occurrence(uint8_t hour, uint8_t minute, uint8_t days, time_t after)
{
    struct tm base;
    local_of(after, &base);
    for (int d = 0; d < 9; d++) {
        struct tm c = base;
        c.tm_mday += d;
        c.tm_hour = hour;
        c.tm_min = minute;
        c.tm_sec = 0;
        c.tm_isdst = -1;
        time_t t = mktime(&c);  // normalizes c (tm_wday valid afterwards)
        if (t == (time_t)-1) continue;
        if (days) {
            int bit = (c.tm_wday + 6) % 7;  // Mon = 0
            if (!(days & (1 << bit))) continue;
        }
        if (t > after) return t;
    }
    return 0;
}

static bool slot_ok(const Spec &s) { return s.used && s.enabled && s.hour < 24 && s.minute < 60; }

time_t next(const Spec *s, int n, const State &st, time_t now, int *slot_out)
{
    time_t best = 0;
    int bs = -2;
    for (int i = 0; i < n && i < kMax; i++) {
        if (!slot_ok(s[i])) continue;
        time_t t = next_occurrence(s[i].hour, s[i].minute, s[i].days, now - 60);
        if (t && t == (time_t)st.fired[i]) t = next_occurrence(s[i].hour, s[i].minute, s[i].days, t);
        if (t && (!best || t < best)) { best = t; bs = i; }
    }
    if (st.snooze_at && (time_t)st.snooze_at >= now - 59 && (!best || (time_t)st.snooze_at < best)) {
        best = (time_t)st.snooze_at;
        bs = -1;
    }
    if (slot_out) *slot_out = bs == -2 ? -1 : bs;
    return best;
}

int due(const Spec *s, int n, State &st, time_t now)
{
    if (st.snooze_at) {
        if ((time_t)st.snooze_at < now - 59) st.snooze_at = 0;  // missed
        else if ((time_t)st.snooze_at <= now) return st.snooze_slot;
    }
    for (int i = 0; i < n && i < kMax; i++) {
        if (!slot_ok(s[i])) continue;
        time_t t = next_occurrence(s[i].hour, s[i].minute, s[i].days, now - 60);
        if (t && t <= now && t != (time_t)st.fired[i]) return i;
    }
    return -1;
}

bool mark_fired(const Spec *s, int n, State &st, int slot, time_t now)
{
    bool oneshot = false;
    if (st.snooze_at && (time_t)st.snooze_at <= now && (time_t)st.snooze_at >= now - 59) st.snooze_at = 0;
    if (slot >= 0 && slot < n && slot < kMax && slot_ok(s[slot])) {
        time_t t = next_occurrence(s[slot].hour, s[slot].minute, s[slot].days, now - 60);
        if (t && t <= now) {
            st.fired[slot] = t;
            oneshot = s[slot].days == 0;
            if (st.snooze_slot == slot) st.snooze_at = 0;
        }
    }
    return oneshot;
}

void consume_past(const Spec *s, State &st, int slot, time_t now)
{
    if (slot < 0 || slot >= kMax || !slot_ok(s[slot])) return;
    time_t t = next_occurrence(s[slot].hour, s[slot].minute, s[slot].days, now - 60);
    st.fired[slot] = (t && t <= now) ? t : 0;
}

void set_snooze(State &st, int slot, time_t now, int minutes)
{
    st.snooze_at = (int64_t)now + (int64_t)minutes * 60;
    st.snooze_slot = slot;
}

}  // namespace jx::alarm_logic
