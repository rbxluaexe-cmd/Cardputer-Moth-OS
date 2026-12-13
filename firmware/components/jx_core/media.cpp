// Media tags: ID3v2.2/2.3/2.4 and ID3v1 for MP3, LIST/INFO for WAV. Platform-free (stdio only), so the simulator
// and the host tests use this file as it is.
#include "jx_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

namespace jx::media {

namespace {

constexpr size_t kMaxFrame = 512;  // longer text frames are cut (titles never need more)

// Appends code point cp to out as UTF-8 (never splits a sequence at the end).
void put_utf8(char *out, size_t cap, size_t &n, uint32_t cp)
{
    char b[4];
    size_t k;
    if (cp < 0x80) { b[0] = (char)cp; k = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3F)); k = 2; }
    else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F));
        k = 3;
    } else {
        b[0] = (char)(0xF0 | (cp >> 18)); b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (char)(0x80 | (cp & 0x3F));
        k = 4;
    }
    if (n + k >= cap) return;
    memcpy(out + n, b, k);
    n += k;
    out[n] = 0;
}

void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (unsigned char)s[n - 1] <= ' ') s[--n] = 0;
    size_t i = 0;
    while (s[i] && (unsigned char)s[i] <= ' ') i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

// ID3 text: first byte = encoding (0 Latin-1, 1 UTF-16 with BOM, 2 UTF-16BE, 3 UTF-8). Stops at the first NUL
// (ID3v2.4 lists several values separated by NUL: the first one is enough here).
void decode_text(const uint8_t *p, size_t len, char *out, size_t cap)
{
    size_t n = 0;
    out[0] = 0;
    if (!len) return;
    uint8_t enc = p[0];
    p++, len--;
    if (enc == 0) {
        for (size_t i = 0; i < len && p[i]; i++) put_utf8(out, cap, n, p[i]);
    } else if (enc == 3) {
        size_t m = 0;
        while (m < len && p[m]) m++;
        for (size_t i = 0; i < m;) {  // whole code points only, so a cut never leaves half a character
            unsigned char c = p[i];
            size_t k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
            if (i + k > m || n + k >= cap) break;
            memcpy(out + n, p + i, k);
            n += k;
            i += k;
        }
        out[n] = 0;
    } else {
        bool be = enc == 2;
        size_t i = 0;
        if (enc == 1 && len >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) { be = false; i = 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { be = true; i = 2; }
        }
        for (; i + 1 < len; i += 2) {
            uint32_t u = be ? (uint32_t)(p[i] << 8 | p[i + 1]) : (uint32_t)(p[i + 1] << 8 | p[i]);
            if (u == 0) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < len) {
                uint32_t lo = be ? (uint32_t)(p[i + 2] << 8 | p[i + 3]) : (uint32_t)(p[i + 3] << 8 | p[i + 2]);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
                else u = 0xFFFD;
            } else if (u >= 0xD800 && u < 0xE000) u = 0xFFFD;
            put_utf8(out, cap, n, u);
        }
    }
    trim(out);
}

uint32_t syncsafe(const uint8_t *b) { return (uint32_t)(b[0] & 0x7F) << 21 | (b[1] & 0x7F) << 14 | (b[2] & 0x7F) << 7 | (b[3] & 0x7F); }
uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }
uint32_t le32(const uint8_t *b) { return (uint32_t)b[3] << 24 | b[2] << 16 | b[1] << 8 | b[0]; }

// Removes ID3 "unsynchronisation" (0xFF 0x00 -> 0xFF) in place, returns the new length.
size_t unsync(uint8_t *p, size_t n)
{
    size_t w = 0;
    for (size_t r = 0; r < n; r++) {
        p[w++] = p[r];
        if (p[r] == 0xFF && r + 1 < n && p[r + 1] == 0x00) r++;
    }
    return w;
}

void take(const char *id, const uint8_t *data, size_t len, Tags *t)
{
    char *dst = nullptr;
    size_t cap = 0;
    if (!strcmp(id, "TIT2") || !strcmp(id, "TT2")) { dst = t->title; cap = sizeof t->title; }
    else if (!strcmp(id, "TPE1") || !strcmp(id, "TP1")) { dst = t->artist; cap = sizeof t->artist; }
    else if (!strcmp(id, "TALB") || !strcmp(id, "TAL")) { dst = t->album; cap = sizeof t->album; }
    else if (!strcmp(id, "TRCK") || !strcmp(id, "TRK")) {
        char b[16];
        decode_text(data, len, b, sizeof b);
        t->track = (uint16_t)atoi(b);  // "3/12" -> 3
        return;
    }
    if (dst && !dst[0]) decode_text(data, len, dst, cap);
}

