// Timetable editing screens: subject picker for one cell, setup (bell times, subjects, Saturday, clear),
// subject list + editor, colour picker. The main screen lives in timetable_app.cpp.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "jx_core.h"
#include "timetable_ui.h"

namespace school::ttui {
using namespace jx;
using namespace jx::ui;
namespace T = school::tt;

namespace {
inline int iround(float v) { return (int)lroundf(v); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void toast_save_failed() { toast("Could not save: storage problem"); }

void ask_text(const char *prompt, const char *initial, int max, TextInputScreen::DoneFn done, void *ctx,
              const char *placeholder)
{
    push(new TextInputScreen(prompt, initial, max, done, nullptr, ctx, false, placeholder));
}

void upper_ascii(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32);
}

// ------------------------------------------------------------------------------------------ ChipList
// A list whose rows can carry a colour dot or an icon, a name and a small value. Same look as ListScreen.
class ChipList : public Screen {
public:
    ChipList(const char *title, int cap) : cap_(cap)
    {
        copy(title_, sizeof title_, title);
        items_ = new Item[cap];
        hl_.snap(0);
        scr_.snap(0);
    }
    ~ChipList() override { delete[] items_; }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        if (extra_key(e)) return true;
        switch (nav_rep(e)) {
            case Nav::Up: move(-1); return true;
            case Nav::Down: move(1); return true;
            case Nav::Ok:
                if (n_ > 0) activate(sel_);
                return true;
            case Nav::Back: pop(); return true;
            default: break;
        }
        return false;
    }
    void update(uint32_t dt) override
    {
        bool m = hl_.step(dt);
        m |= scr_.step(dt);
        if (m || anim_) invalidate();
        anim_ = m;
    }
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }
    void enter() override
    {
        rebuild();
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool b = bold();
        const int rh = kRow;
        const int hint_h = nhints_ ? 17 : 0;
        const int view = a.h - 3 - hint_h;
        const int top = a.y + 3;
        const int scr = iround(scr_.value);
        const Font &fl = *th.f_body, &fv = *th.f_small;
        const int cx0 = b ? a.x + 4 : a.x + 18;
        const int cw = b ? a.w - 16 : a.w - 36;
        if (n_ == 0) {
            c.text(fv, a.x + a.w / 2, a.y + a.h / 2 - 8, "Nothing here yet", th.text_dim, Align::Center);
        } else {
            c.pushClip(Rect{a.x, (int16_t)top, a.w, (int16_t)view});
            const int hy = top + iround(hl_.value) - scr;
            if (b) {
                const float x = (float)cx0, y = (float)hy + 1, w = (float)cw, h = (float)rh - 2, k = 5;
                const float p[] = {x, y, x + w - k, y, x + w, y + k, x + w, y + h, x + k, y + h, x, y + h - k};
                c.fillPolygon(p, 6, th.accent);
                c.fillRect(cx0, hy + 4, 3, rh - 9, th.accent2);
            } else {
                const int h = rh - 2, y = hy + 1;
                c.fillRoundRect(cx0, y + 2, cw, h, th.radius, mix(th.bg, th.line, 140));
                c.fillRoundRect(cx0, y, cw, h, th.radius, th.surface);
                c.roundRect(cx0, y, cw, h, th.radius, th.line, 1);
                c.fillRoundRect(cx0 + 6, y + 5, 3, h - 10, 1, th.accent);
            }
            for (int i = 0; i < n_; i++) {
                const int ry = top + i * rh - scr;
                if (ry + rh < top || ry > top + view) continue;
                const Item &it = items_[i];
                float sel = 1.0f - clampf(fabsf((float)(top + i * rh - scr - hy)) / rh, 0, 1);
                uint8_t s8 = (uint8_t)(sel * 255);
                Color ink = b ? mix(th.text, th.on_accent, s8) : th.text;
                Color dim = b ? mix(th.text_dim, th.on_accent, (uint8_t)(sel * 215)) : th.text_dim;
                int right = cx0 + cw - (b ? 9 : 11);
                if (it.value[0]) {
                    int vw = Canvas::textWidth(fv, it.value);
                    c.text(fv, right - vw, ry + (rh - fv.line_height) / 2, it.value, dim);
                    right -= vw + 8;
                }
                int lx;
                if (it.color >= 0) {
                    float cxx = (float)(cx0 + (b ? 18 : 20)), cyy = ry + rh * 0.5f;
                    if (b) c.fillRect((int)cxx - 4, (int)cyy - 4, 9, 9, pal(it.color));
                    else c.fillCircle(cxx, cyy, 4.5f, pal(it.color));
                    lx = cx0 + (b ? 31 : 33);
                } else if (it.icon != IconId::None) {
                    Color under = b ? mix(th.bg, th.accent, s8) : mix(th.bg, th.surface, s8);
                    Color icn = b ? mix(th.text_dim, th.on_accent, s8) : mix(th.text_dim, th.accent, s8);
                    jx::ui::icon(c, it.icon, (float)(cx0 + (b ? 18 : 20)), ry + rh * 0.5f, 14.0f, icn, th.icons, 0, under);
                    lx = cx0 + (b ? 31 : 33);
                } else {
                    lx = cx0 + 15;
                }
                if (i == sel_ && sel > 0.5f) draw_marquee(c, fl, lx, ry + (rh - fl.line_height) / 2, right - lx, it.label, ink);
                else c.textClip(fl, lx, ry + (rh - fl.line_height) / 2, right - lx, it.label, ink);
            }
            c.popClip();
            const int total = n_ * rh;
            if (total > view) {
                int trk_y = a.y + 5, trk_h = a.h - 10 - hint_h;
                int th_h = trk_h * view / total;
                if (th_h < 10) th_h = 10;
                float f = scr_.value / (float)(total - view);
                int ty = trk_y + iround((trk_h - th_h) * clampf(f, 0, 1));
                int x = a.x + a.w - (b ? 6 : 8);
                if (b) {
                    c.fillRect(x, ty, 3, th_h, th.accent2);
                } else {
                    c.vline(x + 1, trk_y, trk_h, th.line);
                    c.fillRoundRect(x, ty, 3, th_h, 1, th.accent);
                }
            }
        }
        if (nhints_) draw_key_hints(c, a, a.y + a.h - 16, hints_, nhints_);
    }

protected:
    struct Item {
        char label[26];
        char value[14];
        int8_t color;
        IconId icon;
    };
    static constexpr int kRow = 22;

