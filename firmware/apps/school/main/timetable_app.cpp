// Timetable app: the day list, the week grid, the welcome page and the home-carousel subtitle.
// Data and file format: timetable_store.*   Editing screens: timetable_edit.cpp
//
// Keys (Day and Week views):
//   , /   (Left Right)   previous / next day (Day view) or column (Week view)
//   ; .   (Up Down)      previous / next period
//   Enter                choose the subject for the selected period (R in the picker sets a room for this lesson)
//   Tab                  Day <-> Week view
//   T                    jump to today
//   O                    options: bell times, subjects, Saturday lessons, clear timetable
//   ` or Backspace       back (Week -> Day -> leave)
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "jx_core.h"
#include "jx_widgets.h"
#include "school_apps.h"
#include "timetable_store.h"
#include "timetable_ui.h"

namespace school {
using namespace jx;
using namespace jx::ui;
using namespace ttui;
namespace T = tt;

namespace {

int s_alive = 0;  // main screens alive: the home subtitle then trusts the RAM copy and never re-reads the file

inline int iround(float v) { return (int)lroundf(v); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Clk {
    bool valid;
    int day;  // 0 = Monday .. 6 = Sunday
    int sec;  // seconds since midnight
};
Clk read_clock()
{
    Clk k;
    k.valid = clock::valid();
    struct tm t = clock::local();
    k.day = (t.tm_wday + 6) % 7;
    k.sec = t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
    return k;
}

// Cuts at a UTF-8 boundary so the result fits cap bytes (with the terminator).
void fit_bytes(char *out, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, src, n);
    out[n] = 0;
}

const T::Subject *subject_of(const T::Data &d, int day, int period)
{
    int id = d.lessons[day][period].subject;
    if (id == T::kNone || id >= T::kMaxSubjects || !d.subjects[id].used) return nullptr;
    return &d.subjects[id];
}

int mins_ceil(int secs) { return (secs + 59) / 60; }

// "room 12" for numbers, the plain text for names like "Lab 2"
void room_phrase(const char *room, char *out, size_t cap)
{
    if (!room[0]) out[0] = 0;
    else if (room[0] >= '0' && room[0] <= '9') snprintf(out, cap, "room %s", room);
    else snprintf(out, cap, "%s", room);
}

// ------------------------------------------------------------------------------------------ main screen
class TimetableScreen : public Screen {
public:
    TimetableScreen()
    {
        s_alive++;
        T::Data &d = T::data();
        mode_ = T::exists() ? Mode::Day : Mode::Welcome;
        go_today(false);
        (void)d;
        rev_ = T::revision();
        last_t_ = clock::now();
        slide_.snap(0);
        rc_.snap((float)per_);
        wc_.snap((float)day_);
        wp_.snap((float)per_);
        notice_ = T::take_damage_notice();
    }
    ~TimetableScreen() override { s_alive--; }

    const char *title() const override { return "Timetable"; }
    bool animating() const override { return anim_; }

