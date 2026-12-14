// Flipper ".ir" file reader. Streams the file with fgetc (raw "data:" lines can be several KB long), so it needs
// no line buffer. Format: "Filetype: IR signals file", then blocks of name / type (parsed | raw) / protocol /
// address / command or frequency / duty_cycle / data, separated by "#" comment lines.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_irdb.h"
#include "jx_irfile.h"

namespace jx::lab::irfile {

void Remote::clear()
{
    free(btn);
    free(raw);
    btn = nullptr;
    raw = nullptr;
    n = 0;
    skipped = 0;
    raw_n = 0;
}

int Remote::find(int key) const
{
    for (int i = 0; i < n; i++)
        if (btn[i].key == key) return i;
    if (key == irdb::Power) {
        for (int i = 0; i < n; i++)
            if (btn[i].key == irdb::PowerOn) return i;
        for (int i = 0; i < n; i++)
            if (btn[i].key == irdb::PowerOff) return i;
    }
    return -1;
}

uint16_t key_from_name(const char *name)
{
    // lower case, spaces -> '_' (the same folding as tools/ir/gen_irdb.py)
    char k[24];
    size_t j = 0;
    for (const char *p = name; *p && j < sizeof k - 1; p++) k[j++] = *p == ' ' ? '_' : (char)tolower((unsigned char)*p);
    k[j] = 0;
    static const struct { const char *n; uint16_t key; } syn[] = {
        {"power", irdb::Power}, {"pwr", irdb::Power}, {"power_toggle", irdb::Power}, {"on_off", irdb::Power},
        {"onoff", irdb::Power}, {"standby", irdb::Power}, {"power_on", irdb::PowerOn}, {"poweron", irdb::PowerOn},
        {"on", irdb::PowerOn}, {"power_off", irdb::PowerOff}, {"poweroff", irdb::PowerOff}, {"off", irdb::PowerOff},
        {"vol_up", irdb::VolUp}, {"vol+", irdb::VolUp}, {"volume_up", irdb::VolUp}, {"volup", irdb::VolUp},
        {"vol_plus", irdb::VolUp}, {"vol_dn", irdb::VolDn}, {"vol_down", irdb::VolDn}, {"vol-", irdb::VolDn},
        {"volume_down", irdb::VolDn}, {"voldown", irdb::VolDn}, {"vol_minus", irdb::VolDn}, {"mute", irdb::Mute},
        {"ch_next", irdb::ChUp}, {"ch_up", irdb::ChUp}, {"ch+", irdb::ChUp}, {"channel_up", irdb::ChUp},
        {"chup", irdb::ChUp}, {"ch_prev", irdb::ChDn}, {"ch_dn", irdb::ChDn}, {"ch_down", irdb::ChDn},
        {"ch-", irdb::ChDn}, {"channel_down", irdb::ChDn}, {"chdown", irdb::ChDn}, {"input", irdb::Input},
        {"source", irdb::Input}, {"tv/av", irdb::Input}, {"tv_av", irdb::Input}, {"av", irdb::Input},
        {"inputs", irdb::Input}, {"up", irdb::Up}, {"down", irdb::Down}, {"left", irdb::Left}, {"right", irdb::Right},
        {"ok", irdb::Ok}, {"enter", irdb::Ok}, {"select", irdb::Ok}, {"back", irdb::Back}, {"return", irdb::Back},
        {"exit", irdb::Exit}, {"home", irdb::Home}, {"smart", irdb::Home}, {"smart_hub", irdb::Home},
        {"menu", irdb::Menu}, {"info", irdb::Info}, {"display", irdb::Info}, {"guide", irdb::Guide},
        {"epg", irdb::Guide}, {"settings", irdb::Settings}, {"tools", irdb::Settings}, {"options", irdb::Settings},
        {"option", irdb::Settings}, {"setup", irdb::Settings}, {"play", irdb::Play}, {"pause", irdb::Pause},
        {"play_pause", irdb::PlayPause}, {"playpause", irdb::PlayPause}, {"stop", irdb::Stop},
        {"rewind", irdb::Rewind}, {"rew", irdb::Rewind}, {"fast_ba", irdb::Rewind}, {"fast_back", irdb::Rewind},
        {"rw", irdb::Rewind}, {"fast_forward", irdb::FastFwd}, {"forward", irdb::FastFwd}, {"fast_fo", irdb::FastFwd},
        {"ff", irdb::FastFwd}, {"fwd", irdb::FastFwd}, {"prev", irdb::Prev}, {"previous", irdb::Prev},
        {"skip_back", irdb::Prev}, {"next", irdb::Next}, {"skip_fwd", irdb::Next}, {"record", irdb::Record},
        {"rec", irdb::Record}, {"red", irdb::Red}, {"green", irdb::Green}, {"yellow", irdb::Yellow},
        {"blue", irdb::Blue}, {"netflix", irdb::Netflix}, {"youtube", irdb::YouTube}, {"prime_video", irdb::Prime},
        {"prime", irdb::Prime}, {"amazon", irdb::Prime}, {"subtitle", irdb::Subtitles}, {"subtitles", irdb::Subtitles},
        {"cc", irdb::Subtitles}, {"pre_ch", irdb::LastCh}, {"prech", irdb::LastCh}, {"recall", irdb::LastCh},
        {"last", irdb::LastCh}, {"flashback", irdb::LastCh}, {"sleep", irdb::Sleep}, {"aspect", irdb::Aspect},
        {"ratio", irdb::Aspect}, {"text", irdb::Text}, {"teletext", irdb::Text}, {"ttx", irdb::Text},
        {"apps", irdb::Apps},
    };
    if (k[0] >= '0' && k[0] <= '9' && !k[1]) return (uint16_t)(irdb::D0 + (k[0] - '0'));
    for (const auto &s : syn)
        if (!strcmp(k, s.n)) return s.key;
    return 0xFFFF;
}

namespace {

struct Reader {
    FILE *f;
    int c = 0;
    int get() { return c = fgetc(f); }
    // skip to the start of the next line
    void eol() { while (c != '\n' && c != EOF) get(); }
    void spaces() { while (c == ' ' || c == '\t' || c == '\r') get(); }
    // reads the rest of the line (trimmed, cut to cap-1)
    void rest(char *out, size_t cap)
    {
        spaces();
        size_t j = 0;
        while (c != '\n' && c != EOF) {
            if (c != '\r' && j < cap - 1) out[j++] = (char)c;
            get();
        }
        while (j && out[j - 1] == ' ') j--;
        out[j] = 0;
    }
    // next whitespace-separated token on this line; false at the end of the line
    bool token(char *out, size_t cap)
    {
        spaces();
        if (c == '\n' || c == EOF) return false;
        size_t j = 0;
        while (c != '\n' && c != EOF && c != ' ' && c != '\t' && c != '\r') {
            if (j < cap - 1) out[j++] = (char)c;
            get();
        }
        out[j] = 0;
        return true;
    }
};

// "07 00 00 00" -> little-endian value
bool hex_le(Reader &r, uint32_t *v)
{
    char t[8];
    uint32_t x = 0;
    int i = 0;
    while (r.token(t, sizeof t)) {
        char *e;
        unsigned long b = strtoul(t, &e, 16);
        if (*e || b > 0xFF || i >= 4) return false;
        x |= (uint32_t)b << (8 * i++);
    }
    *v = x;
    return i > 0;
}

}  // namespace

bool load(const char *path, Remote *out, char *err, size_t errcap)
{
    FILE *f = fopen(path, "rb");
    if (!f) { out->clear(); snprintf(err, errcap, "Cannot open the file"); return false; }
    return load_file(f, out, err, errcap);
}

bool load_file(FILE *f, Remote *out, char *err, size_t errcap)
{
    out->clear();
    if (!f) { snprintf(err, errcap, "Cannot open the file"); return false; }
    out->btn = (Button *)calloc(kMaxButtons, sizeof(Button));
    if (!out->btn) { fclose(f); snprintf(err, errcap, "Not enough memory"); return false; }
    Reader r{f};
    r.get();
    if (r.c == 0xEF) { r.get(); r.get(); r.get(); }  // UTF-8 byte order mark (some files are saved with one)
    char key[20], val[40];
    bool header = false, have = false, bad = false, raw = false;
    Button cur = {};
    IrProto proto = IrProto::Count;
    uint32_t addr = 0, cmd = 0, freq = 38000;
    size_t raw_start = 0, raw_len = 0;

    auto finish = [&]() {
        if (!have) return;
        have = false;
        bool ok = !bad && out->n < kMaxButtons;
        if (ok && raw) {
            ok = raw_len >= 2 && freq >= 10000 && freq <= 100000;
            cur.sig.proto = IrProto::Raw;
            cur.sig.n = (uint16_t)raw_len;
            cur.sig.a = (uint32_t)raw_start;  // offset now, pointer after the whole file is read (realloc)
            cur.sig.b = freq;
        } else if (ok) {
            ok = proto != IrProto::Count;
            cur.sig.proto = proto;
            cur.sig.a = addr;
            cur.sig.b = cmd;
        }
        if (ok) out->btn[out->n++] = cur;
        else {
            out->skipped++;
            if (raw) out->raw_n = raw_start;  // give the timings back
        }
    };

    while (r.c != EOF) {
        r.spaces();
        if (r.c == '#' || r.c == '\n') { r.eol(); r.get(); continue; }
        size_t j = 0;
        while (r.c != ':' && r.c != '\n' && r.c != EOF) {
            if (j < sizeof key - 1) key[j++] = (char)tolower(r.c);
            r.get();
        }
        key[j] = 0;
        if (r.c != ':') { r.eol(); r.get(); continue; }
        r.get();
        if (!strcmp(key, "filetype")) {
            r.rest(val, sizeof val);
            header = !strcmp(val, "IR signals file") || !strcmp(val, "IR library file");
        } else if (!strcmp(key, "name")) {
            finish();
            cur = {};
            r.rest(cur.name, sizeof cur.name);
            for (char *p = cur.name; *p; p++) if (*p == '_') *p = ' ';
            cur.key = key_from_name(cur.name);
            have = true;
            bad = raw = false;
            proto = IrProto::Count;
            addr = cmd = 0;
            freq = 38000;
            raw_len = 0;
            raw_start = out->raw_n;
        } else if (!strcmp(key, "type")) {
            r.rest(val, sizeof val);
            raw = !strcmp(val, "raw");
            if (!raw && strcmp(val, "parsed")) bad = true;
        } else if (!strcmp(key, "protocol")) {
            r.rest(val, sizeof val);
            proto = ir_proto_from_name(val);
        } else if (!strcmp(key, "address")) {
            if (!hex_le(r, &addr)) bad = true;
        } else if (!strcmp(key, "command")) {
            if (!hex_le(r, &cmd)) bad = true;
        } else if (!strcmp(key, "frequency")) {
            r.rest(val, sizeof val);
            freq = (uint32_t)strtoul(val, nullptr, 10);
        } else if (!strcmp(key, "data")) {
            char t[12];
            while (r.token(t, sizeof t)) {
                char *e;
                unsigned long d = strtoul(t, &e, 10);
                if (*e || d == 0) { bad = true; continue; }
                if (out->raw_n >= kMaxRaw) { bad = true; continue; }
                if (!out->raw) {
                    out->raw = (uint16_t *)malloc(kMaxRaw * sizeof(uint16_t));
                    if (!out->raw) { bad = true; continue; }
                }
                out->raw[out->raw_n++] = (uint16_t)(d > 65535 ? 65535 : d);
                raw_len++;
            }
        }
        r.eol();
        r.get();
    }
    finish();
    fclose(f);
    if (!header) {
        out->clear();
        snprintf(err, errcap, "Not a Flipper IR file");
        return false;
    }
    if (out->raw) {  // shrink to what was used, then point the raw buttons at their timings
        if (out->raw_n) {
            uint16_t *p = (uint16_t *)realloc(out->raw, out->raw_n * sizeof(uint16_t));
            if (p) out->raw = p;
        } else {
            free(out->raw);
            out->raw = nullptr;
        }
    }
    for (int i = 0; i < out->n; i++)
        if (out->btn[i].sig.proto == IrProto::Raw) out->btn[i].sig.raw = out->raw + out->btn[i].sig.a;
    if (!out->n) {
        int sk = out->skipped;
        out->clear();
        snprintf(err, errcap, sk ? "No button could be read" : "The file has no buttons");
        return false;
    }
    return true;
}

}  // namespace jx::lab::irfile
