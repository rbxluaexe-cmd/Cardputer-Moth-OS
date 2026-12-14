// JANUS Link protocol "JXL1": tagged commands from the PC app (spec: docs/dev/PHASE3_BRIEF.md).
// Platform-free: the same file runs on the device (console reader task) and in tools/sim/linksim.
// Only one command runs at a time (the line reader's thread), so the static buffers below are not shared.
#include "link.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"

#ifdef ESP_PLATFORM
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jx_boot.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "jx_userconf.h"
#endif

namespace jx::link {

// ============================ CRC-32 (IEEE, same as zlib.crc32) ============================
namespace {
struct CrcTable {
    uint32_t t[256];
    constexpr CrcTable() : t()
    {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
    }
};
constexpr CrcTable kCrc;  // 1 KB, in flash
}  // namespace

uint32_t crc32(uint32_t crc, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (n--) crc = kCrc.t[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// ============================ parsing ============================
int tokenize(char *s, char **argv, int max)
{
    int argc = 0;
    char *p = s;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *start = p, *w = p;
        if (*p == '"') {
            start = w = ++p;
            for (;;) {
                if (!*p) return -1;  // unterminated quote
                if (*p == '"') { p++; break; }
                if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
                *w++ = *p++;
            }
            if (*p && *p != ' ' && *p != '\t') return -1;  // "abc"def
        } else {
            while (*p && *p != ' ' && *p != '\t') p++;
            w = p;
        }
        bool more = *p != 0;
        if (more) p++;
        *w = 0;
        if (argc < max) argv[argc++] = start;
        if (!more) break;
    }
    return argc;
}

int path_root(const char *path, int *depth)
{
    if (depth) *depth = 0;
    if (!path || path[0] != '/') return -1;
    int root;
    const char *q;
    if (!strncmp(path, "/data", 5) && (path[5] == 0 || path[5] == '/')) { root = 0; q = path + 5; }
    else if (!strncmp(path, "/sd", 3) && (path[3] == 0 || path[3] == '/')) { root = 1; q = path + 3; }
    else return -1;
    int d = 0;
    while (*q) {  // *q == '/'
        const char *s = ++q;
        while (*q && *q != '/') {
            unsigned char c = (unsigned char)*q;
            if (c < 0x20 || c == 0x7F || strchr("\\:*?\"<>|", c)) return -1;
            q++;
        }
        size_t len = (size_t)(q - s);
        if (len == 0 || len > 255) return -1;          // empty component ("//", trailing '/') or too long
        if (s[len - 1] == '.' || s[len - 1] == ' ') return -1;  // ".", "..", "x." "x ": FAT/Windows rewrite these
        d++;
    }
    if (depth) *depth = d;
    return root;
}

static bool parse_u32(const char *s, uint32_t *out, int base = 10)
{
    if (!s || !*s) return false;
    char *e;
    errno = 0;
    unsigned long long v = strtoull(s, &e, base);
    if (*e || errno || v > 0xFFFFFFFFull || *s == '-' || *s == '+') return false;
    *out = (uint32_t)v;
    return true;
}

// ============================ output ============================
static char s_out[kMaxLine + 256];   // one formatted reply line
static char s_esc[kMaxLine + 64];    // one JSON-escaped string
// put's "<path>.part" lives in s_esc: put never JSON-escapes a string while it needs the name (saves 1 KB of RAM).
static char *const s_tmp = s_esc;
static_assert(sizeof s_esc >= kMaxLine + 6, "room for <path>.part");

// JSON string body (no quotes). Bytes >= 0x80 are copied as they are (UTF-8).
static const char *json(const char *s, char *dst = s_esc, size_t cap = sizeof s_esc)
{
    size_t n = 0;
    for (; *s && n + 7 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { dst[n++] = '\\'; dst[n++] = (char)c; }
        else if (c < 0x20) n += (size_t)snprintf(dst + n, cap - n, "\\u%04x", c);
        else dst[n++] = (char)c;
    }
    dst[n] = 0;
    return dst;
}

static size_t vfmt(int tag, const char *fmt, va_list ap)
{
    int n = snprintf(s_out, sizeof s_out, "#%d ", tag);
    int m = vsnprintf(s_out + n, sizeof s_out - (size_t)n - 1, fmt, ap);
    if (m < 0) m = 0;
    size_t len = (size_t)n + (size_t)m;
    if (len > sizeof s_out - 2) len = sizeof s_out - 2;
    s_out[len++] = '\n';
    s_out[len] = 0;
    return len;
}

#if defined(__GNUC__)
#define JX_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define JX_PRINTF(a, b)
#endif

static void say(Io &io, int tag, const char *fmt, ...) JX_PRINTF(3, 4);
static void say(Io &io, int tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    size_t len = vfmt(tag, fmt, ap);
    va_end(ap);
    io.lock();
    io.write(s_out, len);
    io.unlock();
}

// "#<tag> ok bin <n> <crc>[ extra]\n" + n raw bytes, all under one hold of the output lock.
static void send_bin(Io &io, int tag, const void *data, size_t n, uint32_t crc)
{
    int len = snprintf(s_out, sizeof s_out, "#%d ok bin %u %08lx\n", tag, (unsigned)n, (unsigned long)crc);
    io.lock();
    if (io.write(s_out, (size_t)len) && n) io.write(data, n);
    io.unlock();
}

static const char *err_code(int e)
{
    switch (e) {
        case ENOENT: case ENOTDIR: return "notfound";
        case EEXIST: case ENOTEMPTY: return "exists";
        case ENOSPC: return "nospace";
        case EACCES: case EPERM: case EROFS: return "denied";
        case ENAMETOOLONG: return "toolong";
        case EBUSY: return "busy";
        default: return "io";
    }
}

// Validates a path argument (and that its volume is there). Replies with the error and returns -1 if unusable.
static int need_path(Io &io, int tag, const char *p, int min_depth, int *depth_out = nullptr)
{
    int d;
    int r = path_root(p, &d);
    if (r < 0 || d < min_depth) { say(io, tag, "err denied path not allowed"); return -1; }
    if (r == 0 && !storage::data_ok()) { say(io, tag, "err io internal storage is not mounted"); return -1; }
    if (r == 1 && !storage::sd_ok()) { say(io, tag, "err nosd no microSD card"); return -1; }
    if (depth_out) *depth_out = d;
    return r;
}

// Transfer buffer: heap, only while a get/put runs (keeps 16 KB free for the apps the rest of the time).
static uint8_t *buf_take() { return (uint8_t *)malloc(kBufSize); }

// ============================ commands ============================
using Fn = void (*)(Io &io, int tag, int argc, char **argv);

static void cmd_hello(Io &io, int tag, int, char **)
{
    DevInfo di = {};
    platform_info(di);
    char ver[48];
    json(di.ver ? di.ver : "", ver, sizeof ver);
    say(io, tag,
        "ok {\"proto\":1,\"app\":\"%s\",\"ver\":\"%s\",\"heap\":%lu,\"bat_mv\":%u,\"bat_pct\":%u,\"usb\":%d,"
        "\"sd\":%d,\"time\":%lld,\"time_valid\":%d,\"tz\":\"%s\"}",
        di.app ? di.app : "-", ver, (unsigned long)di.heap, (unsigned)di.bat_mv, (unsigned)di.bat_pct, di.usb ? 1 : 0,
        storage::sd_ok() ? 1 : 0, (long long)clock::now(), clock::valid() ? 1 : 0, json(clock::tz()));
}

struct LsCtx { Io *io; int tag; int n; };
static bool ls_cb(void *vctx, const char *name, bool is_dir, long size, time_t mtime)
{
    LsCtx *c = (LsCtx *)vctx;
    say(*c->io, c->tag, "+ {\"n\":\"%s\",\"d\":%d,\"s\":%ld,\"t\":%lld}", json(name), is_dir ? 1 : 0,
        is_dir ? 0L : size, (long long)mtime);
    if (++c->n % 16 == 0) { c->io->fs_unlock(); c->io->fs_lock(); }  // let the UI draw during big folders
    return true;
}

static void cmd_ls(Io &io, int tag, int argc, char **argv)
{
    if (argc < 2) { say(io, tag, "err badarg usage: ls \"<dir>\""); return; }
    if (!strcmp(argv[1], "/")) {
        int n = 1;
        say(io, tag, "+ {\"n\":\"data\",\"d\":1,\"s\":0,\"t\":0}");
        if (storage::sd_ok()) { say(io, tag, "+ {\"n\":\"sd\",\"d\":1,\"s\":0,\"t\":0}"); n++; }
        say(io, tag, "ok {\"count\":%d}", n);
        return;
    }
    int depth;
    if (need_path(io, tag, argv[1], 0, &depth) < 0) return;
    const char *dir = argv[1];
    if (depth > 0) {
        bool is_dir = false;
        if (!storage::info(dir, &is_dir, nullptr, nullptr)) { say(io, tag, "err notfound no such folder"); return; }
        if (!is_dir) { say(io, tag, "err badarg not a folder"); return; }
    }
    LsCtx c = {&io, tag, 0};
    io.fs_lock();
    int n = storage::list_dir(dir, ls_cb, &c);
    io.fs_unlock();
    if (n < 0) say(io, tag, "err notfound cannot open the folder");
    else say(io, tag, "ok {\"count\":%d}", c.n);
}

static void cmd_df(Io &io, int tag, int, char **)
{
    uint64_t df = 0, dt = 0, sf = 0, st = 0;
    bool d = storage::data_ok() && storage::space("/data", &df, &dt);
    bool s = storage::sd_ok() && storage::space("/sd", &sf, &st);
    char sd[96];
    if (s) snprintf(sd, sizeof sd, "{\"free\":%llu,\"total\":%llu}", (unsigned long long)sf, (unsigned long long)st);
    else snprintf(sd, sizeof sd, "null");
    if (d)
        say(io, tag, "ok {\"data\":{\"free\":%llu,\"total\":%llu},\"sd\":%s}", (unsigned long long)df,
            (unsigned long long)dt, sd);
    else
        say(io, tag, "ok {\"data\":null,\"sd\":%s}", sd);
}

static void cmd_get(Io &io, int tag, int argc, char **argv)
{
    uint32_t off, len;
    if (argc < 4 || !parse_u32(argv[2], &off) || !parse_u32(argv[3], &len)) {
        say(io, tag, "err badarg usage: get \"<path>\" <offset> <len>");
        return;
    }
    if (need_path(io, tag, argv[1], 1) < 0) return;
    bool is_dir = false;
    long size = 0;
    if (!storage::info(argv[1], &is_dir, &size, nullptr)) { say(io, tag, "err notfound no such file"); return; }
    if (is_dir) { say(io, tag, "err badarg that is a folder"); return; }
    uint32_t n = len < (uint32_t)kBufSize ? len : (uint32_t)kBufSize;  // n <= len, n <= 32768 (spec)
    if (off >= (uint32_t)size) n = 0;
    else if (n > (uint32_t)size - off) n = (uint32_t)size - off;
    if (n == 0) { send_bin(io, tag, nullptr, 0, 0); return; }
    uint8_t *buf = buf_take();
    if (!buf) { say(io, tag, "err busy out of memory"); return; }
    io.fs_lock();
    FILE *f = storage::open(argv[1], "rb");
    int e = errno;
    size_t got = 0;
    if (f) {
        if (fseek(f, (long)off, SEEK_SET) == 0) got = fread(buf, 1, n, f);
        e = errno;
        fclose(f);
    }
    io.fs_unlock();
    if (!f) say(io, tag, "err %s cannot open", err_code(e));
    else if (got == 0) say(io, tag, "err io read failed");
    else send_bin(io, tag, buf, got, crc32(0, buf, got));  // got < n only if the file shrank meanwhile
    free(buf);
}

static int read_exact(Io &io, uint8_t *dst, size_t n)
{
    size_t got = 0;
    while (got < n) {
        int r = io.read(dst + got, n - got, kPutTimeoutMs);
        if (r < 0) return -1;
        if (r == 0) return 0;
        got += (size_t)r;
    }
    return 1;
}

static void cmd_put(Io &io, int tag, int argc, char **argv)
{
    uint32_t size, want_crc;
    if (argc < 4 || !parse_u32(argv[2], &size) || strlen(argv[3]) > 8 || !parse_u32(argv[3], &want_crc, 16)) {
        say(io, tag, "err badarg usage: put \"<path>\" <size> <crc32-hex>");
        return;
    }
    const char *path = argv[1];
    if (need_path(io, tag, path, 1) < 0) return;
    bool is_dir = false;
    if (storage::info(path, &is_dir, nullptr, nullptr) && is_dir) { say(io, tag, "err exists a folder has that name"); return; }
    if (snprintf(s_tmp, sizeof s_esc, "%s.part", path) >= (int)sizeof s_esc) { say(io, tag, "err toolong path"); return; }
    uint64_t fr = 0;
    if (storage::space(path, &fr, nullptr) && size > fr) {
        say(io, tag, "err nospace %lu bytes needed, %llu free", (unsigned long)size, (unsigned long long)fr);
        return;
    }
    uint8_t *buf = buf_take();
    if (!buf) { say(io, tag, "err busy out of memory"); return; }
    io.fs_lock();
    storage::remove(s_tmp);  // leftover of an earlier attempt
    FILE *f = storage::open(s_tmp, "wb");
    int e = errno;
    io.fs_unlock();
    if (!f) { free(buf); say(io, tag, "err %s cannot create the file", err_code(e)); return; }

    say(io, tag, "ok ready %d", kPutChunk);
    uint32_t got = 0, crc = 0;
    size_t fill = 0;
    const char *fail = nullptr;  // set -> reply "err <fail>" after cleanup; "" -> peer gone, no reply
    while (got < size) {
        size_t want = size - got < (uint32_t)kPutChunk ? size - got : (size_t)kPutChunk;
        int r = read_exact(io, buf + fill, want);
        if (r <= 0) { fail = r == 0 ? "timeout no data for 3 s" : ""; break; }
        crc = crc32(crc, buf + fill, want);
#ifdef ESP_PLATFORM
        led::pulse(led::Event::Link);  // keeps the light going through a long upload
#endif
        fill += want;
        got += (uint32_t)want;
        if (fill + kPutChunk > (size_t)kBufSize || got == size) {
            io.fs_lock();
            size_t w = fwrite(buf, 1, fill, f);
            e = errno;
            io.fs_unlock();
            if (w != fill) { fail = e == ENOSPC ? "nospace card full" : "io write failed"; break; }
            fill = 0;
        }
        say(io, tag, "ack %lu", (unsigned long)got);
    }
    free(buf);
    if (fail && *fail) {
        // The PC may still be sending the rest of the file: swallow it until the line is quiet for 300 ms, so it
        // is never read as console text (the console also drops lines with control bytes).
        uint8_t sink[64];
        for (int i = 0; i < 20000 && io.read(sink, sizeof sink, 300) > 0; i++) {}
    }
    io.fs_lock();
    bool closed = fflush(f) == 0;
    e = errno;
    closed = fclose(f) == 0 && closed;
    if (!fail && !closed) fail = e == ENOSPC ? "nospace card full" : "io cannot close the file";
    if (!fail && crc != want_crc) fail = "crc";
    if (fail) {
        storage::remove(s_tmp);
        io.fs_unlock();
        if (!strcmp(fail, "crc"))
            say(io, tag, "err crc expected %08lx got %08lx", (unsigned long)want_crc, (unsigned long)crc);
        else if (*fail)
            say(io, tag, "err %s", fail);
        return;
    }
    // FAT cannot rename over a file: drop the old one first (if power dies here, the complete .part is kept).
    if (storage::exists(path)) storage::remove(path);
    bool ok = storage::rename(s_tmp, path);
    io.fs_unlock();
    if (!ok) say(io, tag, "err io rename failed (the complete data was kept as <path>.part)");
    else say(io, tag, "ok {\"size\":%lu}", (unsigned long)size);
}

static bool any_entry(void *ctx, const char *, bool, long, time_t) { *(bool *)ctx = true; return false; }

static void cmd_rm(Io &io, int tag, int argc, char **argv)
{
    if (argc < 2) { say(io, tag, "err badarg usage: rm \"<path>\""); return; }
    if (need_path(io, tag, argv[1], 1) < 0) return;
    bool is_dir = false;
    if (!storage::info(argv[1], &is_dir, nullptr, nullptr)) { say(io, tag, "err notfound no such file or folder"); return; }
    io.fs_lock();
    bool ok;
    int e;
    if (is_dir) {
        bool nonempty = false;
        storage::list_dir(argv[1], any_entry, &nonempty);
        if (nonempty) { io.fs_unlock(); say(io, tag, "err exists the folder is not empty"); return; }
        ok = storage::remove_dir(argv[1]);
    } else {
        ok = storage::remove(argv[1]);
    }
    e = errno;
    io.fs_unlock();
    if (ok) say(io, tag, "ok");
    else say(io, tag, "err %s cannot remove", err_code(e));
}

static void cmd_mv(Io &io, int tag, int argc, char **argv)
{
    if (argc < 3) { say(io, tag, "err badarg usage: mv \"<from>\" \"<to>\""); return; }
    const char *from = argv[1], *to = argv[2];
    int r1 = need_path(io, tag, from, 1);
    if (r1 < 0) return;
    int r2 = need_path(io, tag, to, 1);
    if (r2 < 0) return;
    if (r1 != r2) { say(io, tag, "err badarg from and to must be on the same volume"); return; }
    size_t fl = strlen(from);
    if (!strncmp(to, from, fl) && to[fl] == '/') { say(io, tag, "err badarg cannot move a folder into itself"); return; }
    if (!storage::exists(from)) { say(io, tag, "err notfound no such file or folder"); return; }
    if (storage::exists(to)) { say(io, tag, "err exists the target exists"); return; }
    io.fs_lock();
    bool ok = storage::rename(from, to);
    int e = errno;
    io.fs_unlock();
    if (ok) say(io, tag, "ok");
    else say(io, tag, "err %s cannot rename", err_code(e));
}

static void cmd_mkdir(Io &io, int tag, int argc, char **argv)
{
    if (argc < 2) { say(io, tag, "err badarg usage: mkdir \"<path>\""); return; }
    int depth;
    if (need_path(io, tag, argv[1], 0, &depth) < 0) return;
    bool is_dir = false;
    if (depth == 0 || (storage::info(argv[1], &is_dir, nullptr, nullptr) && is_dir)) { say(io, tag, "ok"); return; }
    if (storage::exists(argv[1])) { say(io, tag, "err exists a file has that name"); return; }
    io.fs_lock();
    bool ok = storage::ensure_dir(argv[1]);
    int e = errno;
    io.fs_unlock();
    if (ok) say(io, tag, "ok");
    else say(io, tag, "err %s cannot create the folder", err_code(e));
}

static void cmd_time(Io &io, int tag, int argc, char **argv)
{
    uint32_t e;
    if (argc < 2 || !parse_u32(argv[1], &e)) { say(io, tag, "err badarg usage: time <epoch> [\"<posix tz>\"]"); return; }
    if (e < 1735689600u) { say(io, tag, "err badarg epoch before 2025-01-01"); return; }
    if (argc > 2) {
        size_t l = strlen(argv[2]);
        bool printable = l > 0 && l < 64;
        for (const char *p = argv[2]; printable && *p; p++) printable = *p > ' ' && *p < 0x7F;
        if (!printable) { say(io, tag, "err badarg bad time zone"); return; }
    }
    io.fs_lock();  // the UI reads the clock-dependent timer state
    clock::set((time_t)e, "pc");
    if (argc > 2) clock::set_tz(argv[2]);
    io.fs_unlock();
    say(io, tag, "ok {\"time\":%lld,\"tz\":\"%s\"}", (long long)clock::now(), json(clock::tz()));
}

static void cmd_play(Io &io, int tag, int argc, char **argv)
{
    if (argc < 2) { say(io, tag, "err badarg usage: play \"<ringtone>\""); return; }
    const char *r = argv[1];
    if (r[0] == '/') {
        if (need_path(io, tag, r, 1) < 0) return;
        bool is_dir = false;
        if (!storage::info(r, &is_dir, nullptr, nullptr) || is_dir) { say(io, tag, "err notfound no such file"); return; }
    } else if (strncmp(r, "built-in:", 9)) {
        say(io, tag, "err badarg built-in:<name> or a file path");
        return;
    }
    if (strlen(r) >= 96) { say(io, tag, "err toolong ringtone path"); return; }
    if (sound::play(r, false)) say(io, tag, "ok");
    else say(io, tag, "err notfound cannot play it");
}

static void cmd_stop(Io &io, int tag, int, char **)
{
    sound::stop();
    say(io, tag, "ok");
}

static void cmd_shot(Io &io, int tag, int, char **)
{
    int w = 0, h = 0;
    bool swapped = false;
    uint16_t row[320];
    io.fs_lock();  // a whole frame, never a torn one (the UI waits for the transfer)
    const uint16_t *fb = platform_framebuffer(&w, &h, &swapped);
    if (!fb || w <= 0 || h <= 0 || w > 320) { io.fs_unlock(); say(io, tag, "err io no framebuffer"); return; }
    auto conv = [&](int y) {
        const uint16_t *src = fb + y * w;
        for (int x = 0; x < w; x++) {
            uint16_t v = src[x];
            if (swapped) v = (uint16_t)((v >> 8) | (v << 8));
            row[x] = v;  // little-endian on both the ESP32 and x86
        }
    };
    uint32_t crc = 0;
    for (int y = 0; y < h; y++) { conv(y); crc = crc32(crc, row, (size_t)w * 2); }
    int len = snprintf(s_out, sizeof s_out, "#%d ok bin %u %08lx %d %d\n", tag, (unsigned)(w * h * 2),
                       (unsigned long)crc, w, h);
    io.lock();
    bool ok = io.write(s_out, (size_t)len);
    for (int y = 0; ok && y < h; y++) { conv(y); ok = io.write(row, (size_t)w * 2); }
    io.unlock();
    io.fs_unlock();
}

// `drive` or `drive test <s>`: the test form leaves drive mode by itself after <s> seconds (10..600), so the lead can
// test the whole cycle without anyone pressing ESC.
static void cmd_drive(Io &io, int tag, int argc, char **argv)
{
    uint32_t s = 0;
    if (argc >= 3 && !strcmp(argv[1], "test") && parse_u32(argv[2], &s)) s = s < 10 ? 10 : s > 600 ? 600 : s;
    if (!platform_has_drive()) { say(io, tag, "err unsupported USB drive mode is not in Moth OS Lite"); return; }
    say(io, tag, "ok");
    platform_drive(s);
}

static void cmd_ring(Io &io, int tag, int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "list")) { say(io, tag, "err badarg usage: ring list"); return; }
    const char *names[32];
    int n = sound::builtins(names, 32);
    for (int i = 0; i < n; i++) {
        char key[48], disp[32], dj[64];
        snprintf(key, sizeof key, "built-in:%s", names[i]);
        sound::display_name(key, disp, sizeof disp);
        say(io, tag, "+ {\"key\":\"%s\",\"name\":\"%s\"}", json(key), json(disp, dj, sizeof dj));
    }
    say(io, tag, "ok {\"count\":%d}", n);
}

