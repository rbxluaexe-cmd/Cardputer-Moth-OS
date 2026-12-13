#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "jrt.h"
#include "alarm_logic.h"

using namespace jx;
static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void set_tz(const char *tz)
{
#ifdef _WIN32
    _putenv_s("TZ", tz);
    _tzset();
#else
    setenv("TZ", tz, 1);
    tzset();
#endif
}
static time_t mk(int y, int mo, int d, int h, int mi, int s = 0)
{
    struct tm t = {};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_sec = s; t.tm_isdst = -1;
    return mktime(&t);
}
static struct tm lt(time_t t) { struct tm o; localtime_s(&o, &t); return o; }

static void test_jrt()
{
    jrt::Note buf[64];
    jrt::Song s;
    int n = jrt::parse("JRT1 name=\"Dawn\" tempo=112 wave=tri\nC5/8 E5/8 G5/4. r/8 C6/2\n",
                   strlen("JRT1 name=\"Dawn\" tempo=112 wave=tri\nC5/8 E5/8 G5/4. r/8 C6/2\n"), &s, buf, 64);
    CHECK(n == 5);
    CHECK(!strcmp(s.name, "Dawn") && s.tempo == 112 && s.wave == jrt::Triangle && s.has_header);
    CHECK(buf[0].midi == 72 && buf[0].ticks == 24);
    CHECK(buf[2].midi == 79 && buf[2].ticks == 72);  // dotted quarter
    CHECK(buf[3].midi == 0 && buf[3].ticks == 24);
    CHECK(buf[4].midi == 84 && buf[4].ticks == 96);
    CHECK(jrt::ticks_to_ms(48, 120) == 500);  // quarter at 120

    // forgiving: junk tokens skipped, no header, defaults carry over
    const char *t2 = "# comment\nzz C/8 E x9 G/4 H/2 ?? r";
    n = jrt::parse(t2, strlen(t2), &s, buf, 64);
    CHECK(n == 4);  // C, E, G, r
    CHECK(s.skipped == 4);
    CHECK(!s.has_header && s.tempo == 120);
    CHECK(buf[0].midi == 72 && buf[1].midi == 76 && buf[1].ticks == 24 && buf[2].ticks == 48);

    // accidentals, ties
    const char *t3 = "F#4/4~ F#4/8 Bb3/4 C4/4~ ~ C4/4 D4/4~ E4/4";
    n = jrt::parse(t3, strlen(t3), &s, buf, 64);
    CHECK(n == 5);
    CHECK(buf[0].midi == 66 && buf[0].ticks == 48 + 24);
    CHECK(buf[1].midi == 58);
    CHECK(buf[2].midi == 60 && buf[2].ticks == 96);
    CHECK(buf[3].midi == 62 && buf[4].midi == 64);

    // truncated buffer, empty, garbage binary
    n = jrt::parse("C5 C5 C5 C5 C5", 14, &s, buf, 3);
    CHECK(n == 3 && s.truncated);
    CHECK(jrt::parse("", 0, &s, buf, 64) == 0);
    CHECK(jrt::parse(nullptr, 0, &s, buf, 64) == 0);
    char junk[300];
    for (int i = 0; i < 300; i++) junk[i] = (char)(i * 37 + 11);
    jrt::parse(junk, sizeof junk, &s, buf, 64);
    CHECK(s.count >= 0);

    // all built-ins parse cleanly
    CHECK(jrt::builtin_count() >= 8);
    for (int i = 0; i < jrt::builtin_count(); i++) {
        jrt::Note big[640];
        const auto &b = jrt::builtin(i);
        int c = jrt::parse(b.text, strlen(b.text), &s, big, 640);
        if (c < 8 || s.skipped || s.truncated || !s.has_header) printf("builtin %s: count=%d skipped=%d\n", b.key, c, s.skipped);
        CHECK(c >= 8 && s.skipped == 0 && !s.truncated && s.has_header);
        uint32_t tot = 0;
        for (int k = 0; k < c; k++) tot += big[k].ticks;
        uint32_t ms = jrt::ticks_to_ms(tot, s.tempo);
        CHECK(ms > 3000 && ms < 30000);
        printf("  %-6s %2d notes %5u ms\n", b.key, c, ms);
    }
    CHECK(jrt::builtin_find("built-in:dawn") && jrt::builtin_find("soft") && !jrt::builtin_find("nope"));
}