    void clear_items() { n_ = 0; }
    int add_item(const char *label, const char *value, int color, IconId icon)
    {
        if (n_ >= cap_) return -1;
        Item &it = items_[n_];
        copy(it.label, sizeof it.label, label);
        copy(it.value, sizeof it.value, value ? value : "");
        it.color = (int8_t)color;
        it.icon = icon;
        return n_++;
    }
    void select(int i, bool animate = false)
    {
        if (n_ == 0) {
            sel_ = 0;
            return;
        }
        sel_ = i < 0 ? 0 : (i >= n_ ? n_ - 1 : i);
        scroll_to(animate);
        if (animate) hl_.start((float)(sel_ * kRow), (uint16_t)(theme().anim_ms * 3 / 4), theme().ease_pop);
        else hl_.snap((float)(sel_ * kRow));
        invalidate();
    }
    void set_hints(const KeyHint *h, int n)
    {
        hints_ = h;
        nhints_ = n;
    }
    virtual void activate(int idx) = 0;
    virtual bool extra_key(const KeyEvent &) { return false; }
    virtual void rebuild() {}

    int n_ = 0, sel_ = 0;
    char title_[24];

private:
    void move(int d)
    {
        int t = sel_ + d;
        if (t < 0 || t >= n_) return;
        select(t, true);
    }
    void scroll_to(bool animate)
    {
        const int view = 135 - theme().status_h - 3 - (nhints_ ? 17 : 0);
        int y = sel_ * kRow, cur = iround(scr_.value), want = cur;
        if (y < cur) want = y;
        else if (y + kRow > cur + view) want = y + kRow - view;
        int maxs = n_ * kRow - view;
        if (maxs < 0) maxs = 0;
        if (want > maxs) want = maxs;
        if (want < 0) want = 0;
        if (want == cur) return;
        if (animate) scr_.start((float)want, theme().anim_ms, theme().ease);
        else scr_.snap((float)want);
    }
    Item *items_;
    int cap_;
    Tween hl_, scr_;
    bool anim_ = false;
    const KeyHint *hints_ = nullptr;
    int nhints_ = 0;
};

