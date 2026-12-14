// STUDIO Files: the browser (places, folders, files) + the app entry point.
#pragma GCC diagnostic ignored "-Wformat-truncation"  // paths and names are cut on purpose (length-checked)
#include <stdio.h>
#include <string.h>
#include "files_app.h"
#include "files_dir.h"
#include "files_view.h"
#include "jx_core.h"
#include "jx_widgets.h"
#include "media_player.h"
#include "media_ui.h"

namespace studio::files {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kRowH = 19, kPitch = 21, kDetailH = 14;
constexpr size_t kBrowseCap = kPathCap - 2;

enum class Mode : uint8_t { Places, Reading, Ready, Unreadable };

struct Place {
    const char *label, *base;
    IconId icon;
    uint64_t free_b, total_b;
    bool known;
};

// Something is playing from `path` (a file) or from inside it (a folder): never rename or delete that.
bool music_uses(const char *path)
{
    sound::MusicInfo mi = sound::music_info();
    if (mi.state != sound::Music::Loading && mi.state != sound::Music::Playing && mi.state != sound::Music::Paused)
        return false;
    const size_t n = strlen(path);
    return !strncmp(mi.path, path, n) && (mi.path[n] == 0 || mi.path[n] == '/');
}

bool first_entry_cb(void *, const char *, bool, long, time_t) { return false; }
bool folder_empty(const char *path) { return storage::list_dir(path, first_entry_cb, nullptr) == 0; }

class Browser : public Screen {
public:
    Browser()
    {
        mplayer::player().ui_open(true);
        places_[0] = {"microSD card", "/sd", IconId::Sdcard, 0, 0, false};
        places_[1] = {"Internal storage", "/data", IconId::Settings, 0, 0, false};
        go_places();
    }
    ~Browser() override
    {
        mplayer::player().ui_open(false);
        mplayer::player().leave();
    }

