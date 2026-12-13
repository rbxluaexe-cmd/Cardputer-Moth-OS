// STUDIO Files: folder pool, sorting and formatting helpers.
#include "files_dir.h"
#include <algorithm>
#include <ctype.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"

namespace studio::files {
using namespace jx;

namespace {

constexpr size_t kRec = 9;  // flag + size + mtime before the name

bool ends_ci(const char *s, const char *ext)
{
    size_t a = strlen(s), b = strlen(ext);
    if (a < b) return false;
    for (size_t i = 0; i < b; i++)
        if (tolower((unsigned char)s[a - b + i]) != ext[i]) return false;
    return true;
}

struct ScanCtx {
    Dir *d;
    size_t used, cap;
};

bool scan_cb(void *c, const char *name, bool is_dir, long size, time_t mtime)
{
    ScanCtx *s = (ScanCtx *)c;
    Dir *d = s->d;
    if (name[0] == '.') return true;                                    // hidden
    if (is_dir && ci_eq(name, "System Volume Information")) return true;
    size_t len = strlen(name);
    if (len > 255) return true;
    if (d->n >= kMaxEntries || s->used + kRec + len + 1 > s->cap) {
        d->truncated = true;
        return false;  // stop reading the folder
    }
    d->off[d->n++] = (uint16_t)s->used;
    char *p = d->pool + s->used;
    p[0] = is_dir ? 1 : 0;
    uint32_t sz = size < 0 ? 0 : (uint32_t)size;
    uint32_t mt = mtime < 0 ? 0 : (uint32_t)mtime;
    memcpy(p + 1, &sz, 4);
    memcpy(p + 5, &mt, 4);
    memcpy(p + kRec, name, len + 1);
    s->used += kRec + len + 1;
    if (is_dir) d->nfolders++;
    return true;
}

}  // namespace

int nat_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (isdigit(ca) && isdigit(cb)) {
            const char *ea = a, *eb = b;
            while (*a == '0' && isdigit((unsigned char)a[1])) a++;
            while (*b == '0' && isdigit((unsigned char)b[1])) b++;
            const char *sa = a, *sb = b;
            while (isdigit((unsigned char)*ea)) ea++;
            while (isdigit((unsigned char)*eb)) eb++;
            ptrdiff_t la = ea - sa, lb = eb - sb;
            if (la != lb) return la < lb ? -1 : 1;
            int c = strncmp(sa, sb, (size_t)la);
            if (c) return c < 0 ? -1 : 1;
            a = ea;
            b = eb;
            continue;
        }
        int la = ca < 128 ? tolower(ca) : ca, lb = cb < 128 ? tolower(cb) : cb;
        if (la != lb) return la < lb ? -1 : 1;
        a++;
        b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}

bool ci_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return !*a && !*b;
}

Kind kind_of(const char *name)
{
    if (media::is_audio(name)) return Kind::Audio;
    static const char *const kText[] = {".txt", ".md", ".csv", ".log", ".ini", ".json", ".jrt", ".cfg", ".py", ".lua", ".luau"};
    for (const char *e : kText)
        if (ends_ci(name, e)) return Kind::Text;
    return Kind::Other;
}

const char *type_label(const char *name, bool is_dir, char *buf, size_t cap)
{
    if (is_dir) { snprintf(buf, cap, "Folder"); return buf; }
    if (media::is_audio(name)) { snprintf(buf, cap, ends_ci(name, ".wav") ? "WAV audio" : "MP3 audio"); return buf; }
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || !dot[1] || strlen(dot) > 6) { snprintf(buf, cap, "File"); return buf; }
    size_t k = 0;
    for (const char *p = dot + 1; *p && k + 1 < cap; p++) buf[k++] = (char)toupper((unsigned char)*p);
    buf[k] = 0;
    snprintf(buf + k, cap - k, kind_of(name) == Kind::Text ? " text" : " file");
    return buf;
}