    void enter() override
    {
        if (notice_) {
            notice_ = false;
            toast("Damaged timetable file set aside");
        }
        sync();
        invalidate();
    }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        const bool plain = !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT));
        if (plain && e.key == 'o' && e.down()) {
            if (mode_ == Mode::Welcome) begin(false);
            open_setup();
            return true;
        }
        Nav n = nav_rep(e);
        if (mode_ == Mode::Welcome) {
            if (n == Nav::Ok) begin(true);
            else if (n == Nav::Back) pop();
            return true;
        }
        T::Data &d = T::data();
        const int days = T::school_days(d);
        switch (n) {
            case Nav::Left: step_day(-1); return true;
            case Nav::Right: step_day(1); return true;
            case Nav::Up:
                if (per_ > 0) { per_--; moved(); }
                return true;
            case Nav::Down:
                if (per_ + 1 < d.nperiods) { per_++; moved(); }
                return true;
            case Nav::Tab:
                mode_ = mode_ == Mode::Day ? Mode::Week : Mode::Day;
                wc_.snap((float)day_);
                wp_.snap((float)per_);
                invalidate();
                return true;
            case Nav::Ok:
                open_picker(day_ < days ? day_ : 0, per_);
                return true;
            case Nav::Back:
                if (mode_ == Mode::Week) {
                    mode_ = Mode::Day;
                    invalidate();
                } else {
                    pop();
                }
                return true;
            default: break;
        }
        if (plain && e.down() && e.key == 't') {
            int before = day_;
            go_today(true);
            if (before != day_) slide(day_ > before ? 1 : -1);
            return true;
        }
        return false;
    }

    void update(uint32_t dt) override
    {
        bool m = slide_.step(dt);
        m |= rc_.step(dt);
        m |= wc_.step(dt);
        m |= wp_.step(dt);
        if (m || anim_) invalidate();
        anim_ = m;
        if (mode_ != Mode::Welcome && !T::exists()) {  // "Clear timetable" was used
            mode_ = Mode::Welcome;
            invalidate();
        }
        if (rev_ != T::revision()) {
            rev_ = T::revision();
            sync();
            invalidate();
        }
        time_t t = clock::now();
        if (t != last_t_) {  // once a second: progress bars and countdowns
            last_t_ = t;
            if (clock::valid()) invalidate();
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        if (mode_ == Mode::Welcome) draw_welcome(c, a);
        else if (mode_ == Mode::Week) draw_week(c, a);
        else draw_day(c, a);
    }

private:
    enum class Mode : uint8_t { Day, Week, Welcome };

    // ---- state ----
    void go_today(bool animate_cursor)
    {
        T::Data &d = T::data();
        Clk k = read_clock();
        day_ = (k.valid && k.day < T::school_days(d)) ? k.day : 0;
        per_ = 0;
        top_ = 0;
        if (k.valid && k.day == day_) {
            T::NowInfo ni = T::now_info(d, day_, k.sec);
            if (ni.cur >= 0) per_ = ni.cur;
            else if (ni.next >= 0) per_ = ni.next;
            else if (ni.first >= 0) per_ = ni.first;
        }
        if (per_ >= d.nperiods) per_ = 0;
        fix_scroll();
        if (animate_cursor) {
            rc_.start((float)per_, 150, theme().ease_pop);
            wc_.start((float)day_, 150, theme().ease_pop);
            wp_.start((float)per_, 150, theme().ease_pop);
            anim_ = true;
        } else {
            rc_.snap((float)per_);
            wc_.snap((float)day_);
            wp_.snap((float)per_);
        }
        invalidate();
    }
    void sync()  // the data changed under us (edit, clear, PC app): keep the cursor valid
    {
        T::Data &d = T::data();
        if (day_ >= T::school_days(d)) day_ = 0;
        if (per_ >= d.nperiods) per_ = d.nperiods - 1;
        if (per_ < 0) per_ = 0;
        fix_scroll();
        rc_.snap((float)per_);
        wc_.snap((float)day_);
        wp_.snap((float)per_);
    }
    void begin(bool open_picker_now)
    {
        if (!T::save()) toast("Could not save: storage problem");
        mode_ = Mode::Day;
        day_ = 0;
        per_ = 0;
        top_ = 0;
        sync();
        invalidate();
        if (open_picker_now) open_picker(0, 0);
    }
    void slide(int dir)
    {
        slide_.snap(dir * 28.0f);
        slide_.start(0, 190, Ease::OutCubic);
        anim_ = true;
        invalidate();
    }
    void step_day(int dir)
    {
        const int days = T::school_days(T::data());
        day_ = (day_ + dir + days) % days;
        if (mode_ == Mode::Day) slide(dir);
        else wc_.start((float)day_, 140, theme().ease_pop);
        anim_ = true;
        invalidate();
    }
    void moved()
    {
        fix_scroll();
        rc_.start((float)per_, 120, theme().ease_pop);
        wp_.start((float)per_, 120, theme().ease_pop);
        anim_ = true;
        invalidate();
    }
    int vis_rows() const
    {
        int n = T::data().nperiods;
        return n < 6 ? n : 6;
    }
    void fix_scroll()
    {
        int vis = vis_rows(), n = T::data().nperiods;
        if (per_ < top_) top_ = per_;
        if (per_ >= top_ + vis) top_ = per_ - vis + 1;
        if (top_ > n - vis) top_ = n - vis;
        if (top_ < 0) top_ = 0;
    }

    // ---- Today ----
    struct Foot {
        char left[56];
        char right[44];
    };
    void make_footer(const T::Data &d, const Clk &k, Foot &f) const
    {
        f.left[0] = f.right[0] = 0;
        if (!k.valid || k.day != day_) return;
        T::NowInfo ni = T::now_info(d, day_, k.sec);
        char t1[16], nm[T::kNameLen + 1];
        const int room_w = 224 - Canvas::textWidth(*theme().f_small, "Done for today") - 12;
        auto next_day_text = [&](char *out, size_t cap) {
            int nd, np;
            if (!T::next_day_first(d, k.day, &nd, &np)) { out[0] = 0; return; }
            fmt_min(d.periods[np].start, t1, sizeof t1);
            const T::Subject *s = subject_of(d, nd, np);
            const char *lab = nd == (k.day + 1) % 7 ? "Tomorrow" : kDayAbb[nd];
            snprintf(out, cap, "%s: %s %s", lab, s ? s->name : "?", t1);
            if (Canvas::textWidth(*theme().f_small, out) > room_w)
                snprintf(out, cap, "%s: %s %s", lab, s ? s->code : "?", t1);
        };
        switch (ni.phase) {
            case T::Phase::NoLessons:
                snprintf(f.left, sizeof f.left, "No lessons today");
                next_day_text(f.right, sizeof f.right);
                break;
            case T::Phase::Before: {
                fmt_min(d.periods[ni.next].start, t1, sizeof t1);
                copy(nm, sizeof nm, subject_of(d, day_, ni.next)->name);
                snprintf(f.left, sizeof f.left, "Starts %s with %s", t1, nm);
                break;
            }
            case T::Phase::InLesson: {
                char du[20];
                fmt_dur(mins_ceil(ni.secs_left), du, sizeof du);
                snprintf(f.left, sizeof f.left, "Ends in %s", du);
                if (ni.next >= 0) snprintf(f.right, sizeof f.right, "Next: %s", subject_of(d, day_, ni.next)->name);
                else snprintf(f.right, sizeof f.right, "Last lesson");
                break;
            }
            case T::Phase::Break: {
                char du[20];
                fmt_dur(mins_ceil(ni.secs_left), du, sizeof du);
                snprintf(f.left, sizeof f.left, "Next: %s in %s", subject_of(d, day_, ni.next)->name, du);
                break;
            }
            case T::Phase::After:
                snprintf(f.left, sizeof f.left, "Done for today");
                next_day_text(f.right, sizeof f.right);
                break;
        }
    }

    void draw_day(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const bool b = bold();
        T::Data &d = T::data();
        const Clk k = read_clock();
        const int days = T::school_days(d);
        const int n = d.nperiods;
        const int ox = iround(slide_.value);
        const Font &fb = *th.f_bold, &fs = *th.f_small;

        // ---- header: arrows, day name, relation, day dots ----
        const int dots_w = days * 9;
        const int dots_x = a.x + a.w - 16 - dots_w;
        draw_chevron(c, (float)a.x + 8, (float)a.y + 9, 3.5f, th.text_dim, 1);
        draw_chevron(c, (float)a.x + a.w - 8, (float)a.y + 9, 3.5f, th.text_dim, 0);
        c.pushClip(Rect{(int16_t)(a.x + 16), a.y, (int16_t)(dots_x - a.x - 20), 20});
        {
            const int hy = a.y + (b ? -1 : 1);
            int nx = a.x + 18 + ox;
            int w = c.text(fb, nx, hy, kDayName[day_], th.text);
            char rel[20] = "";
            bool pill = false;
            if (k.valid) {
                int diff = (day_ - k.day + 7) % 7;
                if (diff == 0) { snprintf(rel, sizeof rel, "Today"); pill = true; }
                else if (diff == 1) snprintf(rel, sizeof rel, "Tomorrow");
                else if (diff == 6) snprintf(rel, sizeof rel, "Yesterday");
                else snprintf(rel, sizeof rel, "in %d days", diff);
            } else {
                snprintf(rel, sizeof rel, "Set the clock");
            }
            int sy = hy + fb.ascent - fs.ascent;
            int rw = Canvas::textWidth(fs, rel);
            if (pill) {
                int px = nx + w + 8;
                if (b) c.fillRect(px, hy + fb.ascent - 10, rw + 10, 13, th.accent);
                else c.fillRoundRect(px, hy + fb.ascent - 10, rw + 10, 13, 6, th.accent);
                c.text(fs, px + 5, sy, rel, th.on_accent);
            } else {
                c.text(fs, nx + w + 8, sy, rel, th.text_dim);
            }
        }
        c.popClip();
        for (int i = 0; i < days; i++) {
            float cx = (float)dots_x + i * 9 + 4.5f, cy = (float)a.y + 9.5f;
            if (i == day_) {
                if (b) c.fillRect((int)cx - 3, (int)cy - 3, 7, 7, th.accent);
                else c.fillCircle(cx, cy, 3.4f, th.accent);
            } else if (k.valid && i == k.day) {
                c.ring(cx, cy, 3.2f, 1.2f, th.text_dim);
            } else {
                if (b) c.fillRect((int)cx - 1, (int)cy - 1, 3, 3, th.text_dim);
                else c.fillCircle(cx, cy, 2.0f, th.line);
            }
        }

        // ---- the card with the periods ----
        const int vis = vis_rows();
        const int rh = n <= 6 ? (n <= 3 ? 20 : n == 4 ? 20 : n == 5 ? 17 : 14) : 14;
        const int card_y = a.y + 19, card_h = vis * rh + 2;
        const int cx0 = a.x + 5, cw = a.w - 10;
        if (b) {
            c.fillRect(cx0, card_y, cw, card_h, th.surface);
            c.fillRect(cx0, card_y, 2, card_h, th.line);
        } else {
            c.fillRoundRect(cx0, card_y + 1, cw, card_h, th.radius, mix(th.bg, th.line, 150));
            c.fillRoundRect(cx0, card_y, cw, card_h, th.radius, th.surface);
            c.roundRect(cx0, card_y, cw, card_h, th.radius, th.line, 1);
        }
        const int ry0 = card_y + 1;
        T::NowInfo ni{};
        const bool show_now = k.valid && k.day == day_;
        if (show_now) ni = T::now_info(d, day_, k.sec);
        c.pushClip(Rect{(int16_t)cx0, (int16_t)(card_y + 1), (int16_t)cw, (int16_t)(card_h - 2)});
        // now-fill + progress
        for (int p = top_; p < top_ + vis && p < n; p++) {
            const int ry = ry0 + (p - top_) * rh;
            if (!(show_now && ni.phase == T::Phase::InLesson && ni.cur == p)) continue;
            const int len = (d.periods[p].end - d.periods[p].start) * 60;
            float frac = len > 0 ? clampf((float)(k.sec - d.periods[p].start * 60) / len, 0, 1) : 0;
            const int bx = cx0 + 4, bw = cw - 8;
            if (b) {
                c.fillRect(cx0 + 2, ry, cw - 2, rh, th.surface2);
                c.fillRect(bx, ry + rh - 2, bw, 1, th.line);
                c.fillRect(bx, ry + rh - 2, iround(bw * frac), 1, th.accent2);
            } else {
                c.fillRoundRect(cx0 + 3, ry, cw - 6, rh, 5, mix(th.surface, th.accent, 58));
                c.fillRoundRect(bx + 2, ry + rh - 3, bw - 4, 2, 1, mix(th.surface, th.accent, 90));
                int fw = iround((bw - 4) * frac);
                if (fw > 0) c.fillRoundRect(bx + 2, ry + rh - 3, fw < 2 ? 2 : fw, 2, 1, th.accent);
            }
        }
        // cursor
        {
            float y = ry0 + (rc_.value - top_) * rh;
            int iy = iround(y);
            if (b) {
                const float x = (float)cx0 + 2, yy = (float)iy, w = (float)cw - 2, h = (float)rh, kk = 4;
                const float p[] = {x, yy, x + w - kk, yy, x + w, yy + kk, x + w, yy + h, x + kk, yy + h, x, yy + h - kk};
                c.fillPolygon(p, 6, th.accent);
            } else {
                c.roundRect(cx0 + 3, iy, cw - 6, rh, 5, th.accent, 1);
                c.fillRoundRect(cx0 + 5, iy + 3, 2, rh - 6, 1, th.accent);
            }
        }
        // rows
        const int ty_off = (rh - 12) / 2 - (rh >= 17 ? 1 : 0);
        for (int p = top_; p < top_ + vis && p < n; p++) {
            const int ry = ry0 + (p - top_) * rh;
            const T::Subject *s = subject_of(d, day_, p);
            float sel = 1.0f - clampf(fabsf(rc_.value - p), 0, 1);
            Color dim = b ? mix(th.text_dim, th.on_accent, (uint8_t)(sel * 215)) : th.text_dim;
            char tm[12];
            fmt_min(d.periods[p].start, tm, sizeof tm, true);
            const int tx = cx0 + 11;
            c.text(fs, tx, ry + ty_off, tm, dim);
            const int nx = tx + 38;
            if (!s) {
                c.text(fs, nx + 8, ry + ty_off, "Free", mix(dim, th.surface, 90));
                continue;
            }
            const bool in_now = show_now && ni.phase == T::Phase::InLesson && ni.cur == p;
            Color chip = b && sel > 0.5f ? th.on_accent : pal(s->color);
            if (b) c.fillRect(nx, ry + (rh - 9) / 2, 4, 9, chip);
            else c.fillRoundRect(nx, ry + (rh - 10) / 2, 3, 10, 1, chip);
            const char *room = T::room_of(d, day_, p);
            int rw = 0;
            if (room[0]) {
                rw = Canvas::textWidth(fs, room);
                if (rw > 52) rw = 52;
                c.textClip(fs, cx0 + cw - 9 - rw, ry + ty_off, rw, room, dim, Align::Right);
            }
            Color nc = b ? (sel > 0.5f ? th.on_accent : th.text) : pal_text(s->color);
            if (in_now && !b) nc = mix(pal(s->color), th.text, 150);
            const int nw = cw - 9 - 9 - (nx + 9 - cx0) - (rw ? rw + 6 : 0);  // a long name: scrolls when selected, else fades
            if (sel > 0.5f) draw_marquee(c, fs, nx + 9, ry + ty_off, nw, s->name, nc);
            else c.textClip(fs, nx + 9, ry + ty_off, nw, s->name, nc);
        }
        c.popClip();
        if (n > vis) {  // scroll position
            int trk_h = card_h - 8, th_h = trk_h * vis / n;
            int ty = card_y + 4 + (trk_h - th_h) * top_ / (n - vis);
            c.fillRoundRect(cx0 + cw - 4, ty, 2, th_h, 1, th.line);
        }

        // ---- footer ----
        const int fy = a.y + 104;
        Foot f;
        make_footer(d, k, f);
        if (!T::configured()) {
            c.text(fs, a.x + a.w / 2, fy, "Press Enter to add a lesson", th.text_dim, Align::Center);
        } else if (f.left[0]) {
            int rw = 0;
            if (f.right[0]) {
                rw = Canvas::textWidth(fs, f.right);
                int maxr = (a.w - 16) * 60 / 100;
                if (rw > maxr) rw = maxr;
            }
            int lw = a.w - 16 - (rw ? rw + 10 : 0);
            const bool live = ni.phase == T::Phase::InLesson;
            draw_marquee(c, fs, a.x + 8, fy, lw, f.left, live ? th.accent : th.text);
            if (rw) c.textClip(fs, a.x + a.w - 8 - rw, fy, rw, f.right, th.text_dim, Align::Right);
        } else {
            static const KeyHint h[] = {{"ENTER", "edit"}, {"TAB", "week"}, {"O", "setup"}};
            draw_key_hints(c, a, a.y + 105, h, 3);
        }
    }

    // ---- Week ----
    void draw_week(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const bool b = bold();
        T::Data &d = T::data();
        const Clk k = read_clock();
        const int days = T::school_days(d), n = d.nperiods;
        const int gx = a.x + 3, cx0 = a.x + 19;
        const int cw = (a.w - 19 - 5) / days;
        const int y0 = a.y + 14;
        const int foot_y = a.y + 105;
        int rh = (foot_y - 1 - y0) / n;
        if (rh > 16) rh = 16;
        const Font &fs = *th.f_small;
        const Font &ft = *th.f_status;
        const Font &fc = rh >= 13 ? fs : ft;
        const bool texts = rh >= 9;
        const int ty_off = rh >= 13 ? (rh - 12) / 2 - 1 : (rh - 2 - 7) / 2 - 3;

        // today's column band
        const int today_col = (k.valid && k.day < days) ? k.day : -1;
        if (today_col >= 0) {
            int bx = cx0 + today_col * cw;
            if (b) {
                c.fillRect(bx, a.y + 1, cw, y0 + n * rh - a.y + 2, th.surface);
                c.rect(bx, a.y + 1, cw, y0 + n * rh - a.y + 2, th.accent, 1);
            } else {
                c.fillRoundRect(bx, a.y + 1, cw, y0 + n * rh - a.y + 2, 6, th.surface);
                c.roundRect(bx, a.y + 1, cw, y0 + n * rh - a.y + 2, 6, th.accent, 1);
            }
        }
        // headers
        for (int i = 0; i < days; i++) {
            Color col = (i == today_col) ? th.accent : (i == day_ ? th.text : th.text_dim);
            c.text(fs, cx0 + i * cw + cw / 2, a.y, kDayAbb[i], col, Align::Center);
        }
        // period numbers
        for (int p = 0; p < n; p++) {
            char nb[4];
            snprintf(nb, sizeof nb, "%d", p + 1);
            int ty = y0 + p * rh + (rh - 7) / 2 - 3;
            c.text(ft, gx + 5, ty, nb, th.text_dim, Align::Center);
        }
        T::NowInfo ni{};
        if (today_col >= 0) ni = T::now_info(d, today_col, k.sec);
        // cells
        for (int i = 0; i < days; i++)
            for (int p = 0; p < n; p++) {
                const int x = cx0 + i * cw + 2, y = y0 + p * rh + 1, w = cw - 4, h = rh - 2;
                const T::Subject *s = subject_of(d, i, p);
                if (!s) {
                    c.fillRect(x + w / 2 - 1, y + h / 2 - 1, 2, 2, th.line);
                    continue;
                }
                if (b) c.fillRect(x, y, w, h, pal_tint(s->color));
                else c.fillRoundRect(x, y, w, h, 3, pal_tint(s->color));
                if (b) c.fillRect(x, y, 2, h, pal(s->color));
                if (texts) c.textClip(fc, x + 1, y + ty_off - (h > 12 ? 0 : 0), w - 2, s->code, th.text, Align::Center);
            }
        // "now" marker: thin outline
        if (today_col >= 0 && ni.phase == T::Phase::InLesson) {
            const int x = cx0 + today_col * cw + 2, y = y0 + ni.cur * rh + 1, w = cw - 4, h = rh - 2;
            if (b) c.rect(x, y, w, h, th.text, 1);
            else c.roundRect(x, y, w, h, 3, th.text, 1);
        }
        // cursor
        {
            const int x = cx0 + iround(wc_.value * cw) + 1, y = y0 + iround(wp_.value * rh);
            if (b) c.rect(x, y, cw - 2, rh, th.accent, 2);
            else c.roundRect(x, y, cw - 2, rh, 4, th.accent, 2);
        }
        // footer: what is under the cursor
        char tm[12];
        fmt_min(d.periods[per_].start, tm, sizeof tm);
        const T::Subject *s = subject_of(d, day_, per_);
        char line[80];
        if (s) {
            const char *room = T::room_of(d, day_, per_);
            char rp[24];
            room_phrase(room, rp, sizeof rp);
            snprintf(line, sizeof line, "%s %s  %s%s%s", kDayAbb[day_], tm, s->name, rp[0] ? "  \xC2\xB7  " : "", rp);
        } else {
            snprintf(line, sizeof line, "%s %s  Free period", kDayAbb[day_], tm);
        }
        draw_marquee(c, fs, a.x + 8, foot_y, a.w - 16, line, s ? th.text : th.text_dim);  // long: scrolls, never "..."
    }

    // ---- Welcome ----
    void draw_welcome(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const bool b = bold();
        T::Data &d = T::data();
        c.text(*th.f_title, a.x + a.w / 2, a.y + (b ? 0 : 2), "Set up your week", th.text, Align::Center);
        char t0[12], t1[12], det[40];
        fmt_min(d.periods[0].start, t0, sizeof t0);
        fmt_min(d.periods[d.nperiods - 1].end, t1, sizeof t1);
        snprintf(det, sizeof det, "%s-%s", t0, t1);
        static const char *const steps[3] = {"Bell times", "Subjects", "Your week"};
        const char *detail[3] = {det, "add as you go", "fill each day"};
        const int x0 = a.x + 30, y0 = a.y + 33, gap = 22;
        const Font &fl = *th.f_body, &fs = *th.f_small;
        c.vline(x0, y0 + 9, gap * 2, th.line);
        for (int i = 0; i < 3; i++) {
            int y = y0 + i * gap;
            if (b) c.fillRect(x0 - 8, y + 1, 16, 16, th.accent);
            else c.fillCircle((float)x0, (float)y + 9.0f, 8.5f, th.accent);
            char nb[2] = {(char)('1' + i), 0};
            c.text(fs, x0, y + 9 - fs.line_height / 2, nb, th.on_accent, Align::Center);
            c.textClip(fl, x0 + 16, y + 9 - fl.line_height / 2 - 1, 100, steps[i], th.text);
            c.textClip(fs, a.x + 120, y + 9 - fs.line_height / 2, a.w - 120 - 14, detail[i], th.text_dim, Align::Right);
        }
        static const KeyHint h[] = {{"ENTER", "begin"}, {"O", "bell times"}};
        draw_key_hints(c, a, a.y + a.h - 17, h, 2);
    }

    Mode mode_ = Mode::Day;
    int day_ = 0, per_ = 0, top_ = 0;
    Tween slide_, rc_, wc_, wp_;
    bool anim_ = false, notice_ = false;
    uint32_t rev_ = 0;
    time_t last_t_ = 0;
};

}  // namespace