// `conf apply` (re-reads /sd/janus/moth.conf, even when unchanged) or `conf theme <name|default>`: Moth Link's
// Customize tab writes the files with `put`, then asks the device to use them.
static void cmd_conf(Io &io, int tag, int argc, char **argv)
{
#ifdef ESP_PLATFORM
    if (argc >= 2 && !strcmp(argv[1], "apply")) {
        userconf::Report r;
        io.fs_lock();
        bool ok = userconf::apply_file(true, &r);
        io.fs_unlock();
        if (!ok) { say(io, tag, "err notfound no /sd/janus/moth.conf"); return; }
        char pj[96];
        say(io, tag, "ok {\"applied\":%d,\"unknown\":%d,\"bad\":%d,\"problem\":\"%s\"}", r.applied, r.unknown, r.bad,
            json(r.first_problem, pj, sizeof pj));
        return;
    }
    if (argc >= 3 && !strcmp(argv[1], "theme")) {
        io.fs_lock();
        bool ok = userconf::use_theme(argv[2]);
        io.fs_unlock();
        if (ok) say(io, tag, "ok");
        else say(io, tag, "err notfound no theme '%s'", json(argv[2]));
        return;
    }
    say(io, tag, "err badarg usage: conf apply | conf theme <name|default>");
#else
    (void)argc; (void)argv;
    say(io, tag, "err unsupported not in the simulator");
#endif
}

