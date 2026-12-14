// SCHOOL Notes: list screen (new note, filter, options menu) + factories. The editor is notes_editor.cpp, the
// text widget notes_textarea.cpp and the files notes_store.cpp.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_widgets.h"
#include "notes_editor.h"
#include "notes_store.h"
#include "school_apps.h"

namespace school {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kNewCardH = 24, kNewPitch = 26, kNoteCardH = 28, kNotePitch = 30, kHdrPitch = 16, kFilterMax = 24;
int pitch_of(uint8_t kind) { return kind == 2 ? kHdrPitch : (kind == 0 ? kNewPitch : kNotePitch); }
constexpr int kMaxEntries = notes::kMaxInternal + notes::kMaxSd;

enum RowKind : uint8_t { RowNew, RowNote, RowHeader };
struct Row {
    int16_t e;     // entry index (RowNote)
    uint8_t kind;
};

enum Action { ActRename, ActCopySd, ActCopyDev, ActDelete };

bool ci_contains(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    if (!nl) return true;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

class NotesList : public Screen {
public:
    NotesList()
    {
        e_ = (notes::Info *)malloc(sizeof(notes::Info) * kMaxEntries);
        rows_ = (Row *)malloc(sizeof(Row) * (kMaxEntries + 2));
        ys_ = (int16_t *)malloc(sizeof(int16_t) * (kMaxEntries + 2));
        filter_[0] = 0;
        if (!e_ || !rows_ || !ys_) { toast("Out of memory"); return; }
        rescan(nullptr, false);
    }
    ~NotesList() override
    {
        free(e_);
        free(rows_);
        free(ys_);
    }

    const char *title() const override { return "Notes"; }
    bool animating() const override { return moving_; }

    void enter() override
    {
        if (!e_) return;
        if (seen_seq_ != notes::change_seq() || had_sd_ != storage::sd_ok()) {
            char f[24];
            bool sd = false, have = current_file(f, sizeof f, &sd);
            rescan(have ? f : nullptr, sd);
        }
    }

    void update(uint32_t dt) override
    {
        if (!rescue_tried_ && note_rescue_pending()) {  // text whose save failed as its editor closed
            rescue_tried_ = true;
            push(make_rescued_note_editor());
            return;
        }
        bool m = scr_.step(dt);
        if (m || moving_) invalidate();
        moving_ = m;
        if (blink_ms_ < 100000) blink_ms_ += dt;
        if (flen_ && ((blink_ms_ / 500) & 1) != last_blink_) {
            last_blink_ = (blink_ms_ / 500) & 1;
            invalidate();
        }
    }

    bool key(const KeyEvent &e) override
    {
        if (!e_) return false;
        const bool go = e.flags & (KF_DOWN | KF_REPEAT);
        if (!go) return false;
        const bool first = e.flags & KF_DOWN;
        const bool plain = !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN));
        switch (e.key) {
            case K_UP: step_sel(-1, (e.mods & MOD_SHIFT) ? 3 : 1); return true;
            case K_DOWN: step_sel(1, (e.mods & MOD_SHIFT) ? 3 : 1); return true;
            case K_LEFT: case K_RIGHT: return true;
            case K_ENTER:
                if (first) open_selected();
                return true;
            case K_TAB:
                if (first) options();
                return true;
            case K_ESC:
                if (!first) return true;
                if (flen_) { flen_ = 0; filter_[0] = 0; refilter(); }
                else pop();
                return true;
            case K_BACKSPACE:
                if (flen_) {
                    do { flen_--; } while (flen_ > 0 && ((unsigned char)filter_[flen_] & 0xC0) == 0x80);
                    filter_[flen_] = 0;
                    refilter();
                } else if (first) pop();
                return true;
            default: break;
        }
        if (e.key == K_G0 || !plain) return false;
        char ch = e.ch;
        if (ch < 32 || ch >= 127) return false;
        if (!flen_) {  // menu-style keys while there is no filter text
            if (ch == ';') { step_sel(-1, 1); return true; }
            if (ch == '.') { step_sel(1, 1); return true; }
            if (ch == '`') { if (first) pop(); return true; }
            if (ch == ' ') return true;
        }
        if (flen_ < kFilterMax) {
            filter_[flen_++] = ch;
            filter_[flen_] = 0;
            refilter();
        }
        return true;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool bold = th.icons == IconStyle::Solid;
        const Font &fs = *th.f_small;
        if (!e_) return;
        const int hints_y = a.y + a.h - kKeyHintH;

        if (!storage::data_ok()) {
            card(c, a, "Storage not available", "Notes cannot be saved right now", nullptr, 0);
            return;
        }
        if (ni_ + ns_ == 0) {
            static const KeyHint h[] = {{"ENTER", "write"}};
            card(c, a, "No notes yet", "Enter to write your first", h, 1);
            return;
        }

        int top = 3;
        if (flen_) {  // filter pill
            top = 21;
            int x = a.x + 6, w = a.w - 12, y = a.y + 2;
            if (bold) c.fillRoundRect(x, y, w, 16, th.radius, th.surface2);
            else {
                c.fillRoundRect(x, y, w, 16, 8, th.surface);
                c.roundRect(x, y, w, 16, 8, th.accent, 1);
            }
            int tx = x + 9;
            tx += c.text(fs, tx, y + 0, "Find", th.text_dim) + 6;
            int fw = c.text(*th.f_small, tx, y + 0, filter_, th.text);
            if (((blink_ms_ / 500) & 1) == 0) c.fillRect(tx + fw + 1, y + 3, 1, 10, th.accent);
        }
        vh_ = hints_y - 1 - (a.y + top) + 0;
        if (vh_ < 20) vh_ = 20;

        if (nrows_ == 0) {
            char m[48];
            snprintf(m, sizeof m, "Nothing matches \"%.20s\"", filter_);
            c.text(*th.f_body, a.x + a.w / 2, a.y + 52, m, th.text_dim, Align::Center);
            static const KeyHint h[] = {{"ESC", "clear"}};
            draw_key_hints(c, a, hints_y, h, 1);
            return;
        }

        c.pushClip({a.x, (int16_t)(a.y + top), a.w, (int16_t)vh_});
        const int scr = (int)(scr_.value + (scr_.value >= 0 ? 0.5f : -0.5f));
        const int x0 = a.x + (bold ? 4 : 6), w = a.w - (bold ? 12 : 12);
        for (int i = 0; i < nrows_; i++) {
            int y = a.y + top + ys_[i] - scr;
            int h = pitch_of(rows_[i].kind);
            if (y + h < a.y + top || y > a.y + top + vh_) continue;
            const bool sel = i == sel_;
            if (rows_[i].kind == RowHeader) {
                icon(c, IconId::Sdcard, (float)(x0 + 13), (float)(y + 8), 12, th.text_dim, 0, -1);
                c.text(fs, x0 + 24, y, "On microSD", th.text_dim);
                continue;
            }
            draw_card_bg(c, th, bold, x0, y, w, rows_[i].kind == RowNew ? kNewCardH : kNoteCardH, sel);
            if (rows_[i].kind == RowNew) {
                Color ink = (bold && sel) ? th.on_accent : th.accent;
                icon(c, IconId::Plus, (float)(x0 + 17), (float)(y + kNewCardH / 2), 13, ink, 0, -1);
                if (bold) c.text(*th.f_small, x0 + 32, y + 4, "New note", ink);
                else c.text(*th.f_bold, x0 + 32, y + 2, "New note", ink);
                continue;
            }
            const notes::Info &n = e_[rows_[i].e];
            Color ink = (bold && sel) ? th.on_accent : th.text;
            Color dim = (bold && sel) ? mix(th.accent, th.on_accent, 215) : th.text_dim;
            const int tx = x0 + (bold ? 9 : 15), tw = w - (tx - x0) - 8;
            char sub[80], when[24];
            notes::format_when(n.mtime, when, sizeof when);
            if (when[0] && n.snip[0]) snprintf(sub, sizeof sub, "%s  \xC2\xB7  %s", when, n.snip);
            else if (when[0]) snprintf(sub, sizeof sub, "%s", when);
            else if (n.snip[0]) snprintf(sub, sizeof sub, "%s", n.snip);
            else snprintf(sub, sizeof sub, "No more text");
            // a long title / first line: the selected card scrolls it, the others fade its end
            const Font &ft = bold ? fs : *th.f_bold;
            const int ty = bold ? y + 1 : y - 1;
            if (sel) {
                draw_marquee(c, ft, tx, ty, tw, n.title, ink);
                draw_marquee(c, fs, tx, y + 14, tw, sub, dim);
            } else {
                c.textClip(ft, tx, ty, tw, n.title, ink);
                c.textClip(fs, tx, y + 14, tw, sub, dim);
            }
        }
        c.popClip();

        // key hints
        if (flen_) {
            static const KeyHint h[] = {{"ENTER", "open"}, {"TAB", "options"}, {"ESC", "clear"}};
            draw_key_hints(c, a, hints_y, h, 3);
        } else if (nrows_ > 0 && rows_[sel_].kind == RowNew) {
            static const KeyHint h[] = {{"ENTER", "write"}, {"A-Z", "find"}};
            draw_key_hints(c, a, hints_y, h, 2);
        } else {
            static const KeyHint h[] = {{"ENTER", "open"}, {"TAB", "options"}, {"A-Z", "find"}};
            draw_key_hints(c, a, hints_y, h, 3);
        }
    }

private:
    static void draw_card_bg(Canvas &c, const Theme &th, bool bold, int x, int y, int w, int h, bool sel)
    {
        if (bold) {
            c.fillRoundRect(x, y, w, h, th.radius, sel ? th.accent : th.surface);
        } else {
            c.fillRoundRect(x, y + 1, w, h, th.radius, mix(th.bg, th.line, 150));
            c.fillRoundRect(x, y, w, h, th.radius, th.surface);
            c.roundRect(x, y, w, h, th.radius, sel ? th.accent : th.line, 1);
            if (sel) c.fillRoundRect(x + 5, y + 5, 3, h - 10, 1, th.accent);
        }
    }