// ------------------------------------------------------------------------------------------ colour picker
class ColourPicker : public Screen {
public:
    using DoneFn = void (*)(void *ctx, int colour);
    ColourPicker(int cur, DoneFn done, void *ctx) : cur_(cur & 7), done_(done), ctx_(ctx) { pos_.snap((float)cur_); }
    const char *title() const override { return "Colour"; }
    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        switch (nav_rep(e)) {
            case Nav::Left:
            case Nav::Up:
                cur_ = (cur_ + 7) % 8;
                go();
                return true;
            case Nav::Right:
            case Nav::Down:
            case Nav::Tab:
                cur_ = (cur_ + 1) % 8;
                go();
                return true;
            case Nav::Ok: {
                DoneFn d = done_;
                void *c = ctx_;
                int v = cur_;
                pop();
                if (d) d(c, v);
                return true;
            }
            case Nav::Back: pop(); return true;
            default: break;
        }
        return false;
    }
    void update(uint32_t dt) override
    {
        bool m = pos_.step(dt);
        if (m || anim_) invalidate();
        anim_ = m;
    }
    bool animating() const override { return anim_; }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool b = bold();
        const int step = 27, x0 = a.x + (a.w - step * 8) / 2 + step / 2, cy = a.y + 40;
        for (int i = 0; i < 8; i++) {
            float cx = (float)(x0 + i * step);
            if (b) c.fillRect((int)cx - 9, cy - 9, 18, 18, pal(i));
            else c.fillCircle(cx, (float)cy, 9.5f, pal(i));
        }
        float sx = (float)x0 + pos_.value * step;
        if (b) c.rect((int)sx - 13, cy - 13, 26, 26, th.accent, 3);
        else c.ring(sx, (float)cy, 14.0f, 2.5f, th.accent);
        c.text(*th.f_title, a.x + a.w / 2, a.y + 62, colour_name(cur_), pal_text(cur_), Align::Center);
        static const KeyHint h[] = {{"<>", "colour"}, {"ENTER", "ok"}};
        draw_key_hints(c, a, a.y + a.h - 18, h, 2);
    }

private:
    void go()
    {
        pos_.start((float)cur_, 150, theme().ease_pop);
        anim_ = true;
        invalidate();
    }
    int cur_;
    Tween pos_;
    bool anim_ = false;
    DoneFn done_;
    void *ctx_;
};

// ------------------------------------------------------------------------------------------ subject delete (shared)
struct DelCtx {
    int id;
    bool pop_after;
};
DelCtx s_del;

void confirm_delete(int id, bool pop_after)
{
    T::Data &d = T::data();
    if (id < 0 || id >= T::kMaxSubjects || !d.subjects[id].used) return;
    s_del = {id, pop_after};
    char msg[64], ttl[32];
    int n = T::lessons_using(d, id);
    snprintf(ttl, sizeof ttl, "Delete %.20s?", d.subjects[id].name);
    if (n == 0) snprintf(msg, sizeof msg, "It is not used in any lesson.");
    else snprintf(msg, sizeof msg, "%d %s will become free periods.", n, n == 1 ? "lesson" : "lessons");
    static const char *const b[] = {"Cancel", "Delete"};
    push(new DialogScreen(ttl, msg, b, 2,
                          [](void *, int ch) {
                              if (ch != 1) return;
                              if (!T::delete_subject(s_del.id)) toast_save_failed();
                              else toast("Subject deleted");
                              if (s_del.pop_after) pop();
                          },
                          nullptr, 0));
}

