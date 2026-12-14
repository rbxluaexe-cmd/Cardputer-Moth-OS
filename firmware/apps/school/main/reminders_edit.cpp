// REMINDERS: editor screen, calendar date picker, choice list and reminder-sound picker.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "reminders_common.h"

namespace school::rem {
using namespace jx;
using namespace jx::ui;

namespace {

inline bool bold_face(const Theme &t) { return t.icons == IconStyle::Solid; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int iround(float v) { return (int)lroundf(v); }
inline Color mixf(Color a, Color b, float t) { return mix(a, b, (uint8_t)clampf(t * 255.0f + 0.5f, 0, 255)); }

// ---------------------------------------------------------------- choice list
class ChoiceList : public ListScreen {
public:
    ChoiceList(const char *title, const char *const *labels, int n, int current, ChoiceDone done, void *ctx)
        : ListScreen(title, n > 0 ? n : 1), done_(done), ctx_(ctx)
    {
        for (int i = 0; i < n; i++) add(labels[i], ItemKind::Action, i == current ? IconId::Check : IconId::None);
        set_selected(current < 0 ? 0 : current);
        set_callbacks(this, [](void *c, int i) {
            auto *s = (ChoiceList *)c;
            ChoiceDone d = s->done_;
            void *ctx = s->ctx_;
            pop();
            if (d) d(ctx, i);
        });
    }

private:
    ChoiceDone done_;
    void *ctx_;
};

// ---------------------------------------------------------------- sound picker
class SoundPicker : public ListScreen {
public:
    using Pick = void (*)(void *ctx, const char *ringtone);
    SoundPicker(const char *current, Pick pick, void *ctx) : ListScreen("Reminder sound", kMax), pick_(pick), ctx_(ctx)
    {
        const char *names[kMax];
        int nb = sound::builtins(names, kMax);
        for (int i = 0; i < nb && n_ < kMax; i++) {
            snprintf(paths_[n_], sizeof paths_[n_], "built-in:%s", names[i]);
            sound::display_name(paths_[n_], labels_[n_], sizeof labels_[n_]);
            add(labels_[n_], ItemKind::Action, current && !strcmp(current, paths_[n_]) ? IconId::Check : IconId::Music);
            n_++;
        }
        for (int i = 0; i < n_; i++)
            if (current && !strcmp(current, paths_[i])) set_selected(i);
        set_callbacks(this, [](void *c, int i) {
            auto *s = (SoundPicker *)c;
            char chosen[64];
            snprintf(chosen, sizeof chosen, "%s", s->paths_[i]);
            Pick p = s->pick_;
            void *ctx = s->ctx_;
            sound::stop();
            pop();
            p(ctx, chosen);
        });
    }
    void enter() override { preview(); }
    void leave() override { sound::stop(); }
    bool key(const KeyEvent &e) override
    {
        int before = selected();
        bool r = ListScreen::key(e);
        if (selected() != before) preview();  // hear each sound as you move over it
        return r;
    }

private:
    void preview()
    {
        int i = selected();
        if (i >= 0 && i < n_) sound::play(paths_[i], false, 0);
    }
    static constexpr int kMax = 16;
    char paths_[kMax][40];
    char labels_[kMax][24];
    int n_ = 0;
    Pick pick_;
    void *ctx_;
};

// ---------------------------------------------------------------- calendar
class Calendar : public Screen {
public:
    Calendar(int y, int m, int d, DateDone done, void *ctx) : done_(done), ctx_(ctx)
    {
        struct tm n = clock::local();
        ty_ = n.tm_year + 1900;
        tm_ = n.tm_mon + 1;
        td_ = n.tm_mday;
        y_ = y;
        m_ = m;
        d_ = d;
        clamp_date();
        month_pos_ = (float)(y_ * 12 + m_);
        sx_ = col_of(y_, m_, d_);
        sy_ = row_of(y_, m_, d_);
    }
    const char *title() const override { return "Pick a date"; }
    bool animating() const override { return moving_; }

    void update(uint32_t dt) override
    {
        float k = 1.0f - expf(-(float)dt / 55.0f);
        float tx = col_of(y_, m_, d_), ty = row_of(y_, m_, d_);
        bool mv = false;
        float dx = tx - sx_, dy = ty - sy_;
        if (fabsf(dx) > 0.01f || fabsf(dy) > 0.01f) { sx_ += dx * k; sy_ += dy * k; mv = true; }
        else { sx_ = tx; sy_ = ty; }
        float tm = (float)(y_ * 12 + m_);
        if (fabsf(tm - month_pos_) > 0.01f) { month_pos_ += (tm - month_pos_) * k; mv = true; }
        else month_pos_ = tm;
        if (mv || moving_) invalidate();
        moving_ = mv;
    }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        Nav nv = nav_rep(e, false);
        bool shift = (e.mods & MOD_SHIFT) != 0;
        switch (nv) {
            case Nav::Left: if (shift) add_months(-1); else add_days(-1); return true;
            case Nav::Right: if (shift) add_months(1); else add_days(1); return true;
            case Nav::Up: if (shift) add_months(-1); else add_days(-7); return true;
            case Nav::Down: if (shift) add_months(1); else add_days(7); return true;
            case Nav::Ok: {
                DateDone d = done_;
                void *ctx = ctx_;
                int y = y_, m = m_, dd = d_;
                pop();
                d(ctx, y, m, dd);
                return true;
            }
            case Nav::Back: pop(); return true;
            default: break;
        }
        // t = jump to today
        if ((e.flags & KF_DOWN) && (e.ch == 't' || e.ch == 'T')) {
            y_ = ty_; m_ = tm_; d_ = td_;
            invalidate();
            return true;
        }
        return false;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool bd = bold_face(th);
        c.pushClip(a);
        c.fillRect(a.x, a.y, a.w, a.h, th.bg);
        static const char *const mn[] = {"January", "February", "March", "April", "May", "June", "July", "August",
                                         "September", "October", "November", "December"};
        const Font &fs = *th.f_small;
        const int cw = 30, rh = 14;
        const int gx = a.x + (a.w - cw * 7) / 2, gy = a.y + 31;
        // header
        char hd[32];
        snprintf(hd, sizeof hd, "%s %d", mn[m_ - 1], y_);
        c.text(*th.f_bold, a.x + a.w / 2, a.y + 1, hd, th.text, Align::Center);
        draw_chevron(c, (float)(a.x + 30), a.y + 10.0f, 3.5f, th.text_dim, 1, 1.6f);
        draw_chevron(c, (float)(a.x + a.w - 30), a.y + 10.0f, 3.5f, th.text_dim, 0, 1.6f);
        // weekday initials
        static const char *const wd = "MTWTFSS";
        for (int i = 0; i < 7; i++) {
            char b[2] = {wd[i], 0};
            c.text(fs, gx + i * cw + cw / 2, a.y + 17, b, i >= 5 ? mixf(th.text_dim, th.bg, 0.3f) : th.text_dim, Align::Center);
        }
        c.hline(gx + 4, a.y + 30, cw * 7 - 8, th.line);
        // selection marker (glides)
        float mx = gx + sx_ * cw + cw / 2.0f, my = gy + 1 + sy_ * rh + rh / 2.0f;
        if (bd) c.fillRoundRect(iround(mx - 13), iround(my - 7), 26, 14, 2, th.accent);
        else c.fillRoundRect(iround(mx - 12), iround(my - 7), 24, 14, 7, th.accent);
        // days
        int first = first_col(y_, m_), nd = days_in_month(y_, m_);
        long today_n = day_number(ty_, tm_, td_);
        for (int d = 1; d <= nd; d++) {
            int idx = first + d - 1, col = idx % 7, row = idx / 7;
            int cx = gx + col * cw + cw / 2, cy = gy + 1 + row * rh;
            char b[12];
            snprintf(b, sizeof b, "%d", d);
            bool sel = d == d_;
            bool today = day_number(y_, m_, d) == today_n;
            bool past = day_number(y_, m_, d) < today_n;
            Color col_t = sel ? th.on_accent : (past ? mixf(th.text_dim, th.bg, 0.45f) : (col >= 5 ? th.text_dim : th.text));
            if (today && !sel) {
                if (bd) c.roundRect(cx - 13, cy, 26, 14, 2, th.accent2, 1);
                else c.roundRect(cx - 12, cy, 24, 14, 7, th.accent, 1);
                col_t = bd ? th.accent2 : th.accent;
            }
            c.text(fs, cx, cy + (rh - fs.line_height) / 2 + 1, b, col_t, Align::Center);
        }
        c.popClip();
    }

private:
    static int first_col(int y, int m)  // Monday = 0
    {
        long dn = day_number(y, m, 1);
        return (int)(((dn % 7) + 7 + 3) % 7);
    }
    float col_of(int y, int m, int d) const { return (float)((first_col(y, m) + d - 1) % 7); }
    float row_of(int y, int m, int d) const { return (float)((first_col(y, m) + d - 1) / 7); }

    void clamp_date()
    {
        if (y_ < 2020) { y_ = 2020; m_ = 1; d_ = 1; }
        if (y_ > 2036) { y_ = 2036; m_ = 12; d_ = 31; }
        if (m_ < 1) m_ = 1;
        if (m_ > 12) m_ = 12;
        int dm = days_in_month(y_, m_);
        if (d_ > dm) d_ = dm;
        if (d_ < 1) d_ = 1;
    }
    void add_days(int n)
    {
        struct tm t = {};
        t.tm_year = y_ - 1900;
        t.tm_mon = m_ - 1;
        t.tm_mday = d_ + n;
        t.tm_hour = 12;
        t.tm_isdst = -1;
        mktime(&t);
        y_ = t.tm_year + 1900;
        m_ = t.tm_mon + 1;
        d_ = t.tm_mday;
        clamp_date();
        invalidate();
    }
    void add_months(int n)
    {
        int idx = y_ * 12 + (m_ - 1) + n;
        y_ = idx / 12;
        m_ = idx % 12 + 1;
        clamp_date();
        invalidate();
    }

    int y_, m_, d_;
    int ty_, tm_, td_;
    float sx_, sy_, month_pos_;
    bool moving_ = false;
    DateDone done_;
    void *ctx_;
};

// ---------------------------------------------------------------- editor
class Editor : public ListScreen {
public:
    explicit Editor(uint32_t id) : ListScreen("Edit reminder", 8), id_(id)
    {
        int i = reminders::find(id);
        r_ = i >= 0 ? reminders::get(i) : Reminder{};
        valid_ = clock::valid();
        rep_ = r_.repeat;
        if (r_.when) {
            has_date_ = true;
            have_time_ = true;
            struct tm t = clock::local(r_.when);
            y_ = t.tm_year + 1900;
            m_ = t.tm_mon + 1;
            d_ = t.tm_mday;
            hour_ = t.tm_hour;
            min_ = t.tm_min;
        } else {
            struct tm n = clock::local();
            y_ = n.tm_year + 1900;
            m_ = n.tm_mon + 1;
            d_ = n.tm_mday;
            default_time(&hour_, &min_);
        }
        build(0);
        set_callbacks(this, on_select, nullptr, on_adjust);
    }
    // Leaving the editor in any way (Back, or G0 straight home) keeps the changes.
    ~Editor() override { save(); }

private:
    void build(int keep)
    {
        clear();
        i_time_ = i_rep_ = i_del_ = -1;
        i_text_ = add_value("Text", "", IconId::Edit);
        i_date_ = add_value("Date", "", IconId::Timetable);
        if (has_date_) {
            i_time_ = add_value("Time", "", IconId::Clock);
            i_rep_ = add_value("Repeat", "", IconId::Swap);
        }
        i_del_ = add("Delete reminder", ItemKind::Action, IconId::Trash);
        refresh();
        set_selected(keep < count() ? keep : count() - 1);
    }
    void refresh()
    {
        char b[40];
        set_value(i_text_, r_.text);  // the whole text: the list fades it, or scrolls it on the focused row
        if (has_date_) {
            time_t w = make_when();
            day_text(w, b, sizeof b);
            set_value(i_date_, b);
        } else {
            set_value(i_date_, valid_ ? "No date" : "Set the clock first");
        }
        if (i_time_ >= 0) {
            hm_text(hour_, min_, b, sizeof b);
            set_value(i_time_, b);
        }
        if (i_rep_ >= 0) set_value(i_rep_, repeat_name(rep_));
    }
    time_t make_when() const
    {
        struct tm t = {};
        t.tm_year = y_ - 1900;
        t.tm_mon = m_ - 1;
        t.tm_mday = d_;
        t.tm_hour = hour_;
        t.tm_min = min_;
        t.tm_sec = 0;
        t.tm_isdst = -1;
        return mktime(&t);
    }
    void changed()
    {
        dirty_ = true;
        refresh();
    }
    void set_date(int y, int m, int d)
    {
        bool was = has_date_;
        has_date_ = true;
        y_ = y;
        m_ = m;
        d_ = d;
        if (!was && !have_time_) default_time(&hour_, &min_);
        have_time_ = true;
        dirty_ = true;
        build(i_date_);
    }
    void clear_date()
    {
        if (!has_date_) return;
        has_date_ = false;
        dirty_ = true;
        build(i_date_);
    }
    void save()
    {
        if (deleted_ || !dirty_) return;
        if (!r_.text[0]) return;
        r_.when = has_date_ ? make_when() : 0;
        r_.repeat = has_date_ ? rep_ : 0;
        if (!reminders::update(id_, r_)) {
            toast("Could not save the reminder");
            return;
        }
        dirty_ = false;
        char m[64];
        if (r_.when) {
            char d[48];
            due_text(r_, d, sizeof d);
            if (clock::valid() && r_.when <= clock::now() && !r_.repeat) snprintf(m, sizeof m, "Saved (that time has passed)");
            else snprintf(m, sizeof m, "Saved: %s", d);
        } else {
            snprintf(m, sizeof m, "Saved");
        }
        toast(m);
    }