    // A designed message panel: icon, headline, hint line, optional key hints.
    void card(Canvas &c, Rect a, const char *head, const char *sub, const KeyHint *h, int nh)
    {
        const Theme &th = theme();
        const bool bold = th.icons == IconStyle::Solid;
        int cw = 196, ch = 92, cx = a.x + (a.w - cw) / 2, cy = a.y + 8;
        if (bold) {
            c.fillRoundRect(cx, cy, cw, ch, th.radius, th.surface);
        } else {
            c.fillRoundRect(cx, cy + 1, cw, ch, 10, mix(th.bg, th.line, 150));
            c.fillRoundRect(cx, cy, cw, ch, 10, th.surface);
            c.roundRect(cx, cy, cw, ch, 10, th.line, 1);
        }
        icon(c, IconId::Notes, (float)(a.x + a.w / 2), (float)(cy + 22), 30, th.accent, 0, -1);
        c.text(bold ? *th.f_small : *th.f_bold, a.x + a.w / 2, cy + 41, head, th.text, Align::Center);
        c.text(*th.f_small, a.x + a.w / 2, cy + 60, sub, th.text_dim, Align::Center);
        if (nh) draw_key_hints(c, a, a.y + a.h - kKeyHintH - 4, h, nh);
    }

    // ------------------------------------------------------------ data
    bool current_file(char *out, size_t cap, bool *sd) const
    {
        if (sel_ < 0 || sel_ >= nrows_ || rows_[sel_].kind != RowNote) return false;
        const notes::Info &n = e_[rows_[sel_].e];
        snprintf(out, cap, "%s", n.file);
        *sd = n.sd != 0;
        return true;
    }

