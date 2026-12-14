// User configuration on the microSD card. See jx_userconf.h.
#include "jx_userconf.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "jx_core.h"
#include "jx_console.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

namespace jx::userconf {

// ============================================================ parsing (platform free)

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

int parse(char *text, PairFn fn, void *ctx)
{
    int line = 0;
    char *p = text;
    // A UTF-8 byte order mark (Windows Notepad) is not part of the first key.
    if ((uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        line++;
        // A comment starts at a '#' that begins the line or follows a space, unless that '#' is the first character
        // of the value, which is a colour: "led.sd = #ff0000  # blue".
        char *eq = strchr(p, '=');
        char *vstart = nullptr;
        if (eq) {
            vstart = eq + 1;
            while (*vstart == ' ' || *vstart == '\t') vstart++;
        }
        for (char *h = p; *h; h++) {
            if (*h != '#' || h == vstart) continue;
            bool lead = true;
            for (char *q = p; q < h; q++) if (*q != ' ' && *q != '\t') { lead = false; break; }
            if (lead || h[-1] == ' ' || h[-1] == '\t') { *h = 0; break; }
        }
        eq = strchr(p, '=');
        char *l = trim(p);
        if (*l) {
            if (!eq) fn(ctx, line, nullptr, l);
            else {
                *eq = 0;
                char *k = trim(l), *v = trim(eq + 1);
                for (char *c = k; *c; c++) *c = (char)tolower((unsigned char)*c);
                fn(ctx, line, k, v);
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    return line;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool parse_colour(const char *s, uint32_t *rgb)
{
    static const struct { const char *n; uint32_t v; } kNames[] = {
        {"off", 0x000000},    {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000},   {"green", 0x00FF00},
        {"blue", 0x0000FF},   {"cyan", 0x00FFFF},  {"magenta", 0xFF00FF}, {"purple", 0xA020F0}, {"yellow", 0xFFFF00},
        {"orange", 0xFF6A00}, {"pink", 0xFF60A0},  {"ember", 0xFF6A2B}, {"amber", 0xFFB15C},
    };
    if (!s || !*s) return false;
    for (const auto &n : kNames) {
        size_t i = 0;
        while (n.n[i] && tolower((unsigned char)s[i]) == n.n[i]) i++;
        if (!n.n[i] && !s[i]) { *rgb = n.v; return true; }
    }
    if (s[0] == '#') s++;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    size_t n = strlen(s);
    if (n != 6 && n != 3) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int h = hexv(s[i]);
        if (h < 0) return false;
        v = n == 6 ? (v << 4) | (uint32_t)h : (v << 8) | (uint32_t)(h * 17);
    }
    *rgb = v;
    return true;
}

bool parse_bool(const char *s, bool *out)
{
    static const char *const kOn[] = {"on", "yes", "true", "1"}, *const kOff[] = {"off", "no", "false", "0"};
    char b[8];
    size_t i = 0;
    for (; s[i] && i < sizeof b - 1; i++) b[i] = (char)tolower((unsigned char)s[i]);
    b[i] = 0;
    for (const char *k : kOn) if (!strcmp(b, k)) { *out = true; return true; }
    for (const char *k : kOff) if (!strcmp(b, k)) { *out = false; return true; }
    return false;
}

bool parse_int(const char *s, int *out)
{
    if (!s || !*s) return false;
    char *e;
    long v = strtol(s, &e, 10);
    while (*e == ' ' || *e == '%' || *e == 's') e++;  // "70%", "30 s"
    if (*e) return false;
    *out = (int)v;
    return true;
}

static const char *const kSlots[T_COUNT] = {"bg",   "bg2",       "surface", "surface2", "text", "text_dim", "line",
                                            "accent", "accent2", "on_accent", "ok",     "warn", "danger"};
const char *theme_slot_name(int slot) { return slot >= 0 && slot < T_COUNT ? kSlots[slot] : ""; }

struct ThemeCtx {
    ThemeData *t;
    int bad;
};

int parse_theme(char *text, ThemeData *out)
{
    memset(out, 0, sizeof *out);
    out->version = 1;
    out->radius = 0xFF;
    ThemeCtx c = {out, 0};
    parse(text, [](void *vc, int, const char *k, const char *v) {
        auto *c = (ThemeCtx *)vc;
        if (!k) { c->bad++; return; }
        if (!strcmp(k, "name")) {
            snprintf(c->t->name, sizeof c->t->name, "%s", v);
            return;
        }
        if (!strcmp(k, "radius")) {
            int r;
            if (parse_int(v, &r) && r >= 0 && r <= 12) c->t->radius = (uint8_t)r;
            else c->bad++;
            return;
        }
        if (!strcmp(k, "pattern")) {
            if (!strcmp(v, "dots")) c->t->pattern = 1;
            else if (!strcmp(v, "none")) c->t->pattern = 2;
            else c->bad++;
            return;
        }
        for (int i = 0; i < T_COUNT; i++)
            if (!strcmp(k, kSlots[i])) {
                uint32_t rgb;
                if (parse_colour(v, &rgb)) {
                    c->t->rgb[i] = rgb;
                    c->t->set |= (uint16_t)(1u << i);
                } else c->bad++;
                return;
            }
        c->bad++;
    }, &c);
    return c.bad;
}

// ============================================================ device
#ifdef ESP_PLATFORM

static const char *TAG = "conf";
static void (*s_theme_hook)();

void set_theme_hook(void (*fn)()) { s_theme_hook = fn; }

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFF;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

// Reads a small text file into a heap buffer (NUL-terminated). Caller frees.
static char *read_text(const char *path, size_t cap, long *len_out)
{
    long sz = storage::file_size(path);
    if (sz < 0) return nullptr;
    if ((size_t)sz > cap) sz = (long)cap;
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) return nullptr;
    long n = storage::read_all(path, buf, (size_t)sz);
    if (n < 0) { free(buf); return nullptr; }
    buf[n] = 0;
    if (len_out) *len_out = n;
    return buf;
}

bool current_theme(ThemeData *out)
{
    return settings::get_blob("theme_usr", out, sizeof *out) && out->version == 1;
}

bool use_theme(const char *name)
{
    if (!name || !*name || !strcmp(name, "default")) {
        ThemeData none = {};
        settings::set_blob("theme_usr", &none, sizeof none);  // version 0 = built-in
        settings::set_s("theme", "default");
        if (s_theme_hook) s_theme_hook();
        return true;
    }
    char path[96];
    snprintf(path, sizeof path, "%s/%s.theme", kThemeDir, name);
    char *txt = read_text(path, 4096, nullptr);
    if (!txt) return false;
    ThemeData t;
    int bad = parse_theme(txt, &t);
    free(txt);
    if (bad) ESP_LOGW(TAG, "%s: %d line(s) not understood", path, bad);
    if (!t.name[0]) snprintf(t.name, sizeof t.name, "%s", name);
    settings::set_blob("theme_usr", &t, sizeof t);
    settings::set_s("theme", name);
    if (s_theme_hook) s_theme_hook();
    return true;
}

struct ListCtx {
    char (*names)[24];
    int n, max;
};

int list_themes(char (*names)[24], int max)
{
    ListCtx c = {names, 0, max};
    storage::list_dir(kThemeDir, [](void *vc, const char *name, bool is_dir, long, time_t) {
        auto *c = (ListCtx *)vc;
        size_t l = strlen(name);
        if (is_dir || l < 7 || l - 6 > 23 || strcasecmp(name + l - 6, ".theme")) return true;
        if (c->n >= c->max) return false;
        memcpy(c->names[c->n], name, l - 6);
        c->names[c->n][l - 6] = 0;
        c->n++;
        return true;
    }, &c);
    return c.n;
}

// ---------------- moth.conf keys ----------------
enum class Kind : uint8_t { Int, Bool, Colour, Choice, Special };
struct KeyDef {
    const char *conf;      // key in moth.conf
    const char *nvs;       // NVS key (or nullptr for Special)
    Kind kind;
    int lo, hi;            // Int range; Choice: number of choices
    const char *choices;   // Choice: "a|b|c" -> 0, 1, 2
    const char *help;      // one line, written by export
};

static const KeyDef kKeys[] = {
    {"boot.screen", "boot_style", Kind::Choice, 0, 3, "logo|log|off", "logo = Moth splash, log = boot messages, off = fastest"},
    {"led.mode", "led_on", Kind::Choice, 0, 2, "off|status", "status = light up for card, USB, IR, errors; off = never"},
    {"led.brightness", "led_bri", Kind::Int, 1, 100, nullptr, "1..100 %"},
    {"led.charging", "led_chg", Kind::Bool, 0, 1, nullptr, "show charging / charged while on USB"},
    {"led.sd", "led_c_sd", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.link", "led_c_link", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.ir", "led_c_ir", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.error", "led_c_err", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.charge_colour", "led_c_chg", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.full", "led_c_full", Kind::Colour, 0, 0, nullptr, nullptr},
    {"led.low", "led_c_low", Kind::Colour, 0, 0, nullptr, nullptr},
    {"display.brightness", nullptr, Kind::Special, 10, 100, nullptr, "10..100 %"},
    {"display.dim_after", "dim_s", Kind::Int, 0, 3600, nullptr, "seconds, 0 = never"},
    {"power.sleep_after", "sleep_s", Kind::Int, 0, 7200, nullptr, "seconds, 0 = never"},
    {"sound.volume", nullptr, Kind::Special, 0, 100, nullptr, "0..100 %"},
    {"sound.key_sounds", nullptr, Kind::Special, 0, 1, nullptr, "on | off"},
    {"clock.24h", "h24", Kind::Bool, 0, 1, nullptr, "on | off"},
    {"clock.timezone", nullptr, Kind::Special, 0, 0, nullptr, "POSIX TZ, e.g. CET-1CEST,M3.5.0,M10.5.0/3"},
    {"theme", nullptr, Kind::Special, 0, 0, nullptr, "a file name in /sd/janus/themes (without .theme), or default"},
    {"startup.app", nullptr, Kind::Special, 0, 0, nullptr, "Moth OS Lite: open this app after boot (notes, files, ...), or home"},
    {"startup.system", "def_sys", Kind::Choice, 0, 3, "last|school|studio", "dual boot: system the menu starts"},
    {"startup.menu_wait", "boot_to", Kind::Int, 0, 10, nullptr, "dual boot: seconds the menu waits, 0 = until a key"},
};

static int choice_index(const char *choices, const char *v)
{
    int i = 0;
    const char *p = choices;
    size_t vl = strlen(v);
    while (*p) {
        const char *e = strchr(p, '|');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == vl && !strncasecmp(p, v, l)) return i;
        i++;
        if (!e) break;
        p = e + 1;
    }
    return -1;
}

struct ApplyCtx {
    Report *r;
    bool theme_pending;
    char theme[24];
};

static void problem(Report *r, int line, const char *what, const char *k)
{
    if (!r->first_problem[0]) snprintf(r->first_problem, sizeof r->first_problem, "line %d: %s %s", line, what, k ? k : "");
}

static void apply_pair(void *vc, int line, const char *k, const char *v)
{
    auto *c = (ApplyCtx *)vc;
    Report *r = c->r;
    if (!k) { r->bad++; problem(r, line, "no '=' in", nullptr); return; }
    const KeyDef *d = nullptr;
    for (const auto &kd : kKeys) if (!strcmp(kd.conf, k)) { d = &kd; break; }
    if (!d) { r->unknown++; problem(r, line, "unknown key", k); ESP_LOGW(TAG, "line %d: unknown key %s", line, k); return; }
    int iv;
    bool bv;
    uint32_t cv;
    bool ok = true;
    switch (d->kind) {
        case Kind::Int:
            ok = parse_int(v, &iv) && iv >= d->lo && iv <= d->hi;
            if (ok) settings::set_i(d->nvs, iv);
            break;
        case Kind::Bool:
            ok = parse_bool(v, &bv);
            if (ok) settings::set_i(d->nvs, bv);
            break;
        case Kind::Colour:
            ok = parse_colour(v, &cv);
            if (ok) settings::set_i(d->nvs, (int32_t)cv);
            break;
        case Kind::Choice:
            iv = choice_index(d->choices, v);
            ok = iv >= 0;
            if (ok) settings::set_i(d->nvs, iv);
            break;
        case Kind::Special:
            if (!strcmp(k, "display.brightness")) {
                ok = parse_int(v, &iv) && iv >= 10 && iv <= 100;
                if (ok) {
                    settings::set_i("bl", iv * 255 / 100);
                    hal::backlight_set((uint8_t)(iv * 255 / 100), 120);
                }
            } else if (!strcmp(k, "sound.volume")) {
                ok = parse_int(v, &iv) && iv >= 0 && iv <= 100;
                if (ok) {
                    settings::set_i("vol", iv);
                    hal::audio_set_volume((uint8_t)iv);
                }
            } else if (!strcmp(k, "sound.key_sounds")) {
                ok = parse_bool(v, &bv);
                if (ok) {
                    settings::set_i("snd_ui_st", bv);
                    settings::set_i("snd_ui_sc", bv);
                    sound::set_ui_sounds(bv);
                }
            } else if (!strcmp(k, "clock.timezone")) {
                ok = *v && strlen(v) < 64;
                if (ok && strcmp(v, clock::tz())) clock::set_tz(v);
            } else if (!strcmp(k, "theme")) {
                ok = *v && strlen(v) < sizeof c->theme && !strchr(v, '/') && !strchr(v, '\\');
                if (ok) { snprintf(c->theme, sizeof c->theme, "%s", v); c->theme_pending = true; }
            } else if (!strcmp(k, "startup.app")) {
                ok = *v && strlen(v) < 16;
                if (ok) settings::set_s("start_app", v);
            }
            break;
    }
    if (ok) r->applied++;
    else { r->bad++; problem(r, line, "bad value for", k); ESP_LOGW(TAG, "line %d: bad value for %s: %s", line, k, v); }
}

bool apply_file(bool force, Report *r)
{
    Report dummy;
    if (!r) r = &dummy;
    memset(r, 0, sizeof *r);
    long len = 0;
    char *txt = read_text(kConfPath, 16 * 1024, &len);
    if (!txt) return false;
    r->found = true;
    uint32_t crc = crc32((const uint8_t *)txt, (size_t)len);
    if (!force && (uint32_t)settings::get_i("conf_crc", 0) == crc) {
        free(txt);
        r->skipped = true;
        return true;
    }
    ApplyCtx c = {r, false, {}};
    parse(txt, apply_pair, &c);
    free(txt);
    if (c.theme_pending && !use_theme(c.theme)) {
        r->bad++;
        if (!r->first_problem[0]) snprintf(r->first_problem, sizeof r->first_problem, "theme %s.theme not found", c.theme);
        r->applied--;
    }
    settings::set_i("conf_crc", (int32_t)crc);
    led::reload();
    ESP_LOGI(TAG, "moth.conf: %d applied, %d unknown, %d bad", r->applied, r->unknown, r->bad);
    return true;
}

bool export_file(const char *path)
{
    if (!path) path = kExportPath;
    size_t cap = 3072;
    char *b = (char *)malloc(cap);
    if (!b) return false;
    size_t n = 0;
    auto put = [&](const char *fmt, auto... a) {
        if (n < cap) {
            int w = snprintf(b + n, cap - n, fmt, a...);
            if (w > 0) n += (size_t)w;
        }
    };
    put("# Moth OS settings, exported from the device.\n"
        "# Copy this to /sd/janus/moth.conf (or edit it in Moth Link) and change what you like.\n"
        "# It is applied at boot when the file changed, or with Settings > Customize > Apply moth.conf.\n\n");
    for (const auto &d : kKeys) {
        if (d.help) put("# %s\n", d.help);
        if (d.kind == Kind::Special) {
            if (!strcmp(d.conf, "display.brightness")) put("%s = %d\n", d.conf, (int)((settings::get_i("bl", 170) * 100 + 127) / 255));
            else if (!strcmp(d.conf, "sound.volume")) put("%s = %d\n", d.conf, (int)settings::get_i("vol", 60));
            else if (!strcmp(d.conf, "sound.key_sounds")) put("%s = %s\n", d.conf, settings::get_i("snd_ui_st", 1) ? "on" : "off");
            else if (!strcmp(d.conf, "clock.timezone")) put("%s = %s\n", d.conf, clock::tz());
            else {
                char s[24];
                settings::get_s(!strcmp(d.conf, "theme") ? "theme" : "start_app", s, sizeof s,
                                !strcmp(d.conf, "theme") ? "default" : "home");
                put("%s = %s\n", d.conf, s);
            }
        } else if (d.kind == Kind::Colour) {
            int32_t def = 0;
            for (int i = 0; i < (int)led::Colour::Count; i++)
                if (!strcmp(led::colour_key((led::Colour)i), d.nvs)) def = (int32_t)led::default_colour((led::Colour)i);
            put("%s = #%06lX\n", d.conf, (unsigned long)(settings::get_i(d.nvs, def) & 0xFFFFFF));
        } else if (d.kind == Kind::Choice) {
            int defs = !strcmp(d.nvs, "led_on") ? 1 : 0;
            int idx = (int)settings::get_i(d.nvs, defs), i = 0;
            const char *p = d.choices;
            while (i < idx && strchr(p, '|')) { p = strchr(p, '|') + 1; i++; }
            const char *e = strchr(p, '|');
            put("%s = %.*s\n", d.conf, (int)(e ? e - p : (long)strlen(p)), p);
        } else if (d.kind == Kind::Bool) {
            int def = !strcmp(d.nvs, "h24") || !strcmp(d.nvs, "led_chg") ? 1 : 0;
            put("%s = %s\n", d.conf, settings::get_i(d.nvs, def) ? "on" : "off");
        } else {
            int def = !strcmp(d.nvs, "led_bri") ? 20 : !strcmp(d.nvs, "dim_s") ? 30 : !strcmp(d.nvs, "sleep_s") ? 120 : 5;
            put("%s = %d\n", d.conf, (int)settings::get_i(d.nvs, def));
        }
    }
    bool ok = n < cap && storage::ensure_dir("/sd/janus") && storage::write_atomic(path, b, n);
    free(b);
    return ok;
}

// ---------------- console ----------------
static void cmd_conf(int argc, char **argv)
{
    const char *sub = argc >= 2 ? argv[1] : "check";
    if (!strcmp(sub, "apply") || !strcmp(sub, "check")) {
        Report r;
        if (!apply_file(!strcmp(sub, "apply"), &r)) { console::reply("err no %s", kConfPath); return; }
        console::reply("ok applied=%d unknown=%d bad=%d%s%s%s", r.applied, r.unknown, r.bad, r.skipped ? " unchanged" : "",
                       r.first_problem[0] ? " first=" : "", r.first_problem);
    } else if (!strcmp(sub, "export")) {
        console::reply(export_file() ? "ok %s" : "err could not write %s", kExportPath);
    } else if (!strcmp(sub, "theme") && argc >= 3) {
        console::reply(use_theme(argv[2]) ? "ok theme %s" : "err no theme %s", argv[2]);
    } else if (!strcmp(sub, "themes")) {
        char names[16][24];
        int n = list_themes(names, 16);
        for (int i = 0; i < n; i++) console::reply("+ %s", names[i]);
        console::reply("ok %d", n);
    } else console::reply("err usage: conf apply | check | export | theme <name|default> | themes");
}

void register_console()
{
    console::add("conf", "conf apply | check | export | theme <name|default> | themes  (/sd/janus/moth.conf)", cmd_conf);
}

#endif  // ESP_PLATFORM

}  // namespace jx::userconf
