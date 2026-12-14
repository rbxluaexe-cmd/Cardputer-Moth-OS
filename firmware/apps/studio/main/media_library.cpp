// STUDIO Media: the library (browse the microSD card) + the app entry points.
#include <stdio.h>
#include <string.h>
#include "jx_widgets.h"
#include "media_app.h"
#include "media_player.h"
#include "media_ui.h"

namespace studio {

void media_service(uint32_t dt_ms)
{
    mplayer::Player &p = mplayer::player();
    if (p.has_track()) p.tick(dt_ms);
}

void media_subtitle(char *out, size_t cap)
{
    mplayer::Player &p = mplayer::player();
    switch (p.disp()) {
        case mplayer::Disp::Playing:
        case mplayer::Disp::Loading: snprintf(out, cap, "Playing: %s", p.title()); break;
        case mplayer::Disp::Paused: snprintf(out, cap, "Paused: %s", p.title()); break;
        default: snprintf(out, cap, "MP3 + WAV player"); break;
    }
}

}  // namespace studio

namespace studio::mplayer {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kRowH = 20, kPitch = 22, kStripH = 26, kNoteH = 16;
constexpr size_t kBrowseCap = sizeof(Dir::path) - 2;

enum class St : uint8_t { Reading, NoCard, Unreadable, Ready };

class Library : public Screen {
public:
    Library()
    {
        player().ui_open(true);
        const char *start = storage::exists("/sd/music") ? "/sd/music" : "/sd";
        snprintf(start_, sizeof start_, "%s", start);
        Player &P = player();
        if (P.has_track() && P.dir() && !strncmp(P.dir()->path, "/sd", 3)) {
            snprintf(path_, sizeof path_, "%s", P.dir()->path);  // music is playing: open on its folder
            dir_ = P.dir();
            sel_name_[0] = 0;
            if (P.cur_entry() >= 0) snprintf(sel_name_, sizeof sel_name_, "%s", dir_->name(P.cur_entry()));
        } else {
            snprintf(path_, sizeof path_, "%s", start_);
        }
        if (!storage::sd_ok()) st_ = St::NoCard;
        else if (dir_) st_ = St::Ready;
        else st_ = St::Reading;
        after_dir();
        scr_.snap(0);
        ensure_visible(false);
    }
    ~Library() override
    {
        player().ui_open(false);
        player().leave();
    }

    const char *title() const override { return title_; }
    bool animating() const override { return moving_; }

    void enter() override
    {
        // coming back from the now-playing screen: put the cursor on the track that plays
        Player &P = player();
        if (st_ == St::Ready && P.has_track() && P.dir() == dir_ && P.cur_entry() >= 0) {
            int r = row_of_entry(P.cur_entry());
            if (r >= 0 && r != sel_) { sel_ = r; ensure_visible(false); }
        }
        invalidate();
    }

    bool key(const KeyEvent &e) override
    {
        Player &P = player();
        if (e.key == K_G0) return false;
        const bool first = e.flags & KF_DOWN;
        Nav n = nav_rep(e);
        switch (n) {
            case Nav::Up: step(-1, (e.mods & MOD_SHIFT) ? 4 : 1); return true;
            case Nav::Down: step(1, (e.mods & MOD_SHIFT) ? 4 : 1); return true;
            case Nav::Ok: open_selected(); return true;
            case Nav::Back: up(); return true;
            case Nav::Right:
            case Nav::Tab:
                if (P.has_track()) push(make_now_playing());
                return true;
            case Nav::Left: return true;
            default: break;
        }
        if (!first) return (e.flags & KF_REPEAT) != 0;
        if (e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN)) return false;
        if (e.ch == 's' || e.ch == 'S') {
            P.toggle_shuffle();
            toast(P.shuffle() ? "Shuffle on" : "Shuffle off", 900);
            return true;
        }
        if (e.ch == 'r' || e.ch == 'R') {
            P.cycle_repeat();
            toast(P.repeat() == Repeat::All ? "Repeat all" : P.repeat() == Repeat::One ? "Repeat one" : "Repeat off", 900);
            return true;
        }
        if (!P.has_track()) return false;
        switch (e.ch) {
            case ' ': P.toggle(); break;
            case 'n': case 'N': P.next(); break;
            case 'p': case 'P': P.prev(); break;
            default: return false;
        }
        invalidate();
        return true;
    }