    const char *title() const override { return title_; }
    bool animating() const override { return moving_; }
    void enter() override { invalidate(); }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const bool first = e.flags & KF_DOWN;
        const Nav n = nav_rep(e);
        if (confirm_) {  // modal question: only ENTER / ESC count
            if (n == Nav::Ok) { confirm_ = false; do_delete(); }
            else if (n == Nav::Back) { confirm_ = false; invalidate(); }
            else if (first || (e.flags & KF_REPEAT)) return true;
            return n != Nav::None || first;
        }
        const int step_n = (e.mods & (MOD_SHIFT | MOD_FN)) ? 4 : 1;
        switch (n) {
            case Nav::Up: step(-step_n); return true;
            case Nav::Down: step(step_n); return true;
            case Nav::Ok: open_selected(); return true;
            case Nav::Back: up(); return true;
            case Nav::Left:
            case Nav::Right: return true;
            default: break;
        }
        if (!first) return (e.flags & KF_REPEAT) != 0;
        if (e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN)) return false;
        if (mode_ != Mode::Ready) return false;
        switch (e.ch) {
            case 'd': case 'D': ask_delete(); return true;
            case 'r': case 'R': ask_rename(); return true;
            case 'm': case 'M': ask_mkdir(); return true;
            default: return false;
        }
    }

    void update(uint32_t dt) override
    {
        if (mode_ == Mode::Places && space_wait_ > 0) {
            if (--space_wait_ == 0) { read_space(); invalidate(); }
        }
        if (mode_ == Mode::Reading) {
            if (settle_ > 0) { settle_--; invalidate(); }
            else { do_scan(); invalidate(); }
        }
        const bool m = scr_.step(dt);
        if (m || moving_) invalidate();
        moving_ = m;
        const uint32_t t0 = now_ms_;
        now_ms_ += dt;
        if (mode_ == Mode::Reading && now_ms_ / 60 != t0 / 60) invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        if (mode_ == Mode::Places) { draw_places(c, a); return; }
        const Theme &th = theme();
        if (mode_ == Mode::Reading) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)now_ms_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Reading folder", th.text_dim, Align::Center);
            return;
        }
        if (mode_ == Mode::Unreadable) {
            note(c, a, base_is_sd() && path_is_base() ? "Card cannot be read" : "Folder cannot be read", "ESC to go back");
            return;
        }
        if (dir_->n == 0) {
            note(c, a, "This folder is empty", "Press m to make a new folder");
            static const KeyHint h[] = {{"m", "new"}, {"ESC", "back"}};
            draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 2);
            return;
        }

        const int hints_y = a.y + a.h - kKeyHintH - 1;
        vh_ = ((a.h - kDetailH - kKeyHintH - 5 - 2) / kPitch) * kPitch + 2;  // whole rows only
        const int top = a.y;
        c.pushClip({a.x, (int16_t)top, a.w, (int16_t)vh_});
        const int scr = (int)(scr_.value + (scr_.value >= 0 ? 0.5f : -0.5f));
        const int x0 = a.x + 4, w = a.w - 12;
        for (int i = 0; i < dir_->n; i++) {
            const int y = top + 2 + i * kPitch - scr;
            if (y + kRowH < top || y > top + vh_) continue;
            const bool sel = i == sel_;
            const Color fill = sel ? th.accent : th.surface;
            const Color ink = sel ? th.on_accent : th.text;
            const Color dim = sel ? th.on_accent : th.text_dim;
            c.fillRoundRect(x0, y, w, kRowH, th.radius, fill);
            const bool isd = dir_->is_dir(i);
            const char *nm = dir_->name(i);
            const Kind k = isd ? Kind::Folder : kind_of(nm);
            const IconId ic = isd ? IconId::Files : k == Kind::Audio ? IconId::Music : k == Kind::Text ? IconId::Notes : IconId::Info;
            const Color icol = sel ? th.on_accent : isd ? th.warn : k == Kind::Audio ? th.accent2 : k == Kind::Text ? th.ok : th.text_dim;
            icon(c, ic, (float)(x0 + 12), (float)(y + kRowH / 2), 14, icol, 0, fill);
            const int tx = x0 + 24;
            int tw = w - 24 - 6;
            if (isd) {
                draw_chevron(c, (float)(x0 + w - 8), (float)(y + kRowH / 2), 3.5f, dim, 0, 1.8f);
                tw -= 10;
            } else {
                char sz[16];
                fmt_size(sz, sizeof sz, dir_->size(i));
                const int sw = Canvas::textWidth(*th.f_small, sz);
                c.text(*th.f_small, x0 + w - 6, y + 2, sz, dim, Align::Right);
                tw -= sw + 8;
            }
            if (sel) draw_marquee(c, *th.f_small, tx, y + 2, tw, nm, ink);  // long names scroll when selected, else fade
            else c.textClip(*th.f_small, tx, y + 2, tw, nm, ink);
        }
        if (dir_->truncated) {
            const int y = top + 2 + dir_->n * kPitch - scr;
            char m[40];
            snprintf(m, sizeof m, "First %d shown", dir_->n);
            c.text(*th.f_small, a.x + a.w / 2, y + 1, m, th.text_dim, Align::Center);
        }
        c.popClip();

        const int total = total_h();
        if (total > vh_) {  // scrollbar
            int bh = vh_ * vh_ / total;
            if (bh < 8) bh = 8;
            const int maxs = total - vh_;
            const int by = top + (vh_ - bh) * (scr < 0 ? 0 : scr > maxs ? maxs : scr) / (maxs ? maxs : 1);
            c.fillRect(a.x + a.w - 3, top, 2, vh_, th.surface2);
            c.fillRect(a.x + a.w - 3, by, 2, bh, th.accent2);
        }

        // details of the selected entry
        {
            char d[96], sz[16], dt[32], ty[24];
            const char *nm = dir_->name(sel_);
            const bool isd = dir_->is_dir(sel_);
            type_label(nm, isd, ty, sizeof ty);
            const bool has_date = fmt_stamp(dt, sizeof dt, dir_->mtime(sel_));
            if (isd) snprintf(d, sizeof d, has_date ? "%s, %s" : "%s", ty, dt);
            else {
                fmt_size(sz, sizeof sz, dir_->size(sel_));
                if (has_date) snprintf(d, sizeof d, "%s, %s, %s", sz, dt, ty);
                else snprintf(d, sizeof d, "%s, %s", sz, ty);
            }
            const int dy = a.y + vh_ + 2;
            c.fillRect(a.x, dy - 1, a.w, kDetailH, th.surface2);
            draw_marquee(c, *th.f_small, a.x + 6, dy, a.w - 12, d, th.text_dim);  // details of the selected file
        }
        static const KeyHint h[] = {{"ENTER", "open"}, {"d", "del"}, {"r", "ren"}, {"m", "new"}};
        draw_key_hints(c, a, hints_y, h, 4);

        if (confirm_) draw_confirm(c, a);
    }