    static void on_select(void *c, int i)
    {
        auto *s = (Editor *)c;
        if (i == s->i_text_) {
            push(new TextInputScreen("Reminder", s->r_.text, kTextMax,
                                     [](void *c, const char *t) {
                                         auto *s = (Editor *)c;
                                         while (*t == ' ') t++;
                                         if (!*t) { toast("The text can't be empty"); return; }
                                         strncpy(s->r_.text, t, sizeof s->r_.text - 1);
                                         s->r_.text[sizeof s->r_.text - 1] = 0;
                                         size_t n = strlen(s->r_.text);
                                         while (n && s->r_.text[n - 1] == ' ') s->r_.text[--n] = 0;
                                         s->changed();
                                     },
                                     nullptr, s, false, "e.g. Hand in essay"));
        } else if (i == s->i_date_) {
            if (!s->valid_) { toast("Set the clock first"); return; }
            static const char *const l[] = {"No date", "Today", "Tomorrow", "Pick a date"};
            int cur = 3;
            if (!s->has_date_) cur = 0;
            else {
                struct tm n = clock::local();
                long diff = day_number(s->y_, s->m_, s->d_) - day_number(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday);
                if (diff == 0) cur = 1;
                else if (diff == 1) cur = 2;
            }
            push(make_choice("Date", l, 4, cur, [](void *c, int k) { ((Editor *)c)->date_choice(k); }, s));
        } else if (i == s->i_time_ && i >= 0) {
            push(new TimePickerScreen("Time", s->hour_, s->min_,
                                      [](void *c, int h, int m) {
                                          auto *s = (Editor *)c;
                                          s->hour_ = h;
                                          s->min_ = m;
                                          s->changed();
                                      },
                                      nullptr, s));
        } else if (i == s->i_rep_ && i >= 0) {
            static const char *const l[] = {"None", "Daily", "Weekdays", "Weekly", "Monthly"};
            push(make_choice("Repeat", l, 5, s->rep_, [](void *c, int k) {
                     auto *s = (Editor *)c;
                     s->rep_ = (uint8_t)k;
                     s->changed();
                 }, s));
        } else if (i == s->i_del_) {
            static const char *const b[] = {"Cancel", "Delete"};
            push(new DialogScreen("Delete reminder?", s->r_.text, b, 2,
                                  [](void *c, int ch) {
                                      if (ch != 1) return;
                                      auto *s = (Editor *)c;
                                      reminders::remove(s->id_);
                                      s->deleted_ = true;
                                      pop();
                                      toast("Deleted");
                                  },
                                  s, 0));
        }
    }
    static void on_adjust(void *c, int i, int dir)
    {
        auto *s = (Editor *)c;
        if (i == s->i_date_ && s->has_date_) {
            struct tm t = {};
            t.tm_year = s->y_ - 1900;
            t.tm_mon = s->m_ - 1;
            t.tm_mday = s->d_ + dir;
            t.tm_hour = 12;
            t.tm_isdst = -1;
            mktime(&t);
            if (t.tm_year + 1900 < 2020 || t.tm_year + 1900 > 2036) return;
            s->y_ = t.tm_year + 1900;
            s->m_ = t.tm_mon + 1;
            s->d_ = t.tm_mday;
            s->changed();
        } else if (i == s->i_time_ && i >= 0) {
            int t = (s->hour_ * 60 + s->min_ + dir * 5 + 1440) % 1440;
            s->hour_ = t / 60;
            s->min_ = t % 60;
            s->changed();
        } else if (i == s->i_rep_ && i >= 0) {
            s->rep_ = (uint8_t)((s->rep_ + dir + 5) % 5);
            s->changed();
        }
    }
    void date_choice(int k)
    {
        struct tm n = clock::local();
        if (k == 0) clear_date();
        else if (k == 1) set_date(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday);
        else if (k == 2) {
            n.tm_mday += 1;
            n.tm_hour = 12;
            n.tm_isdst = -1;
            mktime(&n);
            set_date(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday);
        } else {
            push(make_calendar(y_, m_, d_, [](void *c, int y, int m, int d) { ((Editor *)c)->set_date(y, m, d); }, this));
        }
    }

    uint32_t id_;
    Reminder r_;
    bool valid_ = true, has_date_ = false, have_time_ = false, dirty_ = false, deleted_ = false;
    int y_ = 2026, m_ = 1, d_ = 1, hour_ = 9, min_ = 0;
    uint8_t rep_ = 0;
    int i_text_ = 0, i_date_ = 0, i_time_ = -1, i_rep_ = -1, i_del_ = -1;
};

}  // namespace

Screen *make_editor(uint32_t id) { return new Editor(id); }
Screen *make_calendar(int y, int m, int d, DateDone done, void *ctx) { return new Calendar(y, m, d, done, ctx); }
Screen *make_choice(const char *title, const char *const *labels, int n, int current, ChoiceDone done, void *ctx)
{
    return new ChoiceList(title, labels, n, current, done, ctx);
}
Screen *make_sound_picker(const char *current, void (*pick)(void *, const char *), void *ctx)
{
    return new SoundPicker(current, pick, ctx);
}

}  // namespace school::rem
