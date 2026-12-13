#include "reminders_common.h"
#include <stdio.h>
#include <string.h>

namespace school::rem {
using namespace jx;

static const char *const kWd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

long day_number(int y, int m, int d)
{
    // days from civil (Howard Hinnant)
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

int days_in_month(int y, int m)
{
    static const int k[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    return k[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
}

time_t end_of_day(time_t now)
{
    struct tm m = clock::local(now);
    m.tm_hour = 23;
    m.tm_min = 59;
    m.tm_sec = 59;
    m.tm_isdst = -1;
    return mktime(&m);
}

Sec section_of(const Reminder &r, time_t now, time_t eod, bool valid)
{
    if (r.done) return Sec::Done;
    if (!r.when) return Sec::NoDate;
    if (!valid) return Sec::Upcoming;
    if (r.rung || r.when <= now) return Sec::Overdue;
    if (r.when <= eod) return Sec::Today;
    return Sec::Upcoming;
}

void hm_text(int h, int m, char *out, size_t cap)
{
    struct tm t = {};
    t.tm_hour = h;
    t.tm_min = m;
    char hm[12];
    clock::fmt_time(hm, sizeof hm, t);
    const char *ap = clock::ampm(t);
    if (ap[0]) snprintf(out, cap, "%s %s", hm, ap);
    else snprintf(out, cap, "%s", hm);
}

void date_text(time_t when, char *out, size_t cap)
{
    struct tm t = clock::local(when);
    char d[16];
    clock::fmt_date(d, sizeof d, t);
    struct tm n = clock::local();
    if (t.tm_year != n.tm_year) snprintf(out, cap, "%s %d", d, t.tm_year + 1900);
    else snprintf(out, cap, "%s", d);
}

void day_text(time_t when, char *out, size_t cap)
{
    if (!clock::valid()) { date_text(when, out, cap); return; }
    struct tm t = clock::local(when), n = clock::local();
    long diff = day_number(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) - day_number(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday);
    if (diff == 0) snprintf(out, cap, "Today");
    else if (diff == 1) snprintf(out, cap, "Tomorrow");
    else if (diff == -1) snprintf(out, cap, "Yesterday");
    else date_text(when, out, cap);
}

static const char *ordinal(int d)
{
    if (d % 100 >= 11 && d % 100 <= 13) return "th";
    switch (d % 10) {
        case 1: return "st";
        case 2: return "nd";
        case 3: return "rd";
        default: return "th";
    }
}

void due_text(const Reminder &r, char *out, size_t cap)
{
    out[0] = 0;
    if (!r.when) return;
    struct tm t = clock::local(r.when);
    char hm[16];
    hm_text(t.tm_hour, t.tm_min, hm, sizeof hm);
    switch ((reminders::Repeat)r.repeat) {
        case reminders::Repeat::Daily: snprintf(out, cap, "Every day %s", hm); return;
        case reminders::Repeat::Weekdays: snprintf(out, cap, "Every weekday %s", hm); return;
        case reminders::Repeat::Weekly: snprintf(out, cap, "Every %s %s", kWd[t.tm_wday % 7], hm); return;
        case reminders::Repeat::Monthly: snprintf(out, cap, "Every month, %d%s %s", t.tm_mday, ordinal(t.tm_mday), hm); return;
        default: break;
    }
    char day[24];
    day_text(r.when, day, sizeof day);
    snprintf(out, cap, "%s %s", day, hm);
}

const char *repeat_name(uint8_t rp)
{
    switch ((reminders::Repeat)rp) {
        case reminders::Repeat::Daily: return "Daily";
        case reminders::Repeat::Weekdays: return "Weekdays";
        case reminders::Repeat::Weekly: return "Weekly";
        case reminders::Repeat::Monthly: return "Monthly";
        default: return "None";
    }
}

void default_time(int *hour, int *minute)
{
    struct tm n = clock::local();
    int h = n.tm_hour + 1;
    int m = 0;
    if (h > 23) { h = 23; m = 59; }
    *hour = h;
    *minute = m;
}

void clip_text(const char *s, char *out, size_t cap, size_t max_bytes)
{
    size_t n = strlen(s);
    if (n <= max_bytes && n < cap) { memcpy(out, s, n + 1); return; }
    size_t k = max_bytes < cap - 4 ? max_bytes : cap - 4;
    while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;  // do not cut inside a UTF-8 sequence
    memcpy(out, s, k);
    memcpy(out + k, "...", 4);
}

}  // namespace school::rem