    void rescan(const char *keep_file, bool keep_sd)
    {
        notes::scan(e_, &ni_, &ns_);
        seen_seq_ = notes::change_seq();
        had_sd_ = storage::sd_ok();
        build_rows(keep_file, keep_sd, false);
        scr_.snap(0);
        ensure_visible(false);
    }

    void refilter()
    {
        blink_ms_ = 0;
        build_rows(nullptr, false, true);
        scr_.snap(0);
        ensure_visible(false);
        invalidate();
    }

    void build_rows(const char *keep_file, bool keep_sd, bool pick_first)
    {
        int old = sel_;
        nrows_ = 0;
        int y = 0;
        auto add = [&](RowKind k, int e) {
            rows_[nrows_] = {(int16_t)e, (uint8_t)k};
            ys_[nrows_] = (int16_t)y;
            y += pitch_of(k);
            nrows_++;
        };
        if (!flen_) add(RowNew, -1);
        bool header = false;
        for (int i = 0; i < ni_ + ns_; i++) {
            const notes::Info &n = e_[i];
            if (flen_ && !ci_contains(n.title, filter_) && !ci_contains(n.snip, filter_)) continue;
            if (n.sd && !header) { add(RowHeader, -1); header = true; }
            add(RowNote, i);
        }
        total_h_ = y;
        sel_ = -1;
        if (keep_file)
            for (int i = 0; i < nrows_; i++)
                if (rows_[i].kind == RowNote && e_[rows_[i].e].sd == (keep_sd ? 1 : 0) && !strcmp(e_[rows_[i].e].file, keep_file)) {
                    sel_ = i;
                    break;
                }
        if (sel_ < 0) {
            int want = pick_first ? 0 : (old < 0 ? 0 : old);
            if (want >= nrows_) want = nrows_ - 1;
            sel_ = want < 0 ? 0 : want;
            if (pick_first) {
                for (int i = 0; i < nrows_; i++)
                    if (rows_[i].kind == RowNote) { sel_ = i; break; }
            }
            if (nrows_ && rows_[sel_].kind == RowHeader) sel_ = sel_ + 1 < nrows_ ? sel_ + 1 : sel_ - 1;
        }
        if (sel_ < 0) sel_ = 0;
    }