// ------------------------------------------------------------------------------------------ subject editor
class SubjectEditor : public ListScreen {
public:
    explicit SubjectEditor(int id) : ListScreen("Subject", 6), id_(id)
    {
        i_name_ = add_submenu("Name", IconId::Edit);
        i_code_ = add_submenu("Short code", IconId::Notes);
        i_room_ = add_submenu("Room", IconId::School);
        i_col_ = add_value("Colour", "", IconId::Sun);
        i_del_ = add("Delete subject", ItemKind::Action, IconId::Trash);
        set_callbacks(this, on_select, nullptr, on_adjust);
        refresh();
    }
    void enter() override { refresh(); }

private:
    T::Subject &sub() { return T::data().subjects[id_]; }
    void refresh()
    {
        if (!sub().used) return;
        set_value(i_name_, sub().name);
        set_value(i_code_, sub().code);
        set_value(i_room_, sub().room[0] ? sub().room : "None");
        set_value(i_col_, colour_name(sub().color));
        invalidate();
    }
    void commit(bool ok)
    {
        if (!ok) toast_save_failed();
        refresh();
    }
    static void on_select(void *c, int i)
    {
        auto *s = (SubjectEditor *)c;
        if (!s->sub().used) return;
        if (i == s->i_name_) {
            ask_text("Subject name", s->sub().name, T::kNameLen,
                     [](void *c, const char *t) {
                         auto *s = (SubjectEditor *)c;
                         char nm[48];
                         copy(nm, sizeof nm, t);
                         T::sanitize(nm, T::kNameLen);
                         if (!nm[0]) return;
                         T::Subject &su = s->sub();
                         char old_auto[8];
                         T::make_code(su.name, old_auto);
                         bool auto_code = !strcmp(old_auto, su.code);
                         copy(su.name, sizeof su.name, nm);
                         if (auto_code) T::make_code(nm, su.code);
                         s->commit(T::save());
                     },
                     s, "e.g. Maths");
        } else if (i == s->i_code_) {
            ask_text("Short code (4 letters)", s->sub().code, T::kCodeLen,
                     [](void *c, const char *t) {
                         auto *s = (SubjectEditor *)c;
                         char cd[16];
                         copy(cd, sizeof cd, t);
                         T::sanitize(cd, T::kCodeLen);
                         upper_ascii(cd);
                         if (!cd[0]) T::make_code(s->sub().name, cd);
                         copy(s->sub().code, sizeof s->sub().code, cd);
                         s->commit(T::save());
                     },
                     s, "e.g. MAT");
        } else if (i == s->i_room_) {
            ask_text("Usual room", s->sub().room, T::kRoomLen,
                     [](void *c, const char *t) {
                         auto *s = (SubjectEditor *)c;
                         char r[24];
                         copy(r, sizeof r, t);
                         T::sanitize(r, T::kRoomLen);
                         copy(s->sub().room, sizeof s->sub().room, r);
                         s->commit(T::save());
                     },
                     s, "e.g. 12 or Lab 2");
        } else if (i == s->i_col_) {
            push(new ColourPicker(s->sub().color,
                                  [](void *c, int col) {
                                      auto *s = (SubjectEditor *)c;
                                      s->sub().color = (uint8_t)col;
                                      s->commit(T::save());
                                  },
                                  s));
        } else if (i == s->i_del_) {
            confirm_delete(s->id_, true);
        }
    }
    static void on_adjust(void *c, int i, int dir)
    {
        auto *s = (SubjectEditor *)c;
        if (i != s->i_col_ || !s->sub().used) return;
        s->sub().color = (uint8_t)((s->sub().color + 8 + dir) % 8);
        s->commit(T::save());
    }
    int id_;
    int i_name_, i_code_, i_room_, i_col_, i_del_;
};