Dir::~Dir()
{
    free(pool);
    free(off);
}

uint32_t Dir::size(int i) const
{
    uint32_t v;
    memcpy(&v, pool + off[i] + 1, 4);
    return v;
}

time_t Dir::mtime(int i) const
{
    uint32_t v;
    memcpy(&v, pool + off[i] + 5, 4);
    return (time_t)v;
}

int Dir::find(const char *nm) const
{
    for (int i = 0; i < n; i++)
        if (!strcmp(name(i), nm)) return i;
    return -1;
}

std::unique_ptr<Dir> Dir::scan(const char *path)
{
    std::unique_ptr<Dir> d(new (std::nothrow) Dir());
    if (!d) return nullptr;
    snprintf(d->path, sizeof d->path, "%s", path);
    size_t cap = 28672;
    while (cap >= 4096 && !d->pool) {
        d->pool = (char *)malloc(cap);
        if (!d->pool) cap /= 2;
    }
    d->off = (uint16_t *)malloc(sizeof(uint16_t) * kMaxEntries);
    if (!d->pool || !d->off) return d;  // ok stays false
    ScanCtx sc{d.get(), 0, cap};
    int r = storage::list_dir(path, scan_cb, &sc);
    if (r < 0) return d;
    d->ok = true;
    const char *pool = d->pool;
    std::sort(d->off, d->off + d->n, [pool](uint16_t a, uint16_t b) {
        bool da = pool[a] == 1, db = pool[b] == 1;
        if (da != db) return da;
        int c = nat_cmp(pool + a + kRec, pool + b + kRec);
        if (c) return c < 0;
        return strcmp(pool + a + kRec, pool + b + kRec) < 0;
    });
    if (sc.used && sc.used < cap) {  // give the unused part of the pool back
        char *p = (char *)realloc(d->pool, sc.used);
        if (p) d->pool = p;
    }
    if (d->n && d->n < kMaxEntries) {
        uint16_t *o = (uint16_t *)realloc(d->off, sizeof(uint16_t) * (size_t)d->n);
        if (o) d->off = o;
    }
    return d;
}

void fmt_size(char *out, size_t cap, uint64_t b)
{
    if (b < 1024) { snprintf(out, cap, "%u B", (unsigned)b); return; }
    static const char *const unit[] = {"KB", "MB", "GB", "TB"};
    double v = (double)b;
    int u = -1;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; u++; }
    if (v >= 100.0) snprintf(out, cap, "%.0f %s", v, unit[u]);
    else snprintf(out, cap, "%.1f %s", v, unit[u]);
}

bool fmt_stamp(char *out, size_t cap, time_t t)
{
    out[0] = 0;
    if (t < 631152000) return false;  // before 1990: FAT default / never set
    struct tm tm = clock::local(t);
    static const char *const mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    snprintf(out, cap, "%d %s %d %02d:%02d", tm.tm_mday, mo[tm.tm_mon % 12], tm.tm_year + 1900, tm.tm_hour, tm.tm_min);
    return true;
}

const char *check_name(const char *typed, char *out, size_t cap)
{
    size_t a = 0, b = strlen(typed);
    while (a < b && (unsigned char)typed[a] <= ' ') a++;
    while (b > a && ((unsigned char)typed[b - 1] <= ' ' || typed[b - 1] == '.')) b--;
    if (b <= a) { out[0] = 0; return "A name cannot be empty"; }
    if (b - a >= cap) { out[0] = 0; return "Name is too long"; }
    memcpy(out, typed + a, b - a);
    out[b - a] = 0;
    for (size_t i = 0; out[i]; i++) {
        unsigned char c = (unsigned char)out[i];
        if (c < 32 || strchr("\\/:*?\"<>|", c)) return "No \\ / : * ? \" < > | in names";
    }
    if (out[0] == '.') return "A name cannot start with a dot";
    return nullptr;
}

}  // namespace studio::files