    void step_sel(int dir, int n)
    {
        if (!nrows_) return;
        for (int k = 0; k < n; k++) {
            int t = sel_ + dir;
            if (t >= 0 && t < nrows_ && rows_[t].kind == RowHeader) t += dir;
            if (t < 0 || t >= nrows_) break;
            sel_ = t;
        }
        ensure_visible(true);
        invalidate();
    }

    void ensure_visible(bool animate)
    {
        if (!nrows_) return;
        int y = ys_[sel_], h = pitch_of(rows_[sel_].kind);
        int ytop = y;
        if (sel_ > 0 && rows_[sel_ - 1].kind == RowHeader) ytop = ys_[sel_ - 1];
        int target = (int)scr_.to;
        if (ytop - 2 < target) target = ytop - 2;
        if (y + h + 2 > target + vh_) target = y + h + 2 - vh_;
        int maxs = total_h_ + 2 - vh_;
        if (target > maxs) target = maxs;
        if (target < 0) target = 0;
        if (animate) scr_.start((float)target, 140, Ease::OutCubic);
        else scr_.snap((float)target);
        moving_ = animate;
    }

    // ------------------------------------------------------------ actions
    void open_selected()
    {
        if (sel_ < 0 || sel_ >= nrows_) return;
        if (rows_[sel_].kind == RowNew) {
            push(make_note_editor(nullptr));
        } else if (rows_[sel_].kind == RowNote) {
            char path[96];
            notes::path_of(e_[rows_[sel_].e], path, sizeof path);
            push(make_note_editor(path));
        }
    }

    void options()
    {
        if (sel_ < 0 || sel_ >= nrows_ || rows_[sel_].kind != RowNote) return;
        target_ = e_[rows_[sel_].e];
        char t[32];
        snprintf(t, sizeof t, "%.*s", (int)sizeof t - 1, target_.title);
        auto *m = new ListScreen(t, 4);
        int n = 0;
        m->add("Rename", ItemKind::Action, IconId::Edit);
        acts_[n++] = ActRename;
        if (storage::sd_ok()) {
            if (target_.sd) { m->add("Copy to device", ItemKind::Action, IconId::Files); acts_[n++] = ActCopyDev; }
            else { m->add("Copy to microSD", ItemKind::Action, IconId::Sdcard); acts_[n++] = ActCopySd; }
        }
        m->add("Delete", ItemKind::Action, IconId::Trash);
        acts_[n++] = ActDelete;
        m->set_callbacks(this, [](void *ctx, int i) {
            auto *self = (NotesList *)ctx;
            int act = self->acts_[i];
            pop();
            self->run(act);
        });
        push(m);
    }

    void run(int act)
    {
        switch (act) {
            case ActRename: rename_start(); break;
            case ActCopySd: copy_to(true); break;
            case ActCopyDev: copy_to(false); break;
            case ActDelete: delete_ask(); break;
            default: break;
        }
    }

    void target_path(char *out, size_t cap) const { notes::path_of(target_, out, cap); }

    void rename_start()
    {
        char path[96];
        target_path(path, sizeof path);
        char *buf = nullptr;
        size_t n = 0;
        if (!read_note(path, &buf, &n)) return;
        size_t ls, le;
        first_line_span(buf, n, &ls, &le);
        char init[130];
        if (le - ls > 120) {
            free(buf);
            toast("First line is too long: edit it in the note");
            return;
        }
        memcpy(init, buf + ls, le - ls);
        init[le - ls] = 0;
        free(buf);
        // trim leading blanks of the line for the editor field
        const char *p = init;
        while (*p == ' ') p++;
        push(new TextInputScreen("Rename note", p, 100,
                                 [](void *ctx, const char *text) { ((NotesList *)ctx)->rename_done(text); }, nullptr,
                                 this, false, "Title"));
    }

