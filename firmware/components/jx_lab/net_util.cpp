// Platform-free parts of jx_net.h and the Roku key table (device, simulator, host tests).
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_irdb.h"
#include "jx_net.h"

namespace jx::lab::net {

namespace {
int strncasecmp_portable(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]);
        if (x != y || !x) return x - y;
    }
    return 0;
}
}  // namespace

bool parse_location(const char *resp, char *ip, size_t ipcap, uint16_t *port)
{
    for (const char *p = resp; *p; p++) {
        if ((p == resp || p[-1] == '\n') && !strncasecmp_portable(p, "location:", 9)) {
            p += 9;
            while (*p == ' ' || *p == '\t') p++;
            if (strncmp(p, "http://", 7)) return false;
            p += 7;
            size_t j = 0;
            while (*p && *p != ':' && *p != '/' && *p != '\r' && *p != '\n' && j + 1 < ipcap) ip[j++] = *p++;
            ip[j] = 0;
            *port = 80;
            if (*p == ':') *port = (uint16_t)atoi(p + 1);
            return is_ipv4(ip);
        }
    }
    return false;
}

bool xml_text(const char *xml, const char *tag, char *out, size_t cap)
{
    char open[40];
    snprintf(open, sizeof open, "<%s>", tag);
    const char *a = strstr(xml, open);
    if (!a || !cap) return false;
    a += strlen(open);
    const char *b = strstr(a, "</");
    if (!b) return false;
    size_t j = 0;
    static const struct { const char *e; char c; } ent[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'},
                                                            {"&apos;", '\''}};
    for (const char *p = a; p < b && j + 1 < cap;) {
        bool done = false;
        if (*p == '&')
            for (const auto &x : ent) {
                const size_t l = strlen(x.e);
                if (!strncmp(p, x.e, l)) { out[j++] = x.c; p += l; done = true; break; }
            }
        if (!done) out[j++] = *p++;
    }
    out[j] = 0;
    return true;
}

size_t url_encode(const char *in, char *out, size_t cap)
{
    static const char *hex = "0123456789ABCDEF";
    size_t j = 0;
    if (!cap) return 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            if (j + 1 >= cap) break;
            out[j++] = (char)*p;
        } else {
            if (j + 3 >= cap) break;
            out[j++] = '%';
            out[j++] = hex[*p >> 4];
            out[j++] = hex[*p & 15];
        }
    }
    out[j] = 0;
    return j;
}

bool is_ipv4(const char *s)
{
    int parts = 0;
    while (*s) {
        if (!isdigit((unsigned char)*s)) return false;
        int v = 0, d = 0;
        while (isdigit((unsigned char)*s)) { v = v * 10 + (*s++ - '0'); if (++d > 3) return false; }
        if (v > 255) return false;
        parts++;
        if (*s == '.') { s++; if (!*s) return false; }
        else if (*s) return false;
    }
    return parts == 4;
}

}  // namespace jx::lab::net

namespace jx::lab::roku {

const char *ecp_key(int k)
{
    namespace d = jx::lab::irdb;
    switch (k) {
        case d::Power: return "Power";
        case d::PowerOn: return "PowerOn";
        case d::PowerOff: return "PowerOff";
        case d::VolUp: return "VolumeUp";
        case d::VolDn: return "VolumeDown";
        case d::Mute: return "VolumeMute";
        case d::ChUp: return "ChannelUp";
        case d::ChDn: return "ChannelDown";
        case d::Input: return "InputTuner";
        case d::Up: return "Up";
        case d::Down: return "Down";
        case d::Left: return "Left";
        case d::Right: return "Right";
        case d::Ok: return "Select";
        case d::Back: case d::Exit: return "Back";
        case d::Home: return "Home";
        case d::Info: case d::Menu: case d::Settings: return "Info";
        case d::Play: case d::Pause: case d::PlayPause: return "Play";
        case d::Rewind: return "Rev";
        case d::FastFwd: return "Fwd";
        case d::Prev: return "InstantReplay";
        default: return nullptr;
    }
}

int lit_path(const char *s, char *out, size_t cap)
{
    const unsigned char c = (unsigned char)*s;
    if (!c) return 0;
    int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    for (int i = 1; i < len; i++)
        if (!s[i]) { len = i; break; }
    char one[5] = {};
    memcpy(one, s, (size_t)len);
    char enc[16];
    net::url_encode(one, enc, sizeof enc);
    snprintf(out, cap, "/keypress/Lit_%s", enc);
    return len;
}

}  // namespace jx::lab::roku
