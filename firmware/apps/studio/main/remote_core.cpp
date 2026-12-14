// Remote app: the remote being used (database or card file), "My remotes", sending, shared drawing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;
namespace irdb = jx::lab::irdb;
namespace irfile = jx::lab::irfile;

Source::~Source() { delete file; }

int Source::count() const { return file ? file->n : irdb::set_buttons(set); }

const char *Source::name(int i) const { return file ? file->btn[i].name : irdb::key_name(irdb::set_button(set, i, nullptr)); }

uint16_t Source::key(int i) const
{
    if (file) return file->btn[i].key;
    uint16_t k = irdb::set_button(set, i, nullptr);
    return k < irdb::kStdKeys ? k : 0xFFFF;
}

bool Source::at(int i, jx::lab::IrSignal *s) const
{
    if (i < 0 || i >= count()) return false;
    if (file) { *s = file->btn[i].sig; return true; }
    int sig;
    irdb::set_button(set, i, &sig);
    *s = irdb::signal(sig);
    return true;
}

int Source::find(int k) const
{
    if (file) return file->find(k);
    for (int i = 0; i < count(); i++)
        if (irdb::set_button(set, i, nullptr) == k) return i;
    if (k == irdb::Power) {  // separate on / off buttons
        int i = find(irdb::PowerOn);
        return i >= 0 ? i : find(irdb::PowerOff);
    }
    return -1;
}

int Source::find_name(const char *n) const
{
    for (int i = 0; i < count(); i++)
        if (!strcmp(name(i), n)) return i;
    return -1;
}

Source *source_db(int set)
{
    if (set < 0 || set >= irdb::kDb.n_sets) return nullptr;
    Source *s = new Source();
    s->set = set;
    const int b = irdb::set_brand(set);
    snprintf(s->title, sizeof s->title, "%s %s", irdb::brand_name(b), irdb::set_model(set));
    snprintf(s->saved, sizeof s->saved, "d|%d|%s|%s", irdb::set_cat(set), irdb::brand_name(b), irdb::set_model(set));
    return s;
}

Source *source_file(const char *path, char *err, size_t errcap)
{
    FILE *f = storage::open(path, "rb");
    if (!f) { snprintf(err, errcap, storage::sd_ok() ? "Cannot open the file" : "No microSD card"); return nullptr; }
    irfile::Remote *r = new irfile::Remote();
    if (!irfile::load_file(f, r, err, errcap)) { delete r; return nullptr; }
    Source *s = new Source();
    s->file = r;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(s->title, sizeof s->title, "%s", base);
    char *dot = strrchr(s->title, '.');
    if (dot) *dot = 0;
    for (char *p = s->title; *p; p++) if (*p == '_') *p = ' ';
    snprintf(s->saved, sizeof s->saved, "f|%s", path);
    return s;
}

Source *source_saved(const char *sv, char *err, size_t errcap)
{
    if (!strncmp(sv, "f|", 2)) return source_file(sv + 2, err, errcap);
    // d|cat|brand|model
    char tmp[96];
    snprintf(tmp, sizeof tmp, "%s", sv);
    char *p1 = strchr(tmp, '|'), *p2 = p1 ? strchr(p1 + 1, '|') : nullptr, *p3 = p2 ? strchr(p2 + 1, '|') : nullptr;
    if (tmp[0] != 'd' || !p3) { snprintf(err, errcap, "Saved remote is damaged"); return nullptr; }
    *p2 = *p3 = 0;
    const int cat = atoi(p1 + 1);
    const int b = irdb::find_brand(cat, p2 + 1);
    const int s = b >= 0 ? irdb::find_set(b, p3 + 1) : -1;
    if (s < 0) { snprintf(err, errcap, "This remote is not in this version"); return nullptr; }
    return source_db(s);
}

static void slot_key(int slot, char *k) { snprintf(k, 16, "rm%d", slot % 100); }

int saved_get(int slot, char *out, size_t cap)
{
    char k[16];
    slot_key(slot, k);
    settings::get_s(k, out, cap, "");
    return (int)strlen(out);
}

bool saved_add(const char *s)
{
    char cur[96];
    int empty = -1;
    for (int i = 0; i < kSaved; i++) {
        if (!saved_get(i, cur, sizeof cur)) { if (empty < 0) empty = i; continue; }
        if (!strcmp(cur, s)) return true;
    }
    if (empty < 0) return false;
    char k[16];
    slot_key(empty, k);
    settings::set_s(k, s);
    return true;
}

void saved_remove(int slot)
{
    char k[16];
    slot_key(slot, k);
    settings::set_s(k, "");
}

void saved_label(const char *s, char *out, size_t cap)
{
    if (!strncmp(s, "f|", 2)) {
        const char *base = strrchr(s, '/');
        snprintf(out, cap, "%s", base ? base + 1 : s + 2);
        char *dot = strrchr(out, '.');
        if (dot) *dot = 0;
        for (char *p = out; *p; p++) if (*p == '_') *p = ' ';
        return;
    }
    const char *p1 = strchr(s, '|'), *p2 = p1 ? strchr(p1 + 1, '|') : nullptr;
    snprintf(out, cap, "%s", p2 ? p2 + 1 : s);
    for (char *p = out; *p; p++) if (*p == '|') *p = ' ';
}

bool send(const jx::lab::IrSignal &s, const char *what, bool held, char *msg, size_t cap)
{
    esp_err_t e = jx::lab::ir_send_signal(s, 0, held);
    if (e != ESP_OK) { snprintf(msg, cap, "IR transmitter failed"); return false; }
    if (s.proto == jx::lab::IrProto::Raw) snprintf(msg, cap, "Sent %s (recorded, %u kHz)", what, (unsigned)(s.b / 1000));
    else snprintf(msg, cap, "Sent %s (%s %X/%X)", what, jx::lab::ir_proto_name(s.proto), (unsigned)s.a, (unsigned)s.b);
    return true;
}

void release() { jx::lab::ir_release(); }

void cell(Canvas &c, int x, int y, int w, int h, const char *label, bool sel, bool hot, bool off)
{
    const Theme &th = theme();
    const Color fill = hot ? th.accent2 : sel ? th.accent : th.surface;
    c.fillRoundRect(x, y, w, h, th.radius, fill);
    const Color ink = sel || hot ? th.on_accent : off ? th.text_dim : th.text;
    c.textClip(*th.f_small, x + 2, y + (h - 12) / 2, w - 4, label, ink, Align::Center);
    if (off && !sel) c.fillRect(x + 4, y + h / 2, w - 8, 1, th.text_dim);  // struck through: this remote lacks it
}

}  // namespace studio::remote