// ------------------------------------------------------------------------------------------ subjects list
class SubjectsList : public ChipList {
public:
    SubjectsList() : ChipList("Subjects", T::kMaxSubjects + 1)
    {
        static const KeyHint h[] = {{"ENTER", "edit"}, {"DEL", "delete"}};
        set_hints(h, 2);
        rebuild();
    }

protected:
    void rebuild() override
    {
        T::Data &d = T::data();
        int keep = sel_;
        clear_items();
        for (int i = 0; i < T::kMaxSubjects; i++) {
            if (!d.subjects[i].used) continue;
            ids_[n_] = (int8_t)i;
            add_item(d.subjects[i].name, d.subjects[i].code, d.subjects[i].color, IconId::None);
        }
        nsub_ = n_;
        if (nsub_ < T::kMaxSubjects) add_item("New subject", nullptr, -1, IconId::Plus);
        select(keep);
    }
    void activate(int i) override
    {
        if (i < nsub_) {
            push(new SubjectEditor(ids_[i]));
        } else {
            ask_text("New subject", "", T::kNameLen,
                     [](void *, const char *t) {
                         char nm[48];
                         copy(nm, sizeof nm, t);
                         T::sanitize(nm, T::kNameLen);
                         if (!nm[0]) return;
                         int id = T::add_subject(nm);
                         if (id < 0) {
                             toast("All 24 subjects are used");
                             return;
                         }
                         push(new SubjectEditor(id));
                     },
                     nullptr, "e.g. History");
        }
    }
    bool extra_key(const KeyEvent &e) override
    {
        if (!e.down() || e.key != K_DEL) return false;
        if (sel_ < nsub_) confirm_delete(ids_[sel_], false);
        return true;
    }

private:
    int8_t ids_[T::kMaxSubjects + 1];
    int nsub_ = 0;
};

// ------------------------------------------------------------------------------------------ cell picker
class SubjectPicker : public ChipList {
public:
    SubjectPicker(int day, int period) : ChipList("Lesson", T::kMaxSubjects + 2), day_(day), per_(period)
    {
        char tm[12];
        fmt_min(T::data().periods[period].start, tm, sizeof tm);
        snprintf(title_, sizeof title_, "%s %s", kDayAbb[day], tm);
        static const KeyHint h[] = {{"ENTER", "pick"}, {"R", "room"}};
        set_hints(h, 2);
        build();
        int cur = T::data().lessons[day][period].subject;
        int at = 0;
        for (int i = 0; i < nsub_; i++)
            if (ids_[i] == cur) at = i;
        select(at);
    }

protected:
    void activate(int i) override
    {
        T::Data &d = T::data();
        if (i < nsub_) {
            int id = ids_[i];
            const T::Lesson &l = d.lessons[day_][per_];
            char room[16] = "";
            if (l.subject == id) copy(room, sizeof room, l.room);
            finish(T::set_lesson(day_, per_, id, room));
        } else if (i == nsub_) {
            ask_text("New subject", "", T::kNameLen,
                     [](void *c, const char *t) {
                         auto *s = (SubjectPicker *)c;
                         char nm[48];
                         copy(nm, sizeof nm, t);
                         T::sanitize(nm, T::kNameLen);
                         if (!nm[0]) return;
                         int id = T::add_subject(nm);
                         if (id < 0) {
                             toast("All 24 subjects are used");
                             return;
                         }
                         s->finish(T::set_lesson(s->day_, s->per_, id, ""));
                     },
                     this, "e.g. History");
        } else {
            finish(T::set_lesson(day_, per_, T::kNone, ""));
        }
    }
    bool extra_key(const KeyEvent &e) override
    {
        if (!e.down() || e.key != 'r' || (e.mods & (MOD_CTRL | MOD_ALT | MOD_FN))) return false;
        if (sel_ >= nsub_) return true;
        T::Data &d = T::data();
        room_id_ = ids_[sel_];
        const T::Lesson &l = d.lessons[day_][per_];
        const char *init = (l.subject == room_id_ && l.room[0]) ? l.room : d.subjects[room_id_].room;
        ask_text("Room for this lesson", init, T::kRoomLen,
                 [](void *c, const char *t) {
                     auto *s = (SubjectPicker *)c;
                     s->finish(T::set_lesson(s->day_, s->per_, s->room_id_, t));
                 },
                 this, "blank = usual room");
        return true;
    }

private:
    void build()
    {
        T::Data &d = T::data();
        clear_items();
        for (int i = 0; i < T::kMaxSubjects; i++) {
            if (!d.subjects[i].used) continue;
            ids_[n_] = (int8_t)i;
            add_item(d.subjects[i].name, d.subjects[i].code, d.subjects[i].color, IconId::None);
        }
        nsub_ = n_;
        add_item("New subject\xE2\x80\xA6", nullptr, -1, IconId::Plus);
        add_item("Free period", nullptr, -1, IconId::Cross);
    }
    void finish(bool ok)
    {
        if (!ok) toast_save_failed();
        pop();  // deletes this
    }
    int day_, per_, room_id_ = 0, nsub_ = 0;
    int8_t ids_[T::kMaxSubjects + 2];
};