    void update(uint32_t dt) override
    {
        if (st_ == St::Reading) {
            if (settle_ > 0) { settle_--; invalidate(); }
            else { do_scan(); invalidate(); }
        }
        bool m = scr_.step(dt);
        if (m || moving_) invalidate();
        moving_ = m;
        Player &P = player();
        if (P.tick(dt)) invalidate();
        const uint32_t t0 = now_ms_;
        now_ms_ += dt;
        if (P.has_track() && (P.disp() == Disp::Playing || P.disp() == Disp::Loading) &&
            now_ms_ / 90 != t0 / 90)
            invalidate();
        if (st_ == St::Reading && now_ms_ / 60 != t0 / 60) invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        Player &P = player();
        const bool strip = P.has_track() && st_ == St::Ready;
        const int hints_y = a.y + a.h - kKeyHintH - 1;

        if (st_ == St::NoCard) { card(c, a, "No microSD card", "Put a card with music in the slot"); return; }
        if (st_ == St::Reading) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)now_ms_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Reading card", th.text_dim, Align::Center);
            return;
        }
        if (st_ == St::Unreadable) {
            card(c, a, path_is_start() ? "Card cannot be read" : "Folder cannot be read", "ESC to go back");
            return;
        }
        if (dir_->n == 0 && !has_resume_) {
            const bool tipped = path_is_start() && !strcmp(start_, "/sd");
            card(c, a, tipped ? "No music found" : "No music here", "Put .mp3 or .wav files on the card", !tipped);
            if (tipped) tip(c, a, hints_y);
            return;
        }

        const int strip_h = strip ? kStripH : 0;
        vh_ = a.h - strip_h - (strip ? 0 : kKeyHintH + 2);
        if (vh_ < 20) vh_ = 20;
        if (strip) vh_ = ((vh_ - 2) / kPitch) * kPitch + 2;  // whole rows above the strip, no sliver of a fifth
        const int top = a.y;

        c.pushClip({a.x, (int16_t)top, a.w, (int16_t)vh_});
        const int scr = (int)(scr_.value + (scr_.value >= 0 ? 0.5f : -0.5f));
        const int x0 = a.x + 4, w = a.w - 12;
        const bool cur_dir = P.has_track() && P.dir() == dir_;
        for (int i = 0; i < nrows_; i++) {
            int y = top + 2 + i * kPitch - scr;
            if (y + kRowH < top || y > top + vh_) continue;
            const bool sel = i == sel_;
            Color fill = sel ? th.accent : th.surface;
            Color ink = sel ? th.on_accent : th.text;
            Color dim = sel ? th.on_accent : th.text_dim;
            c.fillRoundRect(x0, y, w, kRowH, th.radius, fill);
            const int ic = x0 + 13, ty = y + 0;
            int tx = x0 + 26, tw = w - 26 - 8;
            if (is_resume_row(i)) {
                char t[16];
                fmt_time(t, sizeof t, P.resume_pos_ms());
                int rw = Canvas::textWidth(*th.f_small, t);
                draw_play_glyph(c, (float)ic, (float)(y + kRowH / 2), 5, sel ? th.on_accent : th.accent2);
                c.text(*th.f_small, x0 + w - 8, y + 3, t, dim, Align::Right);
                int lw = c.text(*th.f_small, tx, y + 3, "RESUME", sel ? th.on_accent : th.accent2);
                if (sel) draw_marquee(c, *th.f_small, tx + lw + 6, y + 3, tw - lw - 6 - rw - 6, P.resume_title(), ink);
                else c.textClip(*th.f_small, tx + lw + 6, y + 3, tw - lw - 6 - rw - 6, P.resume_title(), ink);
                continue;
            }
            const int e = i - roff_;
            const bool is_dir = dir_->is_dir(e);
            const bool playing_row = cur_dir && P.cur_entry() == e;
            if (is_dir) {
                icon(c, IconId::Files, (float)ic, (float)(y + kRowH / 2), 14, sel ? th.on_accent : th.warn, 0, fill);
                draw_chevron(c, (float)(x0 + w - 9), (float)(y + kRowH / 2), 3.5f, dim, 0, 1.8f);
                tw -= 14;
            } else {
                icon(c, IconId::Music, (float)ic, (float)(y + kRowH / 2), 14, sel ? th.on_accent : th.accent2, 0, fill);
            }
            if (playing_row) {
                const bool live = P.disp() == Disp::Playing || P.disp() == Disp::Loading;
                draw_eq(c, x0 + w - 18, y + 4, 12, 12, now_ms_, live, sel ? th.on_accent : th.accent2);
                tw -= 18;
            }
            char nm[260];
            if (is_dir) snprintf(nm, sizeof nm, "%s", dir_->name(e));
            else strip_ext(dir_->name(e), nm, sizeof nm);
            if (sel) draw_marquee(c, *th.f_small, tx, ty + 3, tw, nm, ink);  // long names scroll when selected, else fade
            else c.textClip(*th.f_small, tx, ty + 3, tw, nm, ink);
            (void)dim;
        }
        if (dir_->truncated) {
            int y = top + 2 + nrows_ * kPitch - scr;
            char m[40];
            snprintf(m, sizeof m, "First %d shown", dir_->n);
            c.text(*th.f_small, a.x + a.w / 2, y + 1, m, th.text_dim, Align::Center);
        }
        c.popClip();

        // scrollbar
        const int total = total_h();
        if (total > vh_) {
            int th_ = vh_ * vh_ / total;
            if (th_ < 8) th_ = 8;
            int maxs = total - vh_;
            int ty = top + (vh_ - th_) * (scr < 0 ? 0 : scr > maxs ? maxs : scr) / (maxs ? maxs : 1);
            c.fillRect(a.x + a.w - 3, top, 2, vh_, th.surface2);
            c.fillRect(a.x + a.w - 3, ty, 2, th_, th.accent2);
        }

        if (strip) draw_strip(c, a, a.y + a.h - kStripH);
        else if (path_is_start() && !strcmp(start_, "/sd")) tip(c, a, hints_y);
        else {
            static const KeyHint h1[] = {{"ENTER", "open"}, {"ESC", "back"}};
            static const KeyHint h2[] = {{"ENTER", "resume"}, {"ESC", "back"}};
            draw_key_hints(c, a, hints_y, is_resume_row(sel_) ? h2 : h1, 2);
        }
    }

