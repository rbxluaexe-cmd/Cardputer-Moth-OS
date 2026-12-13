// Timetable store: data model, file format, cache.
//
// FILE FORMAT  /data/school/timetable.txt   (UTF-8 text, one record per line, '\n' or '\r\n')
//   janus-timetable 1                      version header (first line; later versions are read leniently)
//   days 6                                 5 = Monday..Friday, 6 = Monday..Saturday
//   period 1 08:00 09:00                   bell schedule, period number 1..10, start and end (H:MM or HH:MM, 24 h).
//   period 2 09:00 10:00                   Shared by all days. The number of periods = the highest number present.
//   subject 0 3 MAT|Matematica|12          subject <id 0..23> <colour 0..7> <code>|<name>|<default room>
//   lesson 1 2 0                           lesson <day 1..6 = Mon..Sat> <period 1..10> <subject id> [room override]
//   lesson 1 3 4 Lab 2                     (the room override is the rest of the line)
//   # anything                             comments and unknown lines are ignored, so the file survives edits by hand,
//                                          by the PC app, and by newer versions that add records.
// Limits: names <= 20 bytes, codes <= 4, rooms <= 10. '|' is not allowed inside text (replaced by '/').
// Later lines win over earlier ones. A lesson that points at a missing subject is ignored. A file with no
// recognised line at all is treated as damaged: it is renamed to timetable.bad and the welcome screen shows.
// Saving always goes through jx::storage::write_atomic.
#include "timetable_store.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"

