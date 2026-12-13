#include "notes_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"

using namespace jx;

namespace school::notes {

namespace {

uint32_t s_seq = 1;

bool ends_txt(const char *name)
{
    size_t n = strlen(name);
    if (n < 5) return false;
    const char *e = name + n - 4;
    return e[0] == '.' && (e[1] == 't' || e[1] == 'T') && (e[2] == 'x' || e[2] == 'X') && (e[3] == 't' || e[3] == 'T');
}

// "n0012.txt" -> 12, else -1
int id_of(const char *name)
{
    if (name[0] != 'n') return -1;
    int v = 0, d = 0;
    const char *p = name + 1;
    while (*p >= '0' && *p <= '9' && d < 8) { v = v * 10 + (*p - '0'); p++; d++; }
    if (!d || strcmp(p, ".txt") != 0) return -1;
    return v;
}

struct ScanCtx {
    Info *arr;
    int n, cap;
    uint8_t sd;
    const char *dir;
};

bool scan_cb(void *vctx, const char *name, bool is_dir, long size, time_t mtime)
{
    ScanCtx *c = (ScanCtx *)vctx;
    if (is_dir || name[0] == '.' || !ends_txt(name) || strlen(name) >= sizeof(Info::file)) return true;
    int slot;
    if (c->n < c->cap) slot = c->n++;
    else {  // full: replace the oldest if this one is newer
        slot = 0;
        for (int i = 1; i < c->n; i++)
            if (c->arr[i].mtime < c->arr[slot].mtime) slot = i;
        if ((uint32_t)mtime <= c->arr[slot].mtime) return true;
    }
    Info &in = c->arr[slot];
    memset(&in, 0, sizeof in);
    snprintf(in.file, sizeof in.file, "%s", name);
    in.mtime = mtime > 0 ? (uint32_t)mtime : 0;
    in.sd = c->sd;
    char path[96], head[400];
    snprintf(path, sizeof path, "%s/%s", c->dir, name);
    long n = size > 0 ? storage::read_all(path, head, sizeof head) : 0;
    summarize(head, n > 0 ? (size_t)n : 0, in);
    return true;
}

// newest first; equal times: higher file name first (ids grow)
void sort_group(Info *a, int n)
{
    for (int i = 1; i < n; i++) {
        Info t = a[i];
        int j = i - 1;
        while (j >= 0 && (a[j].mtime < t.mtime || (a[j].mtime == t.mtime && strcmp(a[j].file, t.file) < 0))) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = t;
    }
}

struct CountCtx { int n; int max_id; };
bool count_cb(void *v, const char *name, bool is_dir, long, time_t)
{
    CountCtx *c = (CountCtx *)v;
    if (is_dir || name[0] == '.' || !ends_txt(name)) return true;
    c->n++;
    int id = id_of(name);
    if (id > c->max_id) c->max_id = id;
    return true;
}

int days_from_civil(int y, int m, int d)  // proleptic Gregorian, m 1..12
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

}  // namespace

void path_of(bool sd, const char *file, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", sd ? kSdDir : kDir, file);
}

void path_of(const Info &n, char *out, size_t cap) { path_of(n.sd != 0, n.file, out, cap); }

void summarize(const char *head, size_t n, Info &out)
{
    out.title[0] = 0;
    out.snip[0] = 0;
    // do not leave half a UTF-8 character at the cut of the head
    while (n > 0 && ((unsigned char)head[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0 && (unsigned char)head[n - 1] >= 0xC0) n--;
    size_t i = 0;
    while (i < n && (unsigned char)head[i] <= ' ') i++;
    size_t e = i;
    while (e < n && head[e] != '\n' && head[e] != '\r') e++;
    size_t te = e;
    while (te > i && (unsigned char)head[te - 1] <= ' ') te--;
    size_t tl = te - i;
    if (tl > sizeof out.title - 1) {
        tl = sizeof out.title - 1;
        while (tl > 0 && ((unsigned char)head[i + tl] & 0xC0) == 0x80) tl--;
    }
    memcpy(out.title, head + i, tl);
    out.title[tl] = 0;
    for (size_t k = 0; k < tl; k++)
        if ((unsigned char)out.title[k] < ' ') out.title[k] = ' ';
    if (!tl) snprintf(out.title, sizeof out.title, "Untitled");
    // body words
    size_t o = 0;
    bool space = true;
    for (size_t k = e; k < n && o < sizeof out.snip - 1; k++) {
        unsigned char c = (unsigned char)head[k];
        if (c <= ' ') {
            if (!space) { out.snip[o++] = ' '; space = true; }
        } else {
            out.snip[o++] = (char)c;
            space = false;
        }
    }
    while (o > 0 && out.snip[o - 1] == ' ') o--;
    // do not cut a character in half at the end
    if (o == sizeof out.snip - 1) {
        size_t q = o;
        while (q > 0 && ((unsigned char)out.snip[q - 1] & 0xC0) == 0x80) q--;
        if (q > 0 && (unsigned char)out.snip[q - 1] >= 0xC0) q--;
        o = q;
    }
    out.snip[o] = 0;
}

int scan(Info *out, int *n_internal, int *n_sd)
{
    ScanCtx a = {out, 0, kMaxInternal, 0, kDir};
    if (storage::data_ok()) storage::list_dir(kDir, scan_cb, &a);
    sort_group(out, a.n);
    ScanCtx b = {out + a.n, 0, kMaxSd, 1, kSdDir};
    if (storage::sd_ok()) storage::list_dir(kSdDir, scan_cb, &b);  // missing folder: -1, nothing added
    sort_group(out + a.n, b.n);
    if (n_internal) *n_internal = a.n;
    if (n_sd) *n_sd = b.n;
    return a.n + b.n;
}

bool new_name(bool sd, char *out, size_t cap)
{
    const char *dir = sd ? kSdDir : kDir;
    CountCtx c = {0, 0};
    storage::list_dir(dir, count_cb, &c);
    int id = settings::get_i("notes.next", 1);
    if (id < c.max_id + 1) id = c.max_id + 1;
    if (id < 1) id = 1;
    char path[96];
    for (int tries = 0; tries < 50; tries++, id++) {
        snprintf(out, cap, "n%04d.txt", id);
        path_of(sd, out, path, sizeof path);
        if (!storage::exists(path)) {
            settings::set_i("notes.next", id + 1);
            return true;
        }
    }
    return false;
}

void format_when(uint32_t mtime, char *out, size_t cap)
{
    out[0] = 0;
    if (mtime < 946684800u || !clock::valid()) return;  // before 2000: the clock was never set
    struct tm t = clock::local((time_t)mtime), n = clock::local();
    int diff = days_from_civil(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday) -
               days_from_civil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    if (diff <= 0) {
        char hm[12];
        clock::fmt_time(hm, sizeof hm, t);
        const char *ap = clock::ampm(t);
        if (ap[0]) snprintf(out, cap, "Today %s %s", hm, ap);
        else snprintf(out, cap, "Today %s", hm);
    } else if (diff == 1) {
        snprintf(out, cap, "Yesterday");
    } else {
        static const char *const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const char *m = mon[t.tm_mon % 12];
        if (t.tm_year == n.tm_year) snprintf(out, cap, "%d %s", t.tm_mday, m);
        else snprintf(out, cap, "%d %s %02d", t.tm_mday, m, (t.tm_year + 1900) % 100);
    }
}

uint32_t change_seq() { return s_seq; }
void bump() { s_seq++; }

int cached_count()
{
    static int cnt = -1;
    static uint32_t seen = 0;
    static int64_t at = 0;
    int64_t now = clock::now_ms();
    if (cnt < 0 || seen != s_seq || now - at > 60000 || now < at) {
        CountCtx c = {0, 0};
        if (storage::list_dir(kDir, count_cb, &c) < 0) c.n = 0;
        cnt = c.n;
        seen = s_seq;
        at = now;
    }
    return cnt;
}

}  // namespace school::notes