static const struct { const char *name; Fn fn; } kCmds[] = {
    {"hello", cmd_hello}, {"ls", cmd_ls},     {"df", cmd_df},     {"get", cmd_get},     {"put", cmd_put},
    {"rm", cmd_rm},       {"mv", cmd_mv},     {"mkdir", cmd_mkdir}, {"time", cmd_time}, {"play", cmd_play},
    {"stop", cmd_stop},   {"shot", cmd_shot}, {"drive", cmd_drive}, {"ring", cmd_ring},
    {"conf", cmd_conf},
};

bool handle_line(Io &io, char *line, bool overflow)
{
    if (line[0] != '#') return false;
    const char *p = line + 1;
    long tag = 0;
    int nd = 0;
    while (*p >= '0' && *p <= '9') {
        if (nd < 7) tag = tag * 10 + (*p - '0');
        p++;
        nd++;
    }
    if (nd == 0 || (*p != ' ' && *p != 0)) return false;  // "#", "#x", "#12x": not a protocol line
    if (nd > 5 || tag < 1) {
        say(io, nd > 5 ? 0 : (int)tag, "err badarg tag must be 1..99999");
        return true;
    }
    int t = (int)tag;
    if (overflow) { say(io, t, "err toolong line longer than %d bytes", kMaxLine); return true; }
    char *argv[8];
    int argc = tokenize((char *)p, argv, 8);
    if (argc < 0) { say(io, t, "err badarg unterminated quote"); return true; }
    if (argc == 0) { say(io, t, "err badarg missing command"); return true; }
#ifdef ESP_PLATFORM
    led::pulse(led::Event::Link);  // status light: the PC is talking to us
#endif
    for (const auto &c : kCmds) {
        if (!strcmp(c.name, argv[0])) { c.fn(io, t, argc, argv); return true; }
    }
    say(io, t, "err unknown no command '%s'", json(argv[0]));
    return true;
}

// ============================ device platform hooks ============================
#ifdef ESP_PLATFORM
void platform_info(DevInfo &out)
{
    hal::Battery b = hal::battery_read();
    out.app = jx_app_name((jx_app_t)jx_boot_mailbox()->running);
    out.ver = esp_app_get_description()->version;
    out.heap = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    out.bat_mv = b.mv;
    out.bat_pct = b.percent;
    out.usb = b.usb;
}

const uint16_t *platform_framebuffer(int *w, int *h, bool *byteswapped)
{
    *w = hal::W;
    *h = hal::H;
    *byteswapped = true;  // the panel takes big-endian RGB565
    return hal::framebuffer();
}

bool platform_has_drive() { return jx_boot_mailbox()->running != JX_APP_MOTH; }

void platform_drive(uint32_t test_leave_s)
{
    vTaskDelay(pdMS_TO_TICKS(150));  // let "ok" leave the TX buffer
    jx_boot_switch(JX_APP_MENU, JX_BOOTF_USB_DRIVE, test_leave_s);
}
#endif

}  // namespace jx::link