// ------------------------------------------------------------------------------------------ bell times
class BellTimes : public ListScreen {
public:
    BellTimes() : ListScreen("Bell times", T::kMaxPeriods + 1)
    {
        set_callbacks(this, on_select);
        rebuild();
    }
    void enter() override { rebuild(); }
    bool key(const KeyEvent &e) override
    {
        if (e.down() && (e.key == K_DEL || e.key == 'x') && !(e.mods & (MOD_CTRL | MOD_ALT))) {
            remove_selected();
            return true;
        }
        return ListScreen::key(e);
    }

private:
    void rebuild()
    {
        T::Data &d = T::data();
        int keep = selected();
        clear();
        for (int i = 0; i < d.nperiods; i++) {
            char a[12], b[12];
            fmt_min(d.periods[i].start, a, sizeof a, true);
            fmt_min(d.periods[i].end, b, sizeof b, true);
            snprintf(labels_[i], sizeof labels_[i], "Period %d", i + 1);
            snprintf(vals_[i], sizeof vals_[i], "%s-%s", a, b);
            add(labels_[i], ItemKind::Action, IconId::Clock, vals_[i]);
        }
        if (d.nperiods < T::kMaxPeriods) add("Add period", ItemKind::Action, IconId::Plus, "DEL removes");
        set_selected(keep < count() ? keep : count() - 1);
    }
    void remove_selected()
    {
        T::Data &d = T::data();
        int i = selected();
        if (i >= d.nperiods) return;
        if (d.nperiods <= 1) {
            toast("Keep at least one period");
            return;
        }
        int used = 0;
        for (auto &day : d.lessons) used += day[i].subject != T::kNone ? 1 : 0;
        del_idx_ = i;
        if (!used) {
            do_remove();
            return;
        }
        char msg[64], ttl[32];
        snprintf(ttl, sizeof ttl, "Remove period %d?", i + 1);
        snprintf(msg, sizeof msg, "%d %s will be removed.", used, used == 1 ? "lesson" : "lessons");
        static const char *const b[] = {"Cancel", "Remove"};
        push(new DialogScreen(ttl, msg, b, 2,
                              [](void *c, int ch) {
                                  if (ch == 1) ((BellTimes *)c)->do_remove();
                              },
                              this, 0));
    }
    void do_remove()
    {
        if (!T::remove_period(del_idx_)) toast_save_failed();
        else toast("Period removed");
        rebuild();
    }
    void edit(int i)
    {
        edit_ = i;
        T::Data &d = T::data();
        char title[32];
        snprintf(title, sizeof title, "Period %d starts", i + 1);
        push(new TimePickerScreen(title, d.periods[i].start / 60, d.periods[i].start % 60,
                                  [](void *c, int h, int m) {
                                      auto *s = (BellTimes *)c;
                                      s->new_start_ = h * 60 + m;
                                      T::Data &d = T::data();
                                      int dur = d.periods[s->edit_].end - d.periods[s->edit_].start;
                                      if (dur <= 0) dur = 60;
                                      int e = s->new_start_ + dur;
                                      if (e > 24 * 60 - 1) e = 24 * 60 - 1;
                                      char t2[32];
                                      snprintf(t2, sizeof t2, "Period %d ends", s->edit_ + 1);
                                      push(new TimePickerScreen(t2, e / 60, e % 60,
                                                                [](void *c, int h, int m) {
                                                                    auto *s = (BellTimes *)c;
                                                                    int en = h * 60 + m;
                                                                    if (en <= s->new_start_) {
                                                                        toast("The end must be after the start");
                                                                        return;
                                                                    }
                                                                    if (!T::set_period(s->edit_, s->new_start_, en)) toast_save_failed();
                                                                    s->rebuild();
                                                                },
                                                                nullptr, s, 5));
                                  },
                                  nullptr, this, 5));
    }
    static void on_select(void *c, int i)
    {
        auto *s = (BellTimes *)c;
        T::Data &d = T::data();
        if (i < d.nperiods) {
            s->edit(i);
            return;
        }
        if (T::add_period()) {
            s->rebuild();
            s->edit(T::data().nperiods - 1);
        }
    }
    char labels_[T::kMaxPeriods][12];
    char vals_[T::kMaxPeriods][26];
    int edit_ = 0, new_start_ = 0, del_idx_ = 0;
};

