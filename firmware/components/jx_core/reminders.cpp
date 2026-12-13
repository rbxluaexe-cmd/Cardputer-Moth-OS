// Reminders: a small sorted list in /data/school/reminders.bin, rung by the shell in both systems.
// Platform-free (also runs in the PC simulator). Times are UTC; repeats are computed in local time.
#include "jx_core.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "jx_util.h"

namespace jx::reminders {

namespace {
constexpr const char *kDir = "/data/school";
constexpr const char *kPath = "/data/school/reminders.bin";
constexpr uint32_t kMagic = 0x4D52584Au;  // "JXRM"
constexpr uint16_t kVersion = 1;
constexpr time_t kMissWindow = 12 * 3600;  // older than this when first seen: no ring, just shown as overdue

struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    uint32_t next_id;
    uint32_t reserved;
};
static_assert(sizeof(Reminder) == 88, "file format: Reminder must stay 88 bytes");

struct Snooze { uint32_t id; uint32_t pad; int64_t at; };

// The file image is the list itself (header + records), so loading and saving need no extra 4 KB buffers.
struct FileImage {
    Header h;
    Reminder r[kMax];
};
FileImage s_img;
Reminder *const s_r = s_img.r;
int s_n;
uint32_t s_next_id = 1;
bool s_loaded, s_failed;
Snooze s_snz;

// sort key: 0 undone timed, 1 undone untimed, 2 done
int group(const Reminder &r) { return r.done ? 2 : (r.when ? 0 : 1); }

bool before(const Reminder &a, const Reminder &b)
{
    int ga = group(a), gb = group(b);
    if (ga != gb) return ga < gb;
    if (ga == 0 && a.when != b.when) return a.when < b.when;
    return ga == 2 ? a.id > b.id : a.id < b.id;  // done: newest first; untimed: oldest first
}

void sort()
{
    for (int i = 1; i < s_n; i++) {  // insertion sort: tiny, stable
        Reminder v = s_r[i];
        int j = i - 1;
        while (j >= 0 && before(v, s_r[j])) { s_r[j + 1] = s_r[j]; j--; }
        s_r[j + 1] = v;
    }
}

bool save()
{
    s_img.h = Header{kMagic, kVersion, (uint16_t)s_n, s_next_id, 0};
    storage::ensure_dir(kDir);
    bool ok = storage::write_atomic(kPath, &s_img, sizeof(Header) + sizeof(Reminder) * s_n);
    if (ok) s_failed = false;  // a good file has replaced the damaged one
    return ok;
}

void save_snooze() { settings::set_blob("rem_snz", &s_snz, sizeof s_snz); }

void sanitize(Reminder &r)
{
    r.text[sizeof r.text - 1] = 0;
    if (r.repeat > (uint8_t)Repeat::Monthly) r.repeat = 0;
    r.done = r.done ? 1 : 0;
    r.rung = r.rung ? 1 : 0;
    if (!r.when) r.repeat = 0;
    if (r.repeat != (uint8_t)Repeat::Monthly) r.day = 0;
    else if (r.day < 1 || r.day > 31) r.day = (uint8_t)clock::local(r.when).tm_mday;
}

void load()
{
    if (s_loaded) return;
    s_loaded = true;
    s_n = 0;
    s_failed = false;
    long n = storage::read_all(kPath, &s_img, sizeof s_img);
    const Header h = s_img.h;
    if (n >= (long)sizeof(Header) && h.magic == kMagic && h.version == kVersion && h.count <= kMax &&
        (long)(sizeof h + sizeof(Reminder) * h.count) <= n) {
        s_n = h.count;
        s_next_id = h.next_id ? h.next_id : 1;
        for (int i = 0; i < s_n; i++) {
            sanitize(s_r[i]);
            if (s_r[i].id >= s_next_id) s_next_id = s_r[i].id + 1;
        }
        sort();
    } else {
        s_n = 0;
        s_failed = n > 0;  // a damaged non-empty file; a missing or empty one is just empty
    }
    if (!settings::get_blob("rem_snz", &s_snz, sizeof s_snz)) memset(&s_snz, 0, sizeof s_snz);
}

int idx(uint32_t id)
{
    for (int i = 0; i < s_n; i++)
        if (s_r[i].id == id) return i;
    return -1;
}

// Next occurrence of a repeating reminder strictly after `after`, keeping its local wall-clock time.
time_t advance(const Reminder &r, time_t after)
{
    if (!r.when || r.repeat == (uint8_t)Repeat::None) return r.when;
    struct tm base = clock::local(r.when);
    time_t t = r.when;
    // jump close to `after` first so a long-missed daily reminder doesn't loop thousands of times
    if (after > t + 40 * 86400 && r.repeat != (uint8_t)Repeat::Monthly) {
        long days = (long)((after - t) / 86400) - 8;
        if (r.repeat == (uint8_t)Repeat::Weekly || r.repeat == (uint8_t)Repeat::Weekdays) days -= days % 7;
        struct tm m = base;
        m.tm_mday += (int)days;
        m.tm_isdst = -1;
        t = mktime(&m);
        base = clock::local(t);
    }
    for (int guard = 0; guard < 2000 && t <= after; guard++) {
        struct tm m = base;
        switch ((Repeat)r.repeat) {
            case Repeat::Daily: m.tm_mday += 1; break;
            case Repeat::Weekly: m.tm_mday += 7; break;
            case Repeat::Weekdays: {
                int w = base.tm_wday;  // 0 = Sunday
                m.tm_mday += (w == 5) ? 3 : (w == 6) ? 2 : 1;
                break;
            }
            case Repeat::Monthly: {
                struct tm orig = clock::local(r.when);
                int want = r.day ? r.day : orig.tm_mday;  // Jan 31 -> Feb 28 -> Mar 31
                m.tm_mon += 1;
                m.tm_mday = 1;
                m.tm_isdst = -1;
                mktime(&m);  // normalise month/year
                static const int kLen[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
                int y = m.tm_year + 1900;
                int len = kLen[m.tm_mon] + (m.tm_mon == 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
                m.tm_mday = want < len ? want : len;
                m.tm_hour = orig.tm_hour;
                m.tm_min = orig.tm_min;
                m.tm_sec = 0;
                break;
            }
            default: return t;
        }
        m.tm_isdst = -1;
        t = mktime(&m);
        base = clock::local(t);
    }
    return t;
}

// Reminders whose time passed long ago (device off, flat battery) are not rung late: one-offs become
// overdue, repeating ones move on. Returns true if something changed.
bool settle(time_t now)
{
    bool changed = false;
    for (int i = 0; i < s_n; i++) {
        Reminder &r = s_r[i];
        if (r.done || !r.when || r.rung || r.when > now - kMissWindow) continue;
        if (r.repeat) r.when = advance(r, now);
        else r.rung = 1;
        changed = true;
    }
    if (changed) { sort(); save(); }
    return changed;
}

// A time the user sets that has already passed does not ring at once (that would pop up over what they are
// typing): a one-off just shows as overdue, a repeating one starts at its next turn.
void no_ring_if_past(Reminder &r)
{
    time_t now = clock::now();
    if (!clock::valid() || r.done || !r.when || r.when > now) return;
    if (r.repeat) r.when = advance(r, now);
    else r.rung = 1;
}
}  // namespace

void init()
{
    s_loaded = false;
    load();
}

bool load_failed() { load(); return s_failed; }
int count() { load(); return s_n; }
Reminder get(int i) { load(); return (i >= 0 && i < s_n) ? s_r[i] : Reminder{}; }
int find(uint32_t id) { load(); return idx(id); }

uint32_t add(const Reminder &in)
{
    load();
    if (s_n >= kMax) return 0;
    Reminder r = in;
    r.day = 0;
    sanitize(r);
    r.id = s_next_id++;
    r.rung = 0;
    no_ring_if_past(r);
    s_r[s_n++] = r;
    sort();
    if (!save()) {  // disk full / damaged: undo, so the list never shows what isn't stored
        int i = idx(r.id);
        memmove(&s_r[i], &s_r[i + 1], sizeof(Reminder) * (s_n - i - 1));
        s_n--;
        return 0;
    }
    return r.id;
}

bool update(uint32_t id, const Reminder &in)
{
    load();
    int i = idx(id);
    if (i < 0) return false;
    Reminder r = in;
    if (r.when != s_r[i].when || r.repeat != s_r[i].repeat) r.day = 0;  // re-anchor the monthly day
    sanitize(r);
    r.id = id;
    if (r.when != s_r[i].when || r.done != s_r[i].done) {
        r.rung = 0;  // a new time rings again...
        no_ring_if_past(r);  // ...unless it has already passed
    }
    s_r[i] = r;
    if (s_snz.id == id) { s_snz = Snooze{}; save_snooze(); }
    sort();
    return save();
}

bool remove(uint32_t id)
{
    load();
    int i = idx(id);
    if (i < 0) return false;
    memmove(&s_r[i], &s_r[i + 1], sizeof(Reminder) * (s_n - i - 1));
    s_n--;
    if (s_snz.id == id) { s_snz = Snooze{}; save_snooze(); }
    return save();
}

bool set_done(uint32_t id, bool done)
{
    load();
    int i = idx(id);
    if (i < 0) return false;
    Reminder &r = s_r[i];
    if (done && r.repeat && r.when) {
        r.when = advance(r, clock::now() > r.when ? clock::now() : r.when);
        r.rung = 0;
    } else {
        r.done = done ? 1 : 0;
        if (!done) r.rung = r.when && r.when <= clock::now() ? 1 : 0;  // un-ticking a past one: overdue, no ring
    }
    if (s_snz.id == id) { s_snz = Snooze{}; save_snooze(); }
    sort();
    return save();
}

void snooze(uint32_t id, int minutes)
{
    load();
    if (idx(id) < 0 || minutes <= 0) return;
    s_snz.id = id;
    s_snz.at = (int64_t)clock::now() + minutes * 60;
    save_snooze();
}

int remove_done()
{
    load();
    int k = 0;
    for (int i = 0; i < s_n; i++)
        if (!s_r[i].done) s_r[k++] = s_r[i];
    int removed = s_n - k;
    s_n = k;
    if (removed) save();
    return removed;
}

int due_today()
{
    load();
    if (!clock::valid()) return 0;
    struct tm m = clock::local();
    m.tm_hour = 23;
    m.tm_min = 59;
    m.tm_sec = 59;
    m.tm_isdst = -1;
    time_t eod = mktime(&m);
    int n = 0;
    for (int i = 0; i < s_n; i++)
        if (!s_r[i].done && s_r[i].when && s_r[i].when <= eod) n++;
    return n;
}

time_t next(uint32_t *id_out)
{
    load();
    if (id_out) *id_out = 0;
    if (!clock::valid()) return 0;
    time_t best = 0;
    uint32_t bid = 0;
    if (s_snz.id && idx(s_snz.id) >= 0) { best = (time_t)s_snz.at; bid = s_snz.id; }
    for (int i = 0; i < s_n; i++) {
        const Reminder &r = s_r[i];
        if (r.done || !r.when || r.rung) continue;
        if (!best || r.when < best) { best = r.when; bid = r.id; }
    }
    if (id_out) *id_out = bid;
    return best;
}

uint32_t due(time_t now)
{
    load();
    if (!clock::valid()) return 0;
    settle(now);
    if (s_snz.id && now >= (time_t)s_snz.at) {
        if (idx(s_snz.id) >= 0 && !s_r[idx(s_snz.id)].done) return s_snz.id;
        s_snz = Snooze{};
        save_snooze();
    }
    for (int i = 0; i < s_n; i++) {
        const Reminder &r = s_r[i];
        if (!r.done && r.when && !r.rung && r.when <= now) return r.id;
    }
    return 0;
}

void ring_started(uint32_t id)
{
    load();
    if (s_snz.id == id) { s_snz = Snooze{}; save_snooze(); }
    int i = idx(id);
    if (i < 0) return;
    Reminder &r = s_r[i];
    if (r.repeat && r.when) r.when = advance(r, clock::now());
    else r.rung = 1;
    sort();
    save();
}

}  // namespace jx::reminders
