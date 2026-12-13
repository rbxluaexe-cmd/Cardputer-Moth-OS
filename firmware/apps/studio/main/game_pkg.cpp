// STUDIO games: the card side (scan, game.json, CRC check).
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#include "game_pkg.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <initializer_list>

#include "jx_core.h"

namespace studio::game {
using namespace jx;

// ---- CRC-32 (zlib / IEEE 802.3, reflected 0xEDB88320) ---------------------------------------------------------
uint32_t crc32_update(uint32_t crc, const void *data, size_t n)
{
    static const uint32_t T[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4,
                                   0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                   0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ T[crc & 15];
        crc = (crc >> 4) ^ T[crc & 15];
    }
    return ~crc;
}

bool file_crc32(const char *path, uint32_t *crc, size_t *size)
{
    FILE *f = storage::open(path, "rb");
    if (!f) return false;
    uint8_t buf[512];
    uint32_t c = 0;
    size_t total = 0, n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        c = crc32_update(c, buf, n);
        total += n;
    }
    bool ok = !ferror(f);
    fclose(f);
    if (crc) *crc = c;
    if (size) *size = total;
    return ok;
}

// ---- a small JSON reader (objects, arrays, strings, numbers, true/false/null) -----------------------------------
namespace {

struct J {
    const char *p, *e;
    bool bad = false;
    void ws()
    {
        while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool eat(char c)
    {
        ws();
        if (p < e && *p == c) {
            ++p;
            return true;
        }
        return false;
    }
    bool str(char *out, size_t cap)   // a string value; out may be nullptr (skip)
    {
        ws();
        if (p >= e || *p != '"') return bad = true, false;
        ++p;
        size_t n = 0;
        while (p < e && *p != '"') {
            unsigned c = (unsigned char)*p++;
            if (c == '\\') {
                if (p >= e) return bad = true, false;
                char x = *p++;
                switch (x) {
                    case 'n': c = '\n'; break;
                    case 't': c = '\t'; break;
                    case 'r': c = '\r'; break;
                    case 'b': c = '\b'; break;
                    case 'f': c = '\f'; break;
                    case 'u': {
                        if (e - p < 4) return bad = true, false;
                        char h[5] = {p[0], p[1], p[2], p[3], 0};
                        p += 4;
                        unsigned cp = (unsigned)strtoul(h, nullptr, 16);
                        char u[4];
                        int k = 0;
                        if (cp < 0x80) u[k++] = (char)cp;
                        else if (cp < 0x800) u[k++] = (char)(0xC0 | (cp >> 6)), u[k++] = (char)(0x80 | (cp & 63));
                        else u[k++] = (char)(0xE0 | (cp >> 12)), u[k++] = (char)(0x80 | ((cp >> 6) & 63)), u[k++] = (char)(0x80 | (cp & 63));
                        for (int i = 0; i < k; ++i)
                            if (out && n + 1 < cap) out[n++] = u[i];
                        continue;
                    }
                    default: c = (unsigned char)x; break;   // \" \\ \/
                }
            }
            if (out && n + 1 < cap) out[n++] = (char)c;
        }
        if (p >= e) return bad = true, false;
        ++p;
        if (out && cap) out[n] = 0;
        return true;
    }
    bool number(double *v)
    {
        ws();
        char *end = nullptr;
        char tmp[32];
        size_t k = 0;
        while (p + k < e && k < sizeof tmp - 1 && strchr("+-0123456789.eE", p[k])) {
            tmp[k] = p[k];
            ++k;
        }
        tmp[k] = 0;
        double d = strtod(tmp, &end);
        if (k == 0 || end != tmp + k) return bad = true, false;
        p += k;
        if (v) *v = d;
        return true;
    }
    bool skip(int depth = 0)   // any value
    {
        ws();
        if (p >= e || depth > 8) return bad = true, false;
        if (*p == '"') return str(nullptr, 0);
        if (*p == '{' || *p == '[') {
            char close = *p == '{' ? '}' : ']';
            bool obj = *p == '{';
            ++p;
            if (eat(close)) return true;
            do {
                if (obj && (!str(nullptr, 0) || !eat(':'))) return bad = true, false;
                if (!skip(depth + 1)) return false;
            } while (eat(','));
            return eat(close) || (bad = true, false);
        }
        for (const char *w : {"true", "false", "null"}) {
            size_t l = strlen(w);
            if ((size_t)(e - p) >= l && !strncmp(p, w, l)) {
                p += l;
                return true;
            }
        }
        return number(nullptr);
    }
};

bool safe_name(const char *n)
{
    if (!n[0] || strstr(n, "..") || strchr(n, '/') || strchr(n, '\\') || strchr(n, ':')) return false;
    return true;
}

}  // namespace

bool parse_game_json(const char *text, size_t n, Package &p, char *why, size_t cap)
{
    memset(&p, 0, sizeof p);
    J j{text, text + n};
    if (!j.eat('{')) return snprintf(why, cap, "game.json is not a JSON object"), false;
    if (!j.eat('}')) {
        do {
            char key[24];
            if (!j.str(key, sizeof key) || !j.eat(':')) return snprintf(why, cap, "game.json: syntax error"), false;
            if (!strcmp(key, "name")) j.str(p.name, sizeof p.name);
            else if (!strcmp(key, "author")) j.str(p.author, sizeof p.author);
            else if (!strcmp(key, "start")) j.str(p.start, sizeof p.start);
            else if (!strcmp(key, "script")) j.str(p.script, sizeof p.script);
            else if (!strcmp(key, "sprites")) j.str(p.sprites, sizeof p.sprites);
            else if (!strcmp(key, "sensors") || !strcmp(key, "coroutines") || !strcmp(key, "microbit") ||
                     !strcmp(key, "scratch")) {
                j.ws();
                bool on = j.e - j.p >= 4 && !strncmp(j.p, "true", 4);
                (key[1] == 'e' ? p.sensors : key[1] == 'c' ? p.scratch : key[0] == 'c' ? p.coroutines : p.microbit) = on;
                j.skip();
            }
            else if (!strcmp(key, "version")) {
                double v = 0;
                j.number(&v);
                p.version = (int)v;
            } else if (!strcmp(key, "files")) {
                if (!j.eat('{')) return snprintf(why, cap, "game.json: \"files\" must be an object"), false;
                if (!j.eat('}')) {
                    do {
                        char fname[48], crc[16];
                        if (!j.str(fname, sizeof fname) || !j.eat(':') || !j.str(crc, sizeof crc))
                            return snprintf(why, cap, "game.json: bad \"files\" entry"), false;
                        if (p.nfiles >= kMaxFiles) return snprintf(why, cap, "game.json: more than %d files", kMaxFiles), false;
                        char *end = nullptr;
                        unsigned long v = strtoul(crc, &end, 16);
                        if (strlen(crc) != 8 || !end || *end) return snprintf(why, cap, "game.json: bad CRC for %s", fname), false;
                        if (!safe_name(fname)) return snprintf(why, cap, "game.json: bad file name %s", fname), false;
                        snprintf(p.files[p.nfiles].name, sizeof p.files[0].name, "%s", fname);
                        p.files[p.nfiles].crc = (uint32_t)v;
                        p.nfiles++;
                    } while (j.eat(','));
                    if (!j.eat('}')) return snprintf(why, cap, "game.json: syntax error in \"files\""), false;
                }
            } else {
                j.skip();
            }
            if (j.bad) return snprintf(why, cap, "game.json: syntax error near \"%s\"", key), false;
        } while (j.eat(','));
        if (!j.eat('}')) return snprintf(why, cap, "game.json: syntax error"), false;
    }
    if (!p.name[0]) return snprintf(why, cap, "game.json has no name"), false;
    if (!p.start[0]) return snprintf(why, cap, "game.json has no start scene"), false;
    if (!p.script[0]) snprintf(p.script, sizeof p.script, "main.luac");
    if (!safe_name(p.script) || !safe_name(p.start)) return snprintf(why, cap, "game.json: bad file name"), false;
    if (p.sprites[0] && !safe_name(p.sprites)) return snprintf(why, cap, "game.json: bad file name"), false;
    return true;
}

static bool read_json(const char *folder, char *buf, size_t cap, long *n)
{
    char path[128];
    snprintf(path, sizeof path, "%s/%s/game.json", kGamesDir, folder);
    *n = storage::read_all(path, buf, cap - 1);
    if (*n < 0) return false;
    buf[*n] = 0;
    return true;
}

struct ScanCtx {
    GameEntry *out;
    int max, n;
};

static bool scan_cb(void *ctx, const char *name, bool is_dir, long, time_t)
{
    ScanCtx *c = (ScanCtx *)ctx;
    if (!is_dir || name[0] == '.' || strlen(name) >= sizeof c->out[0].folder) return true;
    if (c->n >= c->max) return false;
    char buf[2048];
    long n;
    if (!read_json(name, buf, sizeof buf, &n)) return true;   // a folder without game.json is not a game
    GameEntry &e = c->out[c->n++];
    memset(&e, 0, sizeof e);
    snprintf(e.folder, sizeof e.folder, "%s", name);
    Package *p = (Package *)calloc(1, sizeof(Package));
    char why[96];
    if (p && parse_game_json(buf, (size_t)n, *p, why, sizeof why)) {
        snprintf(e.name, sizeof e.name, "%s", p->name);
        snprintf(e.author, sizeof e.author, "%s", p->author);
    } else {
        snprintf(e.name, sizeof e.name, "%s", name);
        snprintf(e.author, sizeof e.author, "damaged");
        e.broken = true;
    }
    free(p);
    return true;
}

int scan_games(GameEntry *out, int max)
{
    if (!storage::sd_ok()) return -1;
    ScanCtx c{out, max, 0};
    if (storage::list_dir(kGamesDir, scan_cb, &c) < 0) return 0;
    // sort by name (case-insensitive), small n
    for (int i = 1; i < c.n; ++i)
        for (int k = i; k > 0; --k) {
            const char *a = out[k - 1].name, *b = out[k].name;
            int d = 0;
            for (; *a && *b && !(d = tolower((unsigned char)*a) - tolower((unsigned char)*b)); ++a, ++b) {}
            if (!d) d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
            if (d <= 0) break;
            GameEntry t = out[k];
            out[k] = out[k - 1];
            out[k - 1] = t;
        }
    return c.n;
}

bool make_launch(const char *folder, Launch &l, char *why, size_t cap)
{
    l = Launch{};
    char *buf = (char *)malloc(2048);
    Package *p = (Package *)calloc(1, sizeof(Package));
    bool ok = false;
    long n;
    do {
        if (!buf || !p) {
            snprintf(why, cap, "Not enough memory");
            break;
        }
        if (!read_json(folder, buf, 2048, &n)) {
            snprintf(why, cap, "game.json is missing");
            break;
        }
        if (!parse_game_json(buf, (size_t)n, *p, why, cap)) break;
        char scene[48];
        snprintf(scene, sizeof scene, "%s.j3d", p->start);
        bool have_scene = false, have_script = false;
        for (int i = 0; i < p->nfiles; ++i) {
            have_scene |= !strcmp(p->files[i].name, scene);
            have_script |= !strcmp(p->files[i].name, p->script);
        }
        bool have_sprites = !p->sprites[0];
        for (int i = 0; i < p->nfiles; ++i) have_sprites |= !strcmp(p->files[i].name, p->sprites);
        if (!have_sprites) {
            snprintf(why, cap, "game.json does not list %s", p->sprites);
            break;
        }
        if (!have_scene || !have_script) {
            snprintf(why, cap, "game.json does not list %s", !have_scene ? scene : p->script);
            break;
        }
        int bad = -1;
        bool missing = false;
        for (int i = 0; i < p->nfiles && bad < 0; ++i) {
            char path[160];
            snprintf(path, sizeof path, "%s/%s/%s", kGamesDir, folder, p->files[i].name);
            uint32_t crc = 0;
            if (!file_crc32(path, &crc, nullptr)) bad = i, missing = true;
            else if (crc != p->files[i].crc) bad = i;
        }
        if (bad >= 0) {
            snprintf(why, cap, "%s %s", p->files[bad].name, missing ? "is missing" : "does not match its CRC");
            break;
        }
        snprintf(l.title, sizeof l.title, "%s", p->name);
        snprintf(l.dir, sizeof l.dir, "%s/%s", kGamesDir, folder);
        snprintf(l.scene, sizeof l.scene, "%s", scene);
        snprintf(l.script, sizeof l.script, "%s", p->script);
        snprintf(l.save_path, sizeof l.save_path, "%s/%s/save.dat", kGamesDir, folder);
        snprintf(l.sprites, sizeof l.sprites, "%s", p->sprites);
        l.imu = p->sensors;
        l.coroutines = p->coroutines;
        l.microbit = p->microbit;
        l.scratch = p->scratch;
        ok = true;
    } while (false);
    free(buf);
    free(p);
    return ok;
}

}  // namespace studio::game