private:
    bool base_is_sd() const { return !strcmp(base_, "/sd"); }
    bool path_is_base() const { return !strcmp(path_, base_); }
    int total_h() const { return (dir_ ? dir_->n : 0) * kPitch + 4 + (dir_ && dir_->truncated ? 16 : 0); }

    // ------------------------------------------------------------ places
    void go_places()
    {
        mode_ = Mode::Places;
        dir_.reset();
        confirm_ = false;
        snprintf(title_, sizeof title_, "Files");
        for (auto &p : places_) p.known = false;
        space_wait_ = 2;  // draw once before asking the card for its free space
        invalidate();
    }

    void read_space()
    {
        for (int i = 0; i < 2; i++) {
            Place &p = places_[i];
            p.known = false;
            if (i == 0 && !storage::sd_ok()) continue;
            if (i == 1 && !storage::data_ok()) continue;
            p.known = storage::space(p.base, &p.free_b, &p.total_b) && p.total_b > 0;
        }
        space_wait_ = -1;
    }

    void open_place(int i)
    {
        if (i == 0 && !storage::sd_ok()) { toast("No microSD card", 1500); return; }
        if (i == 1 && !storage::data_ok()) { toast("Internal storage is not available", 1500); return; }
        base_ = places_[i].base;
        begin_scan(base_, nullptr);
    }

    void draw_places(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const int cw = a.w - 16, ch = 47, x = a.x + 8;
        for (int i = 0; i < 2; i++) {
            const Place &p = places_[i];
            const int y = a.y + 2 + i * (ch + 3);
            const bool sel = i == psel_;
            const bool missing = i == 0 && !storage::sd_ok();
            const Color fill = sel ? th.accent : th.surface;
            const Color ink = sel ? th.on_accent : th.text;
            const Color dim = sel ? th.on_accent : th.text_dim;
            c.fillRect(x, y, cw, ch, fill);
            if (!sel) c.fillRect(x, y, 4, ch, th.accent);
            icon(c, p.icon, (float)(x + 26), (float)(y + ch / 2), 22, missing ? dim : sel ? th.on_accent : th.accent2, 0, fill);
            c.textClip(*th.f_bold, x + 48, y + 4, cw - 56, p.label, ink);
            char s[48];
            if (missing) snprintf(s, sizeof s, "No microSD card");
            else if (space_wait_ >= 0) snprintf(s, sizeof s, "Measuring...");
            else if (!p.known) snprintf(s, sizeof s, "Cannot read the size");
            else {
                char u[16], f[16];
                fmt_size(u, sizeof u, p.total_b - p.free_b);
                fmt_size(f, sizeof f, p.free_b);
                snprintf(s, sizeof s, "%s used, %s free", u, f);
            }
            c.textClip(*th.f_small, x + 48, y + 20, cw - 56, s, missing ? (sel ? th.on_accent : th.warn) : dim);
            if (!missing && space_wait_ < 0 && p.known) {  // usage bar
                const int bx = x + 48, bw = cw - 56, by = y + 36;
                c.fillRect(bx, by, bw, 5, sel ? th.accent2 : th.bg);
                int fw = (int)((uint64_t)bw * (p.total_b - p.free_b) / p.total_b);
                if (fw < 1) fw = 1;
                c.fillRect(bx, by, fw, 5, sel ? th.on_accent : th.accent2);
            }
        }
        static const KeyHint h[] = {{"ENTER", "open"}, {"ESC", "leave"}};
        draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 2);
    }

    // ------------------------------------------------------------ scanning
    void begin_scan(const char *path, const char *select)
    {
        if (path != path_) snprintf(path_, sizeof path_, "%s", path);  // (a rescan passes path_ itself)
        snprintf(sel_name_, sizeof sel_name_, "%s", select ? select : "");
        dir_.reset();
        mode_ = Mode::Reading;
        settle_ = 1;  // draw "Reading folder" once before blocking on the card
        set_title();
        invalidate();
    }

    void do_scan()
    {
        dir_ = Dir::scan(path_);
        if (!dir_ || !dir_->ok) { dir_.reset(); mode_ = Mode::Unreadable; return; }
        mode_ = Mode::Ready;
        sel_ = 0;
        if (sel_name_[0]) {
            const int e = dir_->find(sel_name_);
            if (e >= 0) sel_ = e;
        } else if (hint_idx_ >= 0) {
            sel_ = hint_idx_ < dir_->n ? hint_idx_ : dir_->n - 1;
            if (sel_ < 0) sel_ = 0;
        }
        hint_idx_ = -1;
        sel_name_[0] = 0;
        scr_.snap(0);
        ensure_visible(false);
    }

    void set_title()
    {
        if (path_is_base()) snprintf(title_, sizeof title_, "%s", base_is_sd() ? "microSD" : "Internal");
        else {
            const char *sl = strrchr(path_, '/');
            snprintf(title_, sizeof title_, "%.30s", sl ? sl + 1 : path_);
        }
    }

    // ------------------------------------------------------------ navigation
    void step(int d)
    {
        if (mode_ == Mode::Places) {
            const int t = psel_ + (d > 0 ? 1 : -1);
            if (t < 0 || t > 1) return;
            psel_ = t;
            invalidate();
            return;
        }
        if (mode_ != Mode::Ready || !dir_ || !dir_->n) return;
        int t = sel_ + d;
        if (t < 0) t = 0;
        if (t >= dir_->n) t = dir_->n - 1;
        if (t == sel_) return;
        sel_ = t;
        ensure_visible(true);
        invalidate();
    }

    void ensure_visible(bool animate)
    {
        if (mode_ != Mode::Ready || !dir_ || !dir_->n) { scr_.snap(0); return; }
        const int view = vh_ > 0 ? vh_ : 86;
        const int y = sel_ * kPitch;
        int target = (int)scr_.to;
        if (y < target) target = y;
        const int need = y + kPitch + 4 + ((sel_ == dir_->n - 1 && dir_->truncated) ? 16 : 0);
        if (need > target + view) target = need - view;
        const int maxs = total_h() - view;
        if (target > maxs) target = maxs;
        if (target < 0) target = 0;
        if (animate) scr_.start((float)target, 130, Ease::OutCubic);
        else scr_.snap((float)target);
        moving_ = animate;
    }

    bool entry_path(int i, char *out, size_t cap) const
    {
        const int w = snprintf(out, cap, "%s/%s", path_, dir_->name(i));
        return w > 0 && (size_t)w < cap;
    }

    void open_selected()
    {
        if (mode_ == Mode::Places) { open_place(psel_); return; }
        if (mode_ != Mode::Ready || !dir_ || sel_ < 0 || sel_ >= dir_->n) return;
        const char *nm = dir_->name(sel_);
        char full[kPathCap];
        if (!entry_path(sel_, full, sizeof full) || strlen(full) >= kBrowseCap) { toast("Path too long"); return; }
        if (dir_->is_dir(sel_)) { begin_scan(full, nullptr); return; }
        switch (kind_of(nm)) {
            case Kind::Audio: play(full); break;
            case Kind::Text: {
                Screen *v = make_text_view(full);
                if (!v) toast("Cannot read this file");
                else push(v);
                break;
            }
            default: push(make_info_card(full)); break;
        }
    }

    void play(const char *full)
    {
        sound::MusicInfo mi = sound::music_info();
        const bool same = !strcmp(mi.path, full) && (mi.state == sound::Music::Playing || mi.state == sound::Music::Paused ||
                                                      mi.state == sound::Music::Loading) && mplayer::player().has_track();
        if (!same && !mplayer::play_file(full)) { toast("Cannot play this file"); return; }
        push(mplayer::make_now_playing());
    }

    void up()
    {
        if (mode_ == Mode::Places) { pop(); return; }
        if (path_is_base()) { go_places(); return; }
        char name[260] = "";
        const char *sl = strrchr(path_, '/');
        if (sl) snprintf(name, sizeof name, "%s", sl + 1);
        char parent[kPathCap];
        snprintf(parent, sizeof parent, "%s", path_);
        char *ps = strrchr(parent, '/');
        if (ps) *ps = 0;
        if (strlen(parent) < strlen(base_)) snprintf(parent, sizeof parent, "%s", base_);
        begin_scan(parent, name);
    }

    // ------------------------------------------------------------ actions (always behind a question)
    void ask_delete()
    {
        if (mode_ != Mode::Ready || !dir_ || !dir_->n) return;
        char full[kPathCap];
        if (!entry_path(sel_, full, sizeof full)) { toast("Path too long"); return; }
        if (music_uses(full)) { toast("Playing: stop it first", 2200); return; }
        if (dir_->is_dir(sel_) && !folder_empty(full)) { toast("Folder is not empty", 2000); return; }
        snprintf(cname_, sizeof cname_, "%s", dir_->name(sel_));
        confirm_ = true;
        invalidate();
    }

    void do_delete()
    {
        const int e = dir_ ? dir_->find(cname_) : -1;
        if (e < 0) { toast("It is gone"); begin_scan(path_, nullptr); return; }
        char full[kPathCap];
        if (!entry_path(e, full, sizeof full) || music_uses(full)) { toast("Cannot delete this"); return; }
        bool ok;
        if (dir_->is_dir(e)) ok = folder_empty(full) && storage::remove_dir(full);  // never a folder with something in it
        else ok = storage::remove(full);
        toast(ok ? "Deleted" : "Could not delete", 1400);
        hint_idx_ = e;
        begin_scan(path_, nullptr);
    }

    void ask_rename()
    {
        if (mode_ != Mode::Ready || !dir_ || !dir_->n) return;
        char full[kPathCap];
        if (!entry_path(sel_, full, sizeof full)) { toast("Path too long"); return; }
        if (music_uses(full)) { toast("Playing: stop it first", 2200); return; }
        snprintf(cname_, sizeof cname_, "%s", dir_->name(sel_));
        // the text field edits plain ASCII up to 127 characters: anything else starts from an empty field
        bool plain = strlen(cname_) <= 127;
        for (const char *p = cname_; *p; p++)
            if ((unsigned char)*p < 32 || (unsigned char)*p > 126) plain = false;
        push(new TextInputScreen(dir_->is_dir(sel_) ? "Rename folder" : "Rename file", plain ? cname_ : "", 127,
                                 [](void *ctx, const char *t) { ((Browser *)ctx)->rename_done(t); }, nullptr, this, false,
                                 "New name"));
    }

    void rename_done(const char *typed)
    {
        char nn[128];
        if (const char *why = check_name(typed, nn, sizeof nn)) { toast(why, 2200); return; }
        if (!strcmp(nn, cname_)) { toast("Name unchanged", 1200); return; }
        char from[kPathCap], to[kPathCap];
        if (snprintf(from, sizeof from, "%s/%s", path_, cname_) >= (int)sizeof from ||
            snprintf(to, sizeof to, "%s/%s", path_, nn) >= (int)sizeof to) { toast("Path too long"); return; }
        if (!storage::exists(from)) { toast("It is gone"); begin_scan(path_, nullptr); return; }
        if (music_uses(from)) { toast("Playing: stop it first", 2200); return; }
        bool ok;
        if (ci_eq(cname_, nn)) {  // only the letter case changes: FAT sees the same name, so go through a temp name
            char tmp[kPathCap];
            snprintf(tmp, sizeof tmp, "%s/%s.jxren", path_, cname_);
            ok = !storage::exists(tmp) && storage::rename(from, tmp);
            if (ok && !storage::rename(tmp, to)) { storage::rename(tmp, from); ok = false; }
        } else {
            if (storage::exists(to)) { toast("That name already exists", 2000); return; }
            ok = storage::rename(from, to);
        }
        toast(ok ? "Renamed" : "Could not rename", 1400);
        begin_scan(path_, ok ? nn : cname_);
    }

    void ask_mkdir()
    {
        if (mode_ != Mode::Ready) return;
        push(new TextInputScreen("New folder", "", 127,
                                 [](void *ctx, const char *t) { ((Browser *)ctx)->mkdir_done(t); }, nullptr, this, false,
                                 "Folder name"));
    }

    void mkdir_done(const char *typed)
    {
        char nn[128];
        if (const char *why = check_name(typed, nn, sizeof nn)) { toast(why, 2200); return; }
        char full[kPathCap];
        if (snprintf(full, sizeof full, "%s/%s", path_, nn) >= (int)sizeof full || strlen(full) >= kBrowseCap) {
            toast("Path too long");
            return;
        }
        if (storage::exists(full)) { toast("That name already exists", 2000); return; }
        const bool ok = storage::ensure_dir(full);
        toast(ok ? "Folder created" : "Could not create the folder", 1400);
        begin_scan(path_, ok ? nn : nullptr);
    }

    // ------------------------------------------------------------ drawing
    void note(Canvas &c, Rect a, const char *head, const char *sub)
    {
        const Theme &th = theme();
        const int cw = 200, ch = 70, cx = a.x + (a.w - cw) / 2, cy = a.y + 14;
        c.fillRect(cx, cy, cw, ch, th.surface);
        c.fillRect(cx, cy, 4, ch, th.accent);
        icon(c, IconId::Files, (float)(a.x + a.w / 2), (float)(cy + 20), 24, th.warn, 0, th.surface);
        c.text(*th.f_small, a.x + a.w / 2, cy + 38, head, th.text, Align::Center);
        c.text(*th.f_small, a.x + a.w / 2, cy + 52, sub, th.text_dim, Align::Center);
        static const KeyHint h[] = {{"ESC", "back"}};
        if (mode_ == Mode::Unreadable) draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 1);
    }

    void draw_confirm(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        c.darken(a, 150);
        const int bw = 214, bh = 62, bx = a.x + (a.w - bw) / 2, by = a.y + (a.h - bh) / 2 - 4;
        c.fillRect(bx, by, bw, bh, th.surface);
        c.rect(bx, by, bw, bh, th.danger, 2);
        char q[300];
        snprintf(q, sizeof q, "Delete %s?", cname_);
        draw_marquee(c, *th.f_bold, bx + 10, by + 8, bw - 20, q, th.text);
        c.text(*th.f_small, bx + 10, by + 28, dir_ && dir_->find(cname_) >= 0 && dir_->is_dir(dir_->find(cname_))
                                                  ? "The empty folder will be removed" : "This cannot be undone", th.text_dim);
        static const KeyHint h[] = {{"ENTER", "yes"}, {"ESC", "no"}};
        draw_key_hints(c, Rect{(int16_t)bx, (int16_t)by, (int16_t)bw, (int16_t)bh}, by + bh - kKeyHintH - 5, h, 2);
    }

    // ------------------------------------------------------------ state
    std::unique_ptr<Dir> dir_;
    Place places_[2];
    const char *base_ = "/sd";
    char path_[kPathCap] = {}, title_[32] = {}, sel_name_[260] = {}, cname_[260] = {};
    Mode mode_ = Mode::Places;
    int sel_ = 0, psel_ = 0, vh_ = 86, settle_ = 0, space_wait_ = 0, hint_idx_ = -1;
    bool moving_ = false, confirm_ = false;
    Tween scr_;
    uint32_t now_ms_ = 0;
};

}  // namespace
}  // namespace studio::files

namespace studio {
jx::ui::Screen *make_files() { return new files::Browser(); }
}  // namespace studio