private:
    // ------------------------------------------------------------ data
    bool path_is_start() const { return !strcmp(path_, start_); }
    bool is_resume_row(int i) const { return has_resume_ && i == 0; }
    int row_of_entry(int e) const { return e + roff_; }
    int total_h() const { return nrows_ * kPitch + 4 + (dir_ && dir_->truncated ? kNoteH : 0); }

    void after_dir()
    {
        Player &P = player();
        has_resume_ = st_ == St::Ready && dir_ && path_is_start() && !P.has_track() && P.resume_available();
        roff_ = has_resume_ ? 1 : 0;
        nrows_ = (st_ == St::Ready && dir_ ? dir_->n : 0) + roff_;
        // title in the status bar
        if (path_is_start()) snprintf(title_, sizeof title_, "Media");
        else {
            const char *sl = strrchr(path_, '/');
            snprintf(title_, sizeof title_, "%.30s", sl ? sl + 1 : path_);
        }
        // selection: the remembered name, else the resume row / first entry
        sel_ = 0;
        if (st_ == St::Ready && dir_ && sel_name_[0]) {
            int e = dir_->find(sel_name_);
            if (e >= 0) sel_ = e + roff_;
        }
        sel_name_[0] = 0;
        if (nrows_ && sel_ >= nrows_) sel_ = nrows_ - 1;
    }

    void begin_scan(const char *path, const char *select)
    {
        snprintf(path_, sizeof path_, "%s", path);
        snprintf(sel_name_, sizeof sel_name_, "%s", select ? select : "");
        Player &P = player();
        dir_.reset();
        if (!storage::sd_ok()) { st_ = St::NoCard; after_dir(); return; }
        if (P.has_track() && P.dir() && !strcmp(P.dir()->path, path)) {  // already in memory
            dir_ = P.dir();
            st_ = St::Ready;
            after_dir();
            scr_.snap(0);
            ensure_visible(false);
            return;
        }
        st_ = St::Reading;
        settle_ = 1;  // draw "Reading card" once before blocking on the card
        nrows_ = 0;
        after_dir();
    }

    void do_scan()
    {
        dir_ = Dir::scan(path_);
        if (!dir_ || !dir_->ok) { dir_.reset(); st_ = St::Unreadable; nrows_ = 0; return; }
        st_ = St::Ready;
        char keep[260];
        snprintf(keep, sizeof keep, "%s", sel_name_);
        after_dir_keep(keep);
        scr_.snap(0);
        ensure_visible(false);
    }

    void after_dir_keep(const char *keep)
    {
        snprintf(sel_name_, sizeof sel_name_, "%s", keep);
        after_dir();
    }

    void step(int dir, int n)
    {
        if (!nrows_) return;
        int t = sel_ + dir * n;
        if (t < 0) t = 0;
        if (t >= nrows_) t = nrows_ - 1;
        if (t == sel_) return;
        sel_ = t;
        ensure_visible(true);
        invalidate();
    }

    void ensure_visible(bool animate)
    {
        if (st_ != St::Ready || !nrows_) { scr_.snap(0); return; }
        const int view = vh_ > 0 ? vh_ : 80;
        int y = sel_ * kPitch, target = (int)scr_.to;
        if (y < target) target = y;
        int need = y + kPitch + 4 + ((sel_ == nrows_ - 1 && dir_ && dir_->truncated) ? kNoteH : 0);
        if (need > target + view) target = need - view;
        int maxs = total_h() - view;
        if (target > maxs) target = maxs;
        if (target < 0) target = 0;
        if (animate) scr_.start((float)target, 130, Ease::OutCubic);
        else scr_.snap((float)target);
        moving_ = animate;
    }

    // ------------------------------------------------------------ actions
    void open_selected()
    {
        Player &P = player();
        if (st_ != St::Ready || sel_ < 0 || sel_ >= nrows_) return;
        if (is_resume_row(sel_)) {
            if (P.resume_saved()) {
                dir_ = P.dir();
                snprintf(path_, sizeof path_, "%s", dir_->path);
                st_ = St::Ready;
                sel_name_[0] = 0;
                if (P.cur_entry() >= 0) snprintf(sel_name_, sizeof sel_name_, "%s", dir_->name(P.cur_entry()));
                after_dir();
                ensure_visible(false);
                push(make_now_playing());
            } else {
                toast("That track is gone");
                after_dir();
            }
            return;
        }
        const int e = sel_ - roff_;
        if (dir_->is_dir(e)) {
            char np[sizeof path_];
            int w = snprintf(np, sizeof np, "%s/%s", path_, dir_->name(e));
            if (w <= 0 || (size_t)w >= kBrowseCap) { toast("Folder path too long"); return; }
            begin_scan(np, nullptr);
            invalidate();
            return;
        }
        if (P.has_track() && P.dir() == dir_ && P.cur_entry() == e) {
            push(make_now_playing());  // already the current track: just show it
            return;
        }
        P.play_entry(dir_, e);
        push(make_now_playing());
    }

    void up()
    {
        if (path_is_start() || st_ == St::NoCard) { pop(); return; }
        char name[260] = "";
        const char *sl = strrchr(path_, '/');
        if (sl) snprintf(name, sizeof name, "%s", sl + 1);
        char parent[sizeof path_];
        snprintf(parent, sizeof parent, "%s", path_);
        char *ps = strrchr(parent, '/');
        if (ps) *ps = 0;
        if (strlen(parent) < strlen(start_) || strncmp(parent, start_, strlen(start_))) {
            snprintf(parent, sizeof parent, "%s", start_);
            name[0] = 0;
        }
        begin_scan(parent, name);
        invalidate();
    }

    // ------------------------------------------------------------ drawing
    void card(Canvas &c, Rect a, const char *head, const char *sub, bool hint = true)
    {
        const Theme &th = theme();
        int cw = 200, ch = 86, cx = a.x + (a.w - cw) / 2, cy = a.y + 12;
        c.fillRect(cx, cy, cw, ch, th.surface);
        c.fillRect(cx, cy, 4, ch, th.accent);
        icon(c, IconId::Music, (float)(a.x + a.w / 2), (float)(cy + 24), 28, th.accent2, 0, th.surface);
        c.text(*th.f_small, a.x + a.w / 2, cy + 44, head, th.text, Align::Center);
        c.text(*th.f_small, a.x + a.w / 2, cy + 62, sub, th.text_dim, Align::Center);
        static const KeyHint h[] = {{"ESC", "back"}};
        if (hint) draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 1);
    }

    void tip(Canvas &c, Rect a, int y)
    {
        const Theme &th = theme();
        c.text(*th.f_small, a.x + a.w / 2, y, "Tip: keep music in a folder named music", th.text_dim, Align::Center);
    }

    void draw_strip(Canvas &c, Rect a, int y)
    {
        const Theme &th = theme();
        Player &P = player();
        const Disp d = P.disp();
        c.fillRect(a.x, y, a.w, kStripH, th.surface2);
        // progress line along the top
        const uint32_t len = P.len_ms();
        int fw = len ? (int)((uint64_t)a.w * P.pos_ms() / len) : 0;
        if (fw > a.w) fw = a.w;
        c.fillRect(a.x, y, a.w, 2, th.bg2);
        if (fw > 0) c.fillRect(a.x, y, fw, 2, th.accent);
        const bool live = d == Disp::Playing || d == Disp::Loading;
        if (d == Disp::Error) {
            c.fillRect(a.x + 6, y + 8, 12, 12, th.danger);
        } else if (d == Disp::Paused || d == Disp::Stopped || d == Disp::Finished) {
            draw_pause_glyph(c, (float)a.x + 12, (float)y + 15, 5, th.text_dim);
        } else {
            draw_eq(c, a.x + 6, y + 8, 14, 13, now_ms_, live, th.accent2);
        }
        char tm[48], t1[16], t2[16];
        fmt_time(t1, sizeof t1, P.pos_ms());
        if (len) fmt_time(t2, sizeof t2, len);
        else snprintf(t2, sizeof t2, "--:--");
        snprintf(tm, sizeof tm, "%s / %s", t1, t2);
        int tw = Canvas::textWidth(*th.f_small, tm);
        const char *shown = d == Disp::Error ? "Cannot play this file" : P.title();
        draw_marquee(c, *th.f_small, a.x + 26, y + 6, a.w - 26 - tw - 14, shown, d == Disp::Error ? th.danger : th.text);
        c.text(*th.f_small, a.x + a.w - 6, y + 6, tm, th.text_dim, Align::Right);
    }

    // ------------------------------------------------------------ state
    std::shared_ptr<Dir> dir_;
    char start_[16] = {}, path_[sizeof(Dir::path)] = {}, title_[32] = {}, sel_name_[260] = {};
    St st_ = St::Reading;
    int sel_ = 0, nrows_ = 0, roff_ = 0, vh_ = 80, settle_ = 0;
    bool has_resume_ = false, moving_ = false;
    Tween scr_;
    uint32_t now_ms_ = 0;
};

}  // namespace

Screen *make_library() { return new Library(); }

}  // namespace studio::mplayer

namespace studio {
jx::ui::Screen *make_media() { return mplayer::make_library(); }
}  // namespace studio