Screen *make_timetable() { return new TimetableScreen(); }

// ------------------------------------------------------------------------------------------ home subtitle
void timetable_subtitle(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    static uint32_t calls;
    if (!s_alive && ++calls % 60 == 0) T::reload();  // pick up edits made by the PC app, once a minute
    T::Data &d = T::data();
    char buf[96];
    if (!T::configured()) {
        snprintf(buf, sizeof buf, "Set up your week");
    } else if (!clock::valid()) {
        snprintf(buf, sizeof buf, "Set the clock first");
    } else {
        Clk k = read_clock();
        T::NowInfo ni = k.day < T::school_days(d) ? T::now_info(d, k.day, k.sec) : T::NowInfo{T::Phase::NoLessons, -1, -1, -1, 0};
        char t1[16], rp[24];
        switch (ni.phase) {
            case T::Phase::NoLessons: snprintf(buf, sizeof buf, "No lessons today"); break;
            case T::Phase::After: snprintf(buf, sizeof buf, "Done for today"); break;
            case T::Phase::Before: {
                fmt_min(d.periods[ni.next].start, t1, sizeof t1);
                const T::Subject *s = subject_of(d, k.day, ni.next);
                snprintf(buf, sizeof buf, "Starts %s \xC2\xB7 %s", t1, s->name);
                if (strlen(buf) >= cap) snprintf(buf, sizeof buf, "Starts %s \xC2\xB7 %s", t1, s->code);
                break;
            }
            case T::Phase::Break: {
                fmt_min(d.periods[ni.next].start, t1, sizeof t1);
                const T::Subject *s = subject_of(d, k.day, ni.next);
                snprintf(buf, sizeof buf, "Next %s %s", s->name, t1);
                if (strlen(buf) >= cap) snprintf(buf, sizeof buf, "Next %s %s", s->code, t1);
                break;
            }
            case T::Phase::InLesson: {
                const T::Subject *s = subject_of(d, k.day, ni.cur);
                room_phrase(T::room_of(d, k.day, ni.cur), rp, sizeof rp);
                if (rp[0]) snprintf(buf, sizeof buf, "Now %s \xC2\xB7 %s", s->name, rp);
                else snprintf(buf, sizeof buf, "Now %s", s->name);
                if (strlen(buf) >= cap && rp[0]) snprintf(buf, sizeof buf, "Now %s \xC2\xB7 %s", s->code, rp);
                break;
            }
        }
    }
    fit_bytes(out, cap, buf);
}

}  // namespace school