using namespace jx::alarm_logic;

static void test_alarms()
{
    set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
    _tzset();
    // one-shot: next occurrence today or tomorrow
    time_t now = mk(2026, 12, 12, 6, 0);  // Saturday
    CHECK(next_occurrence(7, 0, 0, now) == mk(2026, 12, 12, 7, 0));
    now = mk(2026, 12, 12, 7, 0);  // exactly at: strictly after -> tomorrow
    CHECK(next_occurrence(7, 0, 0, now) == mk(2026, 12, 13, 7, 0));
    // midnight crossing
    now = mk(2026, 12, 12, 23, 30);
    CHECK(next_occurrence(0, 10, 0, now) == mk(2026, 12, 13, 0, 10));
    CHECK(next_occurrence(23, 45, 0, now) == mk(2026, 12, 12, 23, 45));
    // Sunday -> Monday wrap: weekdays only (Mon-Fri = 0b0011111), now Saturday 23:00 -> Monday 07:00
    now = mk(2026, 12, 12, 23, 0);
    CHECK(next_occurrence(7, 0, 0x1F, now) == mk(2026, 12, 14, 7, 0));
    // Sunday-only (bit6) from Sunday after the time -> next Sunday
    now = mk(2026, 12, 13, 8, 0);
    CHECK(next_occurrence(7, 0, 0x40, now) == mk(2026, 12, 20, 7, 0));
    // Monday-only from Sunday
    CHECK(next_occurrence(7, 0, 0x01, now) == mk(2026, 12, 14, 7, 0));
    // Month and year wrap
    now = mk(2026, 12, 31, 23, 59);
    CHECK(next_occurrence(6, 30, 0, now) == mk(2027, 1, 1, 6, 30));

    // DST. MSVC ignores POSIX "M" rules in TZ and applies US rules (2nd Sun Mar -> 1st Sun Nov, 02:00), so the
    // dates differ per platform; Rome (EU rules) on Linux/ESP: 2027-03-28 and 2026-10-25.
#ifdef _WIN32
    const int sY = 2027, sM = 3, sD = 14, fY = 2027, fM = 11, fD = 7;   // US rules as applied by the MSVC CRT
#else
    const int sY = 2027, sM = 3, sD = 28, fY = 2026, fM = 10, fD = 25;  // EU rules (Europe/Rome)
#endif
    {
        // spring forward: day before 07:00 -> change day 07:00 is 23 h
        time_t a = mk(sY, sM, sD - 1, 7, 0), b = next_occurrence(7, 0, 0, a);
        CHECK(b == mk(sY, sM, sD, 7, 0));
        CHECK(b - a == 23 * 3600 && lt(b).tm_hour == 7);
        time_t c = next_occurrence(7, 0, 0, b);  // following day is a normal 24 h
        CHECK(c - b == 24 * 3600);
        // asked from the evening before the change
        CHECK(next_occurrence(7, 0, 0, mk(sY, sM, sD - 1, 23, 0)) == b);
        // fall back: 25 h
        time_t d = mk(fY, fM, fD - 1, 7, 0), e = next_occurrence(7, 0, 0, d);
        CHECK(e == mk(fY, fM, fD, 7, 0));
        CHECK(e - d == 25 * 3600 && lt(e).tm_hour == 7);
        // weekly alarm over the change (Sunday 07:00 weekly, from previous Sunday)
        time_t w = mk(sY, sM, sD - 7, 7, 0, 1);
        CHECK(next_occurrence(7, 0, 0x40, w) == mk(sY, sM, sD, 7, 0));
        // nonexistent local time 02:30 on the spring change: must give a sane later time, not loop or go backwards
        time_t now2 = mk(sY, sM, sD - 1, 12, 0);
        time_t g = next_occurrence(2, 30, 0, now2);
        CHECK(g > now2 && g - now2 < 48 * 3600);
        // ambiguous 02:30 on the fall change: first or second, but exactly one ring
        time_t now3 = mk(fY, fM, fD - 1, 12, 0);
        time_t h = next_occurrence(2, 30, 0, now3);
        CHECK(h > now3 && h - now3 < 48 * 3600);
        CHECK(next_occurrence(2, 30, 0, h) - h > 20 * 3600);
    }

    // due/next/fired
    Spec sp[kMax] = {};
    State st = {};
    st.snooze_slot = -1;
    sp[2] = Spec{1, 1, 7, 0, 0x1F};
    sp[5] = Spec{1, 1, 22, 15, 0};
    now = mk(2026, 12, 11, 6, 59, 59);  // Friday
    CHECK(due(sp, kMax, st, now) == -1);
    int sl = -9;
    CHECK(next(sp, kMax, st, now, &sl) == mk(2026, 12, 11, 7, 0) && sl == 2);
    now = mk(2026, 12, 11, 7, 0, 0);
    CHECK(due(sp, kMax, st, now) == 2);
    now = mk(2026, 12, 11, 7, 0, 58);  // deep-sleep wake a bit late still rings
    CHECK(due(sp, kMax, st, now) == 2);
    CHECK(next(sp, kMax, st, now, &sl) == mk(2026, 12, 11, 7, 0) && sl == 2);
    CHECK(!mark_fired(sp, kMax, st, 2, now));
    CHECK(due(sp, kMax, st, now) == -1);                  // not twice
    CHECK(due(sp, kMax, st, mk(2026, 12, 11, 7, 0, 59)) == -1);
    CHECK(next(sp, kMax, st, now, &sl) == mk(2026, 12, 11, 22, 15) && sl == 5);
    CHECK(due(sp, kMax, st, mk(2026, 12, 11, 7, 1, 0)) == -1);  // missed after 59 s
    // Friday evening one-shot, then weekend skipping for slot 2
    now = mk(2026, 12, 11, 22, 15, 5);
    CHECK(due(sp, kMax, st, now) == 5);
    CHECK(mark_fired(sp, kMax, st, 5, now));  // one-shot reports
    sp[5].enabled = 0;
    CHECK(next(sp, kMax, st, now, &sl) == mk(2026, 12, 14, 7, 0) && sl == 2);  // Monday
    // adding an alarm for the current minute must not ring immediately
    sp[3] = Spec{1, 1, 22, 15, 0};
    State st2 = st;
    consume_past(sp, st2, 3, now);
    CHECK(due(sp, kMax, st2, now) != 3);
    CHECK(next(sp, kMax, st2, now, &sl) <= mk(2026, 12, 14, 7, 0));

    // snooze
    State st3 = {};
    st3.snooze_slot = -1;
    Spec s1[kMax] = {};
    s1[0] = Spec{1, 1, 7, 0, 0};
    now = mk(2026, 12, 12, 7, 0, 3);
    CHECK(due(s1, kMax, st3, now) == 0);
    mark_fired(s1, kMax, st3, 0, now);
    s1[0].enabled = 0;  // one-shot disables itself
    set_snooze(st3, 0, now, 9);
    CHECK(next(s1, kMax, st3, now, &sl) == now + 540 && sl == -1);
    CHECK(due(s1, kMax, st3, now + 539) == -1);
    CHECK(due(s1, kMax, st3, now + 540) == 0);
    mark_fired(s1, kMax, st3, 0, now + 540);
    CHECK(st3.snooze_at == 0);
    CHECK(due(s1, kMax, st3, now + 541) == -1);
    set_snooze(st3, 0, now, 9);
    CHECK(due(s1, kMax, st3, now + 540 + 60) == -1 && st3.snooze_at == 0);  // stale snooze dropped
    CHECK(next(s1, kMax, st3, now, &sl) == 0);
}

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0); puts("jrt"); test_jrt(); puts("alarms");
    test_alarms();
    printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