// ------------------------------------------------------------------------------------------ setup
class Setup : public ListScreen {
public:
    Setup() : ListScreen("Timetable setup", 5)
    {
        i_bell_ = add_submenu("Bell times", IconId::Clock);
        i_subj_ = add_submenu("Subjects", IconId::Edit);
        i_sat_ = add_toggle("Saturday lessons", T::data().saturday != 0, IconId::Sun);
        i_clear_ = add("Clear timetable", ItemKind::Action, IconId::Trash);
        set_callbacks(this, on_select, on_toggle);
        refresh();
    }
    void enter() override { refresh(); }

private:
    void refresh()
    {
        T::Data &d = T::data();
        snprintf(bell_, sizeof bell_, "%d periods", d.nperiods);
        snprintf(subj_, sizeof subj_, "%d", T::subject_count(d));
        set_value(i_bell_, bell_);
        set_value(i_subj_, subj_);
    }
    static void on_select(void *c, int i)
    {
        auto *s = (Setup *)c;
        if (i == s->i_bell_) {
            open_bell_times();
        } else if (i == s->i_subj_) {
            open_subjects();
        } else if (i == s->i_clear_) {
            static const char *const b[] = {"Cancel", "Clear all"};
            push(new DialogScreen("Clear timetable?", "Erases lessons, subjects and bell times.", b, 2,
                                  [](void *, int ch) {
                                      if (ch != 1) return;
                                      T::clear_all();
                                      pop();  // leave setup; the main screen shows the welcome page again
                                      toast("Timetable cleared");
                                  },
                                  nullptr, 0));
        }
    }
    static void on_toggle(void *, int, bool on)
    {
        if (!T::set_saturday(on)) toast_save_failed();
    }
    int i_bell_, i_subj_, i_sat_, i_clear_;
    char bell_[24], subj_[16];
};

}  // namespace

// ------------------------------------------------------------------------------------------ public helpers
bool bold() { return theme().icons == IconStyle::Solid; }

static const uint32_t kPal[8] = {0x3E7CB1, 0x2F9488, 0x5E9E4A, 0xC2922B, 0xD0713C, 0xC4504F, 0x8B65BC, 0xB65F8F};
static const char *const kColNames[8] = {"Blue", "Teal", "Green", "Amber", "Orange", "Red", "Violet", "Rose"};
Color pal(int i) { return hex(kPal[i & 7]); }
Color pal_text(int i) { return mix(pal(i), theme().text, bold() ? 40 : 70); }
Color pal_tint(int i) { return mix(theme().surface, pal(i), bold() ? 120 : 105); }
const char *colour_name(int i) { return kColNames[i & 7]; }
const char *const kDayName[7] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
const char *const kDayAbb[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

void copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (cap == 0) return;
    if (src)
        for (; i + 1 < cap && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

void fmt_min(int m, char *out, size_t cap, bool pad)
{
    int h = (m / 60) % 24, mi = m % 60;
    if (settings::get_i("h24", 1)) {
        snprintf(out, cap, pad ? "%02d:%02d" : "%d:%02d", h, mi);
    } else {
        int h12 = h % 12 ? h % 12 : 12;
        snprintf(out, cap, "%d:%02d", h12, mi);
    }
}

void fmt_dur(int m, char *out, size_t cap)
{
    if (m < 1) m = 1;
    if (m < 60) snprintf(out, cap, "%d min", m);
    else if (m % 60 == 0) snprintf(out, cap, "%d h", m / 60);
    else snprintf(out, cap, "%d h %d min", m / 60, m % 60);
}

void open_picker(int day, int period) { push(new SubjectPicker(day, period)); }
void open_setup() { push(new Setup()); }
void open_bell_times() { push(new BellTimes()); }
void open_subjects() { push(new SubjectsList()); }

}  // namespace school::ttui