namespace school::tt {

namespace {
Data s_data;
bool s_loaded = false, s_exists = false, s_damage = false;
uint32_t s_rev = 1;
constexpr size_t kReadCap = 8192;
constexpr size_t kWriteCap = 6144;

bool is_alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
void copy_n(char *d, size_t cap, const char *s)
{
    size_t i = 0;
    if (s)
        for (; i + 1 < cap && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
const char *skip_sp(const char *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return p;
}
}  // namespace

void sanitize(char *s, size_t maxlen)
{
    for (char *p = s; *p; p++) {
        if ((unsigned char)*p < 0x20 || *p == 0x7F) *p = ' ';
        else if (*p == '|') *p = '/';
    }
    size_t n = strlen(s);
    if (n > maxlen) {
        n = maxlen;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;  // do not cut a UTF-8 sequence
        s[n] = 0;
    }
    while (n > 0 && s[n - 1] == ' ') s[--n] = 0;
    size_t lead = 0;
    while (s[lead] == ' ') lead++;
    if (lead) memmove(s, s + lead, strlen(s + lead) + 1);
}

void make_code(const char *name, char *code)
{
    int words = 0;
    bool in = false;
    for (const char *p = name; *p; p++) {
        bool w = is_alnum(*p) || (unsigned char)*p >= 0x80;
        if (w && !in) words++;
        in = w;
    }
    int n = 0;
    if (words <= 1) {
        for (const char *p = name; *p && n < 3; p++)
            if (is_alnum(*p)) code[n++] = up(*p);
    } else {
        in = false;
        for (const char *p = name; *p && n < kCodeLen; p++) {
            bool w = is_alnum(*p) || (unsigned char)*p >= 0x80;
            if (w && !in && is_alnum(*p)) code[n++] = up(*p);
            in = w;
        }
    }
    if (!n) code[n++] = '?';
    code[n] = 0;
}

void set_defaults(Data &d)
{
    memset(&d, 0, sizeof d);
    d.saturday = 1;
    d.nperiods = 6;
    for (int i = 0; i < kMaxPeriods; i++) {
        d.periods[i].start = (uint16_t)(8 * 60 + i * 60);
        d.periods[i].end = (uint16_t)(8 * 60 + i * 60 + 60);
    }
    for (auto &day : d.lessons)
        for (auto &l : day) l.subject = kNone;
}

int subject_count(const Data &d)
{
    int n = 0;
    for (auto &s : d.subjects) n += s.used ? 1 : 0;
    return n;
}
int lessons_using(const Data &d, int subject)
{
    int n = 0;
    for (int dy = 0; dy < kDays; dy++)
        for (int p = 0; p < d.nperiods; p++) n += d.lessons[dy][p].subject == subject ? 1 : 0;
    return n;
}
int lesson_count(const Data &d)
{
    int n = 0;
    for (int dy = 0; dy < kDays; dy++)
        for (int p = 0; p < d.nperiods; p++) n += d.lessons[dy][p].subject != kNone ? 1 : 0;
    return n;
}
const char *room_of(const Data &d, int day, int period)
{
    const Lesson &l = d.lessons[day][period];
    if (l.subject == kNone || l.subject >= kMaxSubjects || !d.subjects[l.subject].used) return "";
    return l.room[0] ? l.room : d.subjects[l.subject].room;
}
int school_days(const Data &d) { return d.saturday ? 6 : 5; }

// ------------------------------------------------------------------------------------------ parser
static bool parse_hm(const char *s, int *minutes)
{
    int h, m, n = 0;
    if (sscanf(s, "%d:%d%n", &h, &m, &n) < 2 || h < 0 || h > 23 || m < 0 || m > 59) return false;
    *minutes = h * 60 + m;
    return true;
}

int parse(Data &d, const char *text, size_t len)
{
    set_defaults(d);
    int recognised = 0, max_period = 0;
    size_t pos = 0;
    char line[200];
    while (pos < len) {
        size_t e = pos;
        while (e < len && text[e] != '\n') e++;
        size_t n = e - pos;
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, text + pos, n);
        line[n] = 0;
        pos = e + 1;
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ' || line[n - 1] == '\t')) line[--n] = 0;
        const char *p = skip_sp(line);
        if (!*p || *p == '#') continue;
        if (!strncmp(p, "janus-timetable", 15)) {
            recognised++;
        } else if (!strncmp(p, "days ", 5)) {
            int v = atoi(p + 5);
            if (v == 5 || v == 6) { d.saturday = v == 6; recognised++; }
        } else if (!strncmp(p, "period ", 7)) {
            int idx = 0, used = 0;
            char a[16] = "", b[16] = "";
            if (sscanf(p + 7, "%d %15s %15s%n", &idx, a, b, &used) < 3) continue;
            int s0, s1;
            if (idx < 1 || idx > kMaxPeriods || !parse_hm(a, &s0) || !parse_hm(b, &s1) || s1 <= s0) continue;
            d.periods[idx - 1].start = (uint16_t)s0;
            d.periods[idx - 1].end = (uint16_t)s1;
            if (idx > max_period) max_period = idx;
            recognised++;
        } else if (!strncmp(p, "subject ", 8)) {
            int id = -1, col = 0, used = 0;
            if (sscanf(p + 8, "%d %d%n", &id, &col, &used) < 2 || id < 0 || id >= kMaxSubjects) continue;
            const char *rest = skip_sp(p + 8 + used);
            char tmp[96];
            copy_n(tmp, sizeof tmp, rest);
            char *b1 = strchr(tmp, '|');
            char *b2 = b1 ? strchr(b1 + 1, '|') : nullptr;
            char code[32] = "", name[48] = "", room[32] = "";
            if (b2) {
                *b1 = 0; *b2 = 0;
                copy_n(code, sizeof code, tmp);
                copy_n(name, sizeof name, b1 + 1);
                copy_n(room, sizeof room, b2 + 1);
            } else if (b1) {
                *b1 = 0;
                copy_n(code, sizeof code, tmp);
                copy_n(name, sizeof name, b1 + 1);
            } else {
                copy_n(name, sizeof name, tmp);
            }
            sanitize(name, kNameLen);
            sanitize(code, kCodeLen);
            sanitize(room, kRoomLen);
            if (!name[0]) continue;
            Subject &s = d.subjects[id];
            s.used = 1;
            s.color = (uint8_t)((col >= 0 && col < kPaletteSize) ? col : id % kPaletteSize);
            copy_n(s.name, sizeof s.name, name);
            if (code[0]) copy_n(s.code, sizeof s.code, code);
            else make_code(name, s.code);
            copy_n(s.room, sizeof s.room, room);
            recognised++;
        } else if (!strncmp(p, "lesson ", 7)) {
            int dy = 0, pe = 0, sid = 0, used = 0;
            if (sscanf(p + 7, "%d %d %d%n", &dy, &pe, &sid, &used) < 3) continue;
            if (dy < 1 || dy > kDays || pe < 1 || pe > kMaxPeriods || sid < 0 || sid >= kMaxSubjects) continue;
            Lesson &l = d.lessons[dy - 1][pe - 1];
            l.subject = (uint8_t)sid;
            char room[32];
            copy_n(room, sizeof room, skip_sp(p + 7 + used));
            sanitize(room, kRoomLen);
            copy_n(l.room, sizeof l.room, room);
            recognised++;
        }
        // anything else: ignored
    }
    if (max_period > 0) d.nperiods = (uint8_t)max_period;
    // lessons pointing at missing subjects or beyond the periods are dropped
    for (int dy = 0; dy < kDays; dy++)
        for (int pe = 0; pe < kMaxPeriods; pe++) {
            Lesson &l = d.lessons[dy][pe];
            if (l.subject != kNone && (l.subject >= kMaxSubjects || !d.subjects[l.subject].used || pe >= d.nperiods)) {
                l.subject = kNone;
                l.room[0] = 0;
            }
        }
    return recognised;
}

#if defined(__GNUC__)
__attribute__((format(printf, 4, 5)))
#endif
static void put(char *out, size_t cap, size_t *n, const char *fmt, ...)
{
    if (*n == (size_t)-1) return;  // overflowed earlier
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(out + *n, cap - *n, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - *n) *n = (size_t)-1;
    else *n += (size_t)w;
}

size_t serialize(const Data &d, char *out, size_t cap)
{
    size_t n = 0;
    put(out, cap, &n, "janus-timetable 1\n");
    put(out, cap, &n, "days %d\n", d.saturday ? 6 : 5);
    for (int i = 0; i < d.nperiods; i++) {
        const Period &p = d.periods[i];
        put(out, cap, &n, "period %d %02d:%02d %02d:%02d\n", i + 1, p.start / 60, p.start % 60, p.end / 60, p.end % 60);
    }
    for (int i = 0; i < kMaxSubjects; i++) {
        const Subject &s = d.subjects[i];
        if (s.used) put(out, cap, &n, "subject %d %d %s|%s|%s\n", i, s.color, s.code, s.name, s.room);
    }
    for (int dy = 0; dy < kDays; dy++)
        for (int p = 0; p < d.nperiods; p++) {
            const Lesson &l = d.lessons[dy][p];
            if (l.subject == kNone) continue;
            if (l.room[0]) put(out, cap, &n, "lesson %d %d %d %s\n", dy + 1, p + 1, l.subject, l.room);
            else put(out, cap, &n, "lesson %d %d %d\n", dy + 1, p + 1, l.subject);
        }
    return n == (size_t)-1 ? 0 : n;
}

// ------------------------------------------------------------------------------------------ now logic
NowInfo now_info(const Data &d, int day, int sec)
{
    NowInfo r{Phase::NoLessons, -1, -1, -1, 0};
    if (day < 0 || day >= kDays) return r;
    for (int p = 0; p < d.nperiods; p++) {
        if (d.lessons[day][p].subject == kNone) continue;
        if (r.first < 0 || d.periods[p].start < d.periods[r.first].start) r.first = p;
    }
    if (r.first < 0) return r;
    int cur = -1, next = -1;
    for (int p = 0; p < d.nperiods; p++) {
        if (d.lessons[day][p].subject == kNone) continue;
        if (sec >= d.periods[p].start * 60 && sec < d.periods[p].end * 60) cur = p;
        else if (d.periods[p].start * 60 > sec && (next < 0 || d.periods[p].start < d.periods[next].start)) next = p;
    }
    if (cur >= 0) {
        r.phase = Phase::InLesson;
        r.cur = cur;
        r.next = next;
        r.secs_left = d.periods[cur].end * 60 - sec;
    } else if (next >= 0) {
        r.phase = sec < d.periods[r.first].start * 60 ? Phase::Before : Phase::Break;
        r.next = next;
        r.secs_left = d.periods[next].start * 60 - sec;
    } else {
        r.phase = Phase::After;
    }
    return r;
}

bool next_day_first(const Data &d, int day, int *out_day, int *out_period)
{
    int days = school_days(d);
    for (int k = 1; k <= 7; k++) {
        int dy = (day + k) % 7;
        if (dy >= days) continue;
        NowInfo n = now_info(d, dy, -1);
        if (n.first >= 0) {
            *out_day = dy;
            *out_period = n.first;
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------------------------------ cache + edits
static void load()
{
    s_loaded = true;
    s_exists = false;
    set_defaults(s_data);
    long sz = jx::storage::file_size(kPath);
    if (sz <= 0) return;
    size_t cap = (size_t)sz > kReadCap ? kReadCap : (size_t)sz;
    char *buf = (char *)malloc(cap + 1);
    if (!buf) return;
    long n = jx::storage::read_all(kPath, buf, cap);
    if (n > 0) {
        int rec = parse(s_data, buf, (size_t)n);
        if (rec > 0) {
            s_exists = true;
        } else {  // not a timetable: set it aside instead of overwriting it later
            set_defaults(s_data);
            char bad[48];
            snprintf(bad, sizeof bad, "%s", kPath);
            size_t l = strlen(bad);
            if (l > 4) strcpy(bad + l - 4, ".bad");
            jx::storage::remove(bad);
            jx::storage::rename(kPath, bad);
            s_damage = true;
        }
    }
    free(buf);
}

Data &data()
{
    if (!s_loaded) load();
    return s_data;
}
bool exists()
{
    data();
    return s_exists;
}
bool configured() { return lesson_count(data()) > 0; }
uint32_t revision() { return s_rev; }
void mark_changed() { s_rev++; }
void reload() { s_loaded = false; s_rev++; }
bool take_damage_notice()
{
    data();
    bool d = s_damage;
    s_damage = false;
    return d;
}

bool save()
{
    data();
    char *buf = (char *)malloc(kWriteCap);
    if (!buf) return false;
    size_t n = serialize(s_data, buf, kWriteCap);
    s_exists = true;  // the in-RAM timetable is the truth even when the disk write fails (the caller warns)
    bool ok = n > 0;
    if (ok) {
        jx::storage::ensure_dir("/data/school");
        ok = jx::storage::write_atomic(kPath, buf, n);
    }
    free(buf);
    s_rev++;
    return ok;
}

void clear_all()
{
    jx::storage::remove(kPath);
    set_defaults(s_data);
    s_loaded = true;
    s_exists = false;
    s_rev++;
}

bool set_lesson(int day, int period, int subject, const char *room)
{
    Data &d = data();
    if (day < 0 || day >= kDays || period < 0 || period >= kMaxPeriods) return false;
    Lesson &l = d.lessons[day][period];
    l.subject = (uint8_t)subject;
    l.room[0] = 0;
    if (subject != kNone && room) {
        char r[32];
        copy_n(r, sizeof r, room);
        sanitize(r, kRoomLen);
        if (strcmp(r, d.subjects[subject].room) != 0) copy_n(l.room, sizeof l.room, r);
    }
    return save();
}

int add_subject(const char *name)
{
    Data &d = data();
    char nm[48];
    copy_n(nm, sizeof nm, name);
    sanitize(nm, kNameLen);
    if (!nm[0]) return -1;
    int id = -1;
    for (int i = 0; i < kMaxSubjects; i++)
        if (!d.subjects[i].used) { id = i; break; }
    if (id < 0) return -1;
    int uses[kPaletteSize] = {};
    for (auto &s : d.subjects)
        if (s.used) uses[s.color % kPaletteSize]++;
    int best = 0;
    for (int c = 1; c < kPaletteSize; c++)
        if (uses[c] < uses[best]) best = c;
    Subject &s = d.subjects[id];
    memset(&s, 0, sizeof s);
    s.used = 1;
    s.color = (uint8_t)best;
    copy_n(s.name, sizeof s.name, nm);
    make_code(nm, s.code);
    save();
    return id;
}

bool delete_subject(int id)
{
    Data &d = data();
    if (id < 0 || id >= kMaxSubjects) return false;
    for (auto &day : d.lessons)
        for (auto &l : day)
            if (l.subject == id) { l.subject = kNone; l.room[0] = 0; }
    memset(&d.subjects[id], 0, sizeof d.subjects[id]);
    return save();
}

bool remove_period(int idx)
{
    Data &d = data();
    if (d.nperiods <= 1 || idx < 0 || idx >= d.nperiods) return false;
    for (int i = idx; i + 1 < kMaxPeriods; i++) {
        d.periods[i] = d.periods[i + 1];
        for (auto &day : d.lessons) day[i] = day[i + 1];
    }
    for (auto &day : d.lessons) { day[kMaxPeriods - 1].subject = kNone; day[kMaxPeriods - 1].room[0] = 0; }
    d.nperiods--;
    return save();
}

bool set_period(int idx, int start, int end)
{
    Data &d = data();
    if (idx < 0 || idx >= d.nperiods || end <= start) return false;
    d.periods[idx].start = (uint16_t)start;
    d.periods[idx].end = (uint16_t)end;
    return save();
}

bool add_period()
{
    Data &d = data();
    if (d.nperiods >= kMaxPeriods) return false;
    int s = d.periods[d.nperiods - 1].end;
    if (s > 23 * 60 - 1) s = 22 * 60;
    int e = s + 60 > 24 * 60 - 1 ? 24 * 60 - 1 : s + 60;
    d.periods[d.nperiods] = {(uint16_t)s, (uint16_t)e};
    d.nperiods++;
    return save();
}

bool set_saturday(bool on)
{
    data().saturday = on;
    return save();
}

}  // namespace school::tt
