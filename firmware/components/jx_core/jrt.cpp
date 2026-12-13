#include "jrt.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

namespace jx::jrt {

static bool ieq(const char *a, size_t alen, const char *b)
{
    size_t bl = strlen(b);
    if (alen != bl) return false;
    for (size_t i = 0; i < alen; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

static void parse_header(const char *p, const char *end, Song *s)
{
    p += 4;  // "JRT1"
    while (p < end) {
        while (p < end && isspace((unsigned char)*p)) p++;
        const char *k = p;
        while (p < end && *p != '=' && !isspace((unsigned char)*p)) p++;
        size_t klen = (size_t)(p - k);
        if (p >= end || *p != '=') continue;  // key without value: ignore
        p++;
        const char *v;
        size_t vlen;
        if (p < end && *p == '"') {
            v = ++p;
            while (p < end && *p != '"') p++;
            vlen = (size_t)(p - v);
            if (p < end) p++;
        } else {
            v = p;
            while (p < end && !isspace((unsigned char)*p)) p++;
            vlen = (size_t)(p - v);
        }
        if (ieq(k, klen, "name")) {
            size_t n = vlen < sizeof(s->name) - 1 ? vlen : sizeof(s->name) - 1;
            memcpy(s->name, v, n);
            s->name[n] = 0;
        } else if (ieq(k, klen, "tempo")) {
            char tmp[8];
            size_t n = vlen < 7 ? vlen : 7;
            memcpy(tmp, v, n);
            tmp[n] = 0;
            int t = atoi(tmp);
            if (t < 30) t = 30;
            if (t > 300) t = 300;
            if (t > 0) s->tempo = (uint16_t)t;
        } else if (ieq(k, klen, "wave")) {
            if (ieq(v, vlen, "sq") || ieq(v, vlen, "square")) s->wave = Square;
            else if (ieq(v, vlen, "tri") || ieq(v, vlen, "triangle")) s->wave = Triangle;
            else if (ieq(v, vlen, "sin") || ieq(v, vlen, "sine")) s->wave = Sine;
            else if (ieq(v, vlen, "saw")) s->wave = Saw;
            else if (ieq(v, vlen, "pls") || ieq(v, vlen, "pulse")) s->wave = Pulse25;
        } else if (ieq(k, klen, "env")) {
            if (ieq(v, vlen, "pluck")) s->env = Pluck;
            else if (ieq(v, vlen, "pad") || ieq(v, vlen, "soft")) s->env = Pad;
            else if (ieq(v, vlen, "bell")) s->env = Bell;
            else if (ieq(v, vlen, "organ")) s->env = Organ;
        }
    }
}

struct PState { int oct = 5; int den = 4; };

// returns 1 = note appended info in out, 0 = bad token, 2 = lone tie
static int parse_token(const char *t, size_t n, PState &st, uint8_t *midi, uint16_t *ticks, bool *tie)
{
    *tie = false;
    if (n == 1 && t[0] == '~') return 2;
    size_t i = 0;
    char c = (char)tolower((unsigned char)t[i++]);
    int pc = 0;
    bool rest = false;
    switch (c) {
        case 'c': pc = 0; break;
        case 'd': pc = 2; break;
        case 'e': pc = 4; break;
        case 'f': pc = 5; break;
        case 'g': pc = 7; break;
        case 'a': pc = 9; break;
        case 'b': pc = 11; break;
        case 'r': rest = true; break;
        default: return 0;
    }
    int oct = st.oct;
    if (!rest) {
        if (i < n && t[i] == '#') { pc++; i++; }
        else if (i < n && t[i] == 'b') { pc--; i++; }
        if (i < n && isdigit((unsigned char)t[i])) oct = t[i++] - '0';
    }
    int den = st.den;
    if (i < n && t[i] == '/') {
        i++;
        int d = 0, digits = 0;
        while (i < n && isdigit((unsigned char)t[i]) && digits < 3) { d = d * 10 + (t[i++] - '0'); digits++; }
        if (d != 1 && d != 2 && d != 4 && d != 8 && d != 16 && d != 32) return 0;
        den = d;
    }
    int base = kTicksPerWhole / den;
    int tk = base;
    if (i < n && t[i] == '.') { tk = base + base / 2; i++; }
    if (i < n && t[i] == '.') { tk = base + base / 2 + base / 4; i++; }
    if (i < n && t[i] == '~') { *tie = true; i++; }
    if (i != n) return 0;
    int m = 12 * (oct + 1) + pc;
    if (!rest && (m < 24 || m > 108)) return 0;
    st.den = den;
    if (!rest) st.oct = oct;
    *midi = rest ? 0 : (uint8_t)m;
    *ticks = (uint16_t)tk;
    return 1;
}

int parse(const char *text, size_t len, Song *song, Note *buf, int cap)
{
    memset(song, 0, sizeof *song);
    song->tempo = 120;
    song->wave = Triangle;
    song->env = EnvAuto;
    if (!text) return 0;
    const char *p = text, *end = text + len;
    PState st;
    bool first = true;
    bool pending_tie = false;
    while (p < end) {
        // line-level handling at line starts
        const char *ls = p;
        while (p < end && (isspace((unsigned char)*p) || *p == '|')) p++;
        if (p >= end) break;
        if (p != ls) {  // moved over whitespace; re-evaluate "start of line" only for '#'/header
        }
        if (*p == '#') {  // comment to end of line
            while (p < end && *p != '\n') p++;
            continue;
        }
        if (first && end - p >= 4 && ieq(p, 4, "JRT1")) {
            const char *e = p;
            while (e < end && *e != '\n') e++;
            parse_header(p, e, song);
            song->has_header = true;
            p = e;
            first = false;
            continue;
        }
        first = false;
        const char *tk = p;
        while (p < end && !isspace((unsigned char)*p) && *p != '|') p++;
        size_t n = (size_t)(p - tk);
        if (!n) continue;
        uint8_t midi;
        uint16_t ticks;
        bool tie;
        int r = parse_token(tk, n, st, &midi, &ticks, &tie);
        if (r == 0) { song->skipped++; continue; }
        if (r == 2) { if (song->count) pending_tie = true; continue; }
        if (pending_tie || (song->count && (buf[song->count - 1].flags & 1))) {
            Note &prev = buf[song->count - 1];
            if (midi && prev.midi == midi && (uint32_t)prev.ticks + ticks < 65535u) {
                prev.ticks = (uint16_t)(prev.ticks + ticks);
                prev.flags = tie ? 1 : 0;
                pending_tie = false;
                continue;
            }
            prev.flags &= ~1;
            pending_tie = false;
        }
        if (song->count >= cap) { song->truncated = true; break; }
        buf[song->count++] = Note{midi, (uint8_t)(tie && midi ? 1 : 0), ticks};
    }
    if (song->count) buf[song->count - 1].flags = 0;
    if (song->env == EnvAuto)
        song->env = (song->wave == Triangle || song->wave == Sine) ? Pad : Pluck;
    return song->count;
}

uint32_t ticks_to_ms(uint32_t ticks, uint16_t tempo)
{
    if (!tempo) tempo = 120;
    return (uint32_t)((uint64_t)ticks * 1250u / tempo);  // whole note = 240000/tempo ms
}

}  // namespace jx::jrt