void read_id3v2(FILE *f, Tags *t)
{
    uint8_t h[10];
    if (fseek(f, 0, SEEK_SET) || fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3)) return;
    const uint8_t ver = h[3], flags = h[5];
    if (ver < 2 || ver > 4) return;
    uint32_t size = syncsafe(h + 6);
    const bool tag_unsync = flags & 0x80;
    long end = 10 + (long)size;
    if (ver >= 3 && (flags & 0x40)) {  // extended header: skip it
        uint8_t e[4];
        if (fread(e, 1, 4, f) != 4) return;
        uint32_t es = ver == 4 ? syncsafe(e) : be32(e) + 4;
        if (ver == 4 && es < 4) return;
        fseek(f, 10 + (long)es, SEEK_SET);
    }
    uint8_t *buf = (uint8_t *)malloc(kMaxFrame);
    if (!buf) return;
    const int hlen = ver == 2 ? 6 : 10;
    for (int guard = 0; guard < 400; guard++) {
        long at = ftell(f);
        if (at < 0 || at + hlen > end) break;
        uint8_t fh[10];
        if (fread(fh, 1, (size_t)hlen, f) != (size_t)hlen || fh[0] == 0) break;  // padding
        char id[5] = {};
        uint32_t fs;
        uint16_t fflags = 0;
        if (ver == 2) {
            memcpy(id, fh, 3);
            fs = (uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5];
        } else {
            memcpy(id, fh, 4);
            fs = ver == 4 ? syncsafe(fh + 4) : be32(fh + 4);
            fflags = (uint16_t)(fh[8] << 8 | fh[9]);
        }
        for (int i = 0; id[i]; i++)
            if (!isupper((unsigned char)id[i]) && !isdigit((unsigned char)id[i])) { free(buf); return; }  // garbage
        if (fs == 0 || at + hlen + (long)fs > end) break;
        const bool compressed_or_encrypted = ver == 3 ? (fflags & 0x00C0) : ver == 4 ? (fflags & 0x000C) : false;
        if (id[0] == 'T' && !compressed_or_encrypted) {
            size_t n = fs > kMaxFrame ? kMaxFrame : fs;
            if (fread(buf, 1, n, f) != n) break;
            size_t skip = 0;
            if (ver == 4 && (fflags & 0x0001) && n >= 4) skip = 4;  // data length indicator
            if (tag_unsync || (ver == 4 && (fflags & 0x0002))) n = skip + unsync(buf + skip, n - skip);
            take(id, buf + skip, n - skip, t);
            if (fs > n) fseek(f, at + hlen + (long)fs, SEEK_SET);
        } else {
            fseek(f, (long)fs, SEEK_CUR);
        }
        fseek(f, at + hlen + (long)fs, SEEK_SET);
    }
    free(buf);
}

void latin1_field(const uint8_t *p, size_t len, char *out, size_t cap)
{
    if (out[0]) return;
    size_t n = 0;
    out[0] = 0;
    for (size_t i = 0; i < len && p[i]; i++) put_utf8(out, cap, n, p[i]);
    trim(out);
}

void read_id3v1(FILE *f, Tags *t)
{
    uint8_t b[128];
    if (fseek(f, -128, SEEK_END) || fread(b, 1, 128, f) != 128 || memcmp(b, "TAG", 3)) return;
    latin1_field(b + 3, 30, t->title, sizeof t->title);
    latin1_field(b + 33, 30, t->artist, sizeof t->artist);
    latin1_field(b + 63, 30, t->album, sizeof t->album);
    if (!t->track && b[125] == 0 && b[126]) t->track = b[126];  // ID3v1.1
}

void read_wav_info(FILE *f, Tags *t)
{
    uint8_t h[12];
    if (fseek(f, 0, SEEK_SET) || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return;
    uint8_t *buf = (uint8_t *)malloc(kMaxFrame);
    if (!buf) return;
    for (int i = 0; i < 32; i++) {
        uint8_t ck[8];
        if (fread(ck, 1, 8, f) != 8) break;
        uint32_t sz = le32(ck + 4);
        long next = ftell(f) + (long)sz + (long)(sz & 1);
        if (!memcmp(ck, "LIST", 4) && sz >= 4) {
            uint8_t typ[4];
            if (fread(typ, 1, 4, f) != 4) break;
            if (!memcmp(typ, "INFO", 4)) {
                long lend = next;
                while (ftell(f) + 8 <= lend) {
                    uint8_t sh[8];
                    if (fread(sh, 1, 8, f) != 8) break;
                    uint32_t ss = le32(sh + 4);
                    long snext = ftell(f) + (long)ss + (long)(ss & 1);
                    size_t n = ss > kMaxFrame ? kMaxFrame : ss;
                    if (fread(buf, 1, n, f) != n) break;
                    char *dst = !memcmp(sh, "INAM", 4) ? t->title : !memcmp(sh, "IART", 4) ? t->artist
                              : !memcmp(sh, "IPRD", 4) ? t->album : nullptr;
                    size_t cap = dst == t->title ? sizeof t->title : sizeof t->artist;
                    if (dst && !dst[0]) {  // WAV INFO text has no declared encoding: keep valid UTF-8, else Latin-1
                        size_t k = 0;
                        bool ascii_or_utf8 = true;
                        for (size_t j = 0; j < n && buf[j]; j++) if (buf[j] >= 0x80) { ascii_or_utf8 = false; break; }
                        if (ascii_or_utf8) {
                            for (size_t j = 0; j < n && buf[j] && k + 1 < cap; j++) dst[k++] = (char)buf[j];
                            dst[k] = 0;
                            trim(dst);
                        } else latin1_field(buf, n, dst, cap);
                    }
                    if (!memcmp(sh, "ITRK", 4) && !t->track) {
                        char b[8] = {};
                        memcpy(b, buf, n < 7 ? n : 7);
                        t->track = (uint16_t)atoi(b);
                    }
                    fseek(f, snext, SEEK_SET);
                }
            }
        }
        if (fseek(f, next, SEEK_SET)) break;
    }
    free(buf);
}

bool ends_with(const char *s, const char *ext)
{
    size_t ls = strlen(s), le = strlen(ext);
    if (ls < le) return false;
    for (size_t i = 0; i < le; i++)
        if (tolower((unsigned char)s[ls - le + i]) != ext[i]) return false;
    return true;
}

}  // namespace

bool is_audio(const char *name) { return name && (ends_with(name, ".mp3") || ends_with(name, ".wav")); }

bool read_tags(const char *path, Tags *out)
{
    memset(out, 0, sizeof *out);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (ends_with(path, ".wav")) read_wav_info(f, out);
    else {
        read_id3v2(f, out);
        read_id3v1(f, out);
    }
    fclose(f);
    return true;
}

}  // namespace jx::media