    void rename_done(const char *text)
    {
        char t[104];
        size_t tl = strlen(text);
        while (tl && (unsigned char)text[tl - 1] <= ' ') tl--;
        size_t ts = 0;
        while (ts < tl && (unsigned char)text[ts] <= ' ') ts++;
        if (tl <= ts) { toast("A title cannot be empty"); return; }
        snprintf(t, sizeof t, "%.*s", (int)(tl - ts), text + ts);
        char path[96];
        target_path(path, sizeof path);
        char *buf = nullptr;
        size_t n = 0;
        if (!read_note(path, &buf, &n)) return;
        size_t ls, le;
        first_line_span(buf, n, &ls, &le);
        size_t nl = strlen(t);
        size_t total = ls + nl + (n - le);
        if (total > notes::kMaxBytes) { free(buf); toast("Note is full (16 KB)"); return; }
        char *out = (char *)malloc(total + 1);
        if (!out) { free(buf); toast("Out of memory"); return; }
        memcpy(out, buf, ls);
        memcpy(out + ls, t, nl);
        memcpy(out + ls + nl, buf + le, n - le);
        bool ok = storage::write_atomic(path, out, total);
        free(out);
        free(buf);
        if (!ok) { toast("Could not rename: storage is full"); return; }
        notes::bump();
        rescan(target_.file, target_.sd != 0);
        toast("Renamed");
    }

    // Reads a whole note (<= 16 KB) into a new buffer.
    bool read_note(const char *path, char **out, size_t *n)
    {
        long size = storage::file_size(path);
        if (size < 0) { toast("Note not found"); rescan(nullptr, false); return false; }
        if (size > (long)notes::kMaxBytes) { toast("Too big (16 KB max)"); return false; }
        char *b = (char *)malloc((size_t)size + 1);
        if (!b) { toast("Out of memory"); return false; }
        long got = size ? storage::read_all(path, b, (size_t)size) : 0;
        if (got < 0) { free(b); toast("Could not read the note"); return false; }
        b[got] = 0;
        *out = b;
        *n = (size_t)got;
        return true;
    }

    // [ls, le): the first non-empty line (from its first character to just before the line break)
    static void first_line_span(const char *b, size_t n, size_t *ls, size_t *le)
    {
        size_t i = 0, start = 0;
        while (i < n && (unsigned char)b[i] <= ' ') {
            if (b[i] == '\n') start = i + 1;
            i++;
        }
        size_t e = i;
        while (e < n && b[e] != '\n' && b[e] != '\r') e++;
        if (i >= n) { start = n; e = n; }
        *ls = start;
        *le = e;
    }

    void copy_to(bool to_sd)
    {
        char src[96], dst[96], name[24];
        target_path(src, sizeof src);
        char *buf = nullptr;
        size_t n = 0;
        if (!read_note(src, &buf, &n)) return;
        const char *dir = to_sd ? notes::kSdDir : notes::kDir;
        bool ok = storage::ensure_dir(dir) && notes::new_name(to_sd, name, sizeof name);
        if (ok) {
            notes::path_of(to_sd, name, dst, sizeof dst);
            ok = storage::write_atomic(dst, buf, n);
        }
        free(buf);
        if (!ok) { toast(to_sd ? "Could not copy: card full or locked" : "Could not copy: storage full"); return; }
        notes::bump();
        rescan(name, to_sd);
        toast(to_sd ? "Copied to microSD" : "Copied to this device");
    }

    void delete_ask()
    {
        char msg[120];
        snprintf(msg, sizeof msg, "\"%.40s\" will be removed for good.", target_.title);
        static const char *const btn[] = {"Delete", "Cancel"};
        push(new DialogScreen("Delete note?", msg, btn, 2,
                              [](void *ctx, int choice) {
                                  if (choice == 0) ((NotesList *)ctx)->delete_done();
                              },
                              this, 1),
             Transition::Fade);
    }

    void delete_done()
    {
        char path[96], tmp[100];
        target_path(path, sizeof path);
        bool ok = storage::remove(path);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        if (storage::exists(tmp)) storage::remove(tmp);
        if (!ok && storage::exists(path)) { toast("Could not delete the note"); return; }
        notes::bump();
        rescan(nullptr, false);
        toast("Note deleted");
    }

    notes::Info *e_ = nullptr;
    Row *rows_ = nullptr;
    int16_t *ys_ = nullptr;
    int ni_ = 0, ns_ = 0, nrows_ = 0, sel_ = 0, total_h_ = 0, vh_ = 96;
    char filter_[kFilterMax + 2];
    int flen_ = 0;
    Tween scr_;
    bool moving_ = false, had_sd_ = false, rescue_tried_ = false;
    uint32_t last_blink_ = 0;
    uint32_t seen_seq_ = 0, blink_ms_ = 0;
    notes::Info target_ = {};
    uint8_t acts_[4] = {};
};

}  // namespace

Screen *make_notes() { return new NotesList(); }

void notes_subtitle(char *out, size_t cap)
{
    int n = notes::cached_count();
    if (n <= 0) snprintf(out, cap, "Write something");
    else if (n == 1) snprintf(out, cap, "1 note");
    else snprintf(out, cap, "%d notes", n);
}

}  // namespace school
