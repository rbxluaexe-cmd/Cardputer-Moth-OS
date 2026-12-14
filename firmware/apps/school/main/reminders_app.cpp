// REMINDERS (SCHOOL): sectioned to-do / reminder list with a tick animation, quick add, editor, options.
// Data lives in jx::reminders (jx_core); the shell rings due reminders. This file: list screen, options, subtitle.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "reminders_common.h"
#include "school_apps.h"
#include "jx_widgets.h"

namespace school {
namespace rem {
using namespace jx;
using namespace jx::ui;
namespace {

inline bool bold_face(const Theme &t) { return t.icons == IconStyle::Solid; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int iround(float v) { return (int)lroundf(v); }
inline Color mixf(Color a, Color b, float t) { return mix(a, b, (uint8_t)clampf(t * 255.0f + 0.5f, 0, 255)); }

constexpr int kMaxItems = reminders::kMax + 10;
constexpr uint32_t kTickMs = 460;  // length of the check animation before the core is told

enum Kind : uint8_t { K_NOTICE, K_NEW, K_HEAD, K_ROW, K_DONEHEAD, K_CLEAR };

struct Item {
    uint8_t kind;
    uint8_t sec;
    int16_t ri;   // index into rems_ for K_ROW
    int16_t y, h;
};

const char *sec_name(Sec s)
{
    switch (s) {
        case Sec::Overdue: return "OVERDUE";
        case Sec::Today: return "TODAY";
        case Sec::Upcoming: return "UPCOMING";
        case Sec::NoDate: return "NO DATE";
        default: return "DONE";
    }
}

// Round (SCHOOL) or square (STUDIO) checkbox. p = 0 empty .. 1 ticked.
void draw_box(Canvas &c, float cx, float cy, float p, Color ring, Color fill, Color tick, Color behind, bool bd)
{
    const float R = bd ? 7.0f : 7.2f;
    if (bd) {
        int x = iround(cx - R), y = iround(cy - R), s = (int)(R * 2);
        if (p < 0.6f) c.roundRect(x, y, s, s, 2, ring, 2);
        if (p > 0) {
            float e = ease(Ease::OutBack, clampf(p / 0.5f, 0, 1));
            float h = R * e;
            c.fillRoundRect(iround(cx - h), iround(cy - h), iround(h * 2), iround(h * 2), 2, fill);
        }
    } else {
        if (p < 0.5f) c.ring(cx, cy, R, 1.5f, ring);
        if (p > 0) {
            float e = ease(Ease::OutBack, clampf(p / 0.5f, 0, 1));
            c.fillCircle(cx, cy, R * e, fill);
            if (p < 0.85f) {  // soft ripple
                float k = p / 0.85f;
                c.ring(cx, cy, R + 1.0f + k * 4.0f, 1.0f, mixf(fill, behind, k));
            }
        }
    }
    float q = clampf((p - 0.25f) / 0.6f, 0, 1);
    if (q > 0) {
        const float ax = -3.2f, ay = 0.4f, bx = -0.9f, by = 2.9f, cx2 = 3.5f, cy2 = -2.7f;
        const float l1 = 3.3f, l2 = 6.9f;
        float d = q * (l1 + l2);
        float w = bd ? 2.2f : 1.8f;
        if (d <= l1) {
            float f = d / l1;
            c.line(cx + ax, cy + ay, cx + ax + (bx - ax) * f, cy + ay + (by - ay) * f, tick, w);
        } else {
            float f = (d - l1) / l2;
            c.line(cx + ax, cy + ay, cx + bx, cy + by, tick, w);
            c.line(cx + bx, cy + by, cx + bx + (cx2 - bx) * f, cy + by + (cy2 - by) * f, tick, w);
        }
    }
}

// ---------------------------------------------------------------- options
class OptionsScreen : public ListScreen {
public:
    OptionsScreen() : ListScreen("Reminder options", 4)
    {
        i_sound_ = add_submenu("Reminder sound", IconId::Music, "");
        i_clear_ = add("Clear done", ItemKind::Action, IconId::Trash, "");
        set_callbacks(this, on_select);
    }
    void enter() override { refresh(); }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        poll_ += dt;
        if (poll_ >= 300) { poll_ = 0; refresh(); }  // e.g. after the Clear done dialog
    }

private:
    uint32_t poll_ = 0;
    void refresh()
    {
        char cur[64], nm[24];
        settings::get_s(kRingKey, cur, sizeof cur, kRingDefault);
        sound::display_name(cur, nm, sizeof nm);
        set_value(i_sound_, nm);
        int d = 0;
        for (int i = 0; i < reminders::count(); i++) d += reminders::get(i).done;
        char v[16];
        if (d) snprintf(v, sizeof v, "%d done", d);
        else snprintf(v, sizeof v, "None");
        set_value(i_clear_, v);
    }
    static void on_select(void *c, int i)
    {
        auto *s = (OptionsScreen *)c;
        if (i == s->i_sound_) {
            char cur[64];
            settings::get_s(kRingKey, cur, sizeof cur, kRingDefault);
            push(make_sound_picker(cur,
                                   [](void *c, const char *rt) {
                                       settings::set_s(kRingKey, rt);
                                       ((OptionsScreen *)c)->refresh();
                                       toast("Sound saved");
                                   },
                                   s));
        } else if (i == s->i_clear_) {
            confirm_clear_done();
        }
    }
    int i_sound_, i_clear_;

public:
    static void confirm_clear_done()
    {
        int d = 0;
        for (int i = 0; i < reminders::count(); i++) d += reminders::get(i).done;
        if (!d) { toast("Nothing to clear"); return; }
        static const char *const b[] = {"Cancel", "Clear"};
        char msg[48];
        snprintf(msg, sizeof msg, d == 1 ? "1 done reminder will be deleted." : "%d done reminders will be deleted.", d);
        push(new DialogScreen("Clear done?", msg, b, 2,
                              [](void *, int ch) {
                                  if (ch != 1) return;
                                  int n = reminders::remove_done();
                                  char m[32];
                                  snprintf(m, sizeof m, n == 1 ? "1 cleared" : "%d cleared", n);
                                  toast(m);
                              },
                              nullptr, 0));
    }
};

// ---------------------------------------------------------------- the list
class RemList : public Screen {
public:
    RemList()
    {
        rebuild(0, 0, true);
        snap_view();
    }
    ~RemList() override { commit_tick(); }

    const char *title() const override { return "Reminders"; }
    void enter() override { rebuild(0, 0, false); }
    bool animating() const override { return moving_ || tick_id_; }

    void update(uint32_t dt) override
    {
        poll_ms_ += dt;
        if (poll_ms_ >= 400) {
            poll_ms_ = 0;
            if (signature() != sig_) rebuild(0, 0, false);
        }
        bool mv = false;
        if (tick_id_) {
            tick_t_ += dt;
            mv = true;
            if (tick_t_ >= kTickMs) commit_tick();
        }
        float k = 1.0f - expf(-(float)dt / 75.0f);
        mv |= approach(hl_y_, target_hl_y(), k);
        mv |= approach(hl_h_, target_hl_h(), k);
        mv |= approach(scroll_, scroll_to_, k);
        if (mv || moving_) invalidate();
        moving_ = mv;
    }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        Nav nv = nav_rep(e, false);
        bool page = (e.mods & MOD_SHIFT) != 0;
        switch (nv) {
            case Nav::Up: step_sel(-1, page); return true;
            case Nav::Down: step_sel(+1, page); return true;
            case Nav::Left:
                if (cur_kind() == K_DONEHEAD && done_open_) toggle_done_open();
                return true;
            case Nav::Right:
                if (cur_kind() == K_DONEHEAD && !done_open_) toggle_done_open();
                return true;
            case Nav::Ok: activate(); return true;
            case Nav::Back: pop(); return true;
            case Nav::Tab: commit_tick(); push(new OptionsScreen()); return true;
            default: break;
        }
        if (!(e.flags & KF_DOWN)) return false;
        if (e.key == K_DEL) { ask_delete(); return true; }
        if (e.ch == ' ' && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) { toggle_row(); return true; }
        if (e.ch > ' ' && e.ch < 127 && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
            char init[2] = {e.ch, 0};
            start_new(init);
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
        if (empty_state_) draw_empty(c, a);
        else draw_items(c, a, th, bd);
        c.popClip();
    }

private:
    // ----- model
    Reminder rems_[reminders::kMax];
    Sec secs_[reminders::kMax];
    int nrem_ = 0;
    Item it_[kMaxItems];
    int n_ = 0, sel_ = 0;
    int total_h_ = 0;
    int ndone_ = 0;
    bool done_open_ = false, failed_ = false, empty_state_ = false;
    uint32_t sig_ = 0, poll_ms_ = 0;
    float scroll_ = 0, scroll_to_ = 0, hl_y_ = 0, hl_h_ = 24;
    bool moving_ = false;
    uint32_t tick_id_ = 0, tick_t_ = 0;
    uint32_t del_id_ = 0;

    static bool approach(float &v, float to, float k)
    {
        float d = to - v;
        if (fabsf(d) < 0.4f) { bool ch = v != to; v = to; return ch; }
        v += d * k;
        return true;
    }

    int cur_kind() const { return (n_ > 0 && sel_ >= 0 && sel_ < n_) ? it_[sel_].kind : -1; }
    uint32_t cur_id() const { return cur_kind() == K_ROW ? rems_[it_[sel_].ri].id : 0; }
    static bool selectable(uint8_t k) { return k != K_HEAD && k != K_NOTICE; }
    float target_hl_y() const { return n_ ? (float)it_[sel_].y : 0.0f; }
    float target_hl_h() const { return n_ ? (float)it_[sel_].h : 24.0f; }
    void snap_view()
    {
        hl_y_ = target_hl_y();
        hl_h_ = target_hl_h();
        scroll_ = scroll_to_;
    }

    uint32_t signature() const
    {
        uint32_t h = 2166136261u;
        auto mixin = [&h](uint32_t v) { h = (h ^ v) * 16777619u; };
        int n = reminders::count();
        mixin((uint32_t)n);
        for (int i = 0; i < n; i++) {
            Reminder r = reminders::get(i);
            mixin(r.id);
            mixin((uint32_t)r.when);
            mixin((uint32_t)(r.done | (r.rung << 1) | (r.repeat << 2)));
            mixin(r.text[0] | (r.text[1] << 8) | (r.text[2] << 16));
        }
        mixin(reminders::load_failed());
        mixin(clock::valid());
        mixin((uint32_t)(clock::now() / 60));
        return h;
    }

    // Rebuilds the item list. Selection: by `select_id` if given, else the current row/kind, else `fallback_idx`.
    void rebuild(uint32_t select_id, int fallback_idx, bool first)
    {
        uint8_t keep_kind = (uint8_t)cur_kind();
        uint32_t keep_id = cur_id();
        int keep_idx = sel_;
        if (select_id) { keep_id = select_id; keep_kind = K_ROW; }
        if (fallback_idx > 0) keep_idx = fallback_idx;

        bool valid = clock::valid();
        time_t now = clock::now(), eod = valid ? end_of_day(now) : 0;
        nrem_ = reminders::count();
        if (nrem_ > reminders::kMax) nrem_ = reminders::kMax;
        ndone_ = 0;
        for (int i = 0; i < nrem_; i++) {
            rems_[i] = reminders::get(i);
            secs_[i] = section_of(rems_[i], now, eod, valid);
            if (rems_[i].done) ndone_++;
        }
        failed_ = reminders::load_failed();
        empty_state_ = nrem_ == 0 && !failed_;

        const Theme &th = theme();
        n_ = 0;
        int y = 3;
        auto put = [&](uint8_t kind, uint8_t sec, int ri, int h) {
            if (n_ >= kMaxItems) return;
            it_[n_++] = Item{kind, sec, (int16_t)ri, (int16_t)y, (int16_t)h};
            y += h;
        };
        const int h1 = 24, hhead = 17;
        const int h2 = row2_h(th);
        if (failed_) put(K_NOTICE, 0, 0, 46);
        put(K_NEW, 0, 0, 26);
        static const Sec order[] = {Sec::Overdue, Sec::Today, Sec::Upcoming, Sec::NoDate};
        for (Sec s : order) {
            bool any = false;
            for (int i = 0; i < nrem_; i++) {
                if (secs_[i] != s) continue;
                if (!any) { put(K_HEAD, (uint8_t)s, 0, hhead); any = true; }
                put(K_ROW, (uint8_t)s, i, rems_[i].when ? h2 : h1);
            }
        }
        if (ndone_) {
            put(K_DONEHEAD, (uint8_t)Sec::Done, 0, h1);
            if (done_open_) {
                for (int i = 0; i < nrem_; i++)
                    if (secs_[i] == Sec::Done) put(K_ROW, (uint8_t)Sec::Done, i, h1 - 2);
                put(K_CLEAR, 0, 0, h1);
            }
        }
        total_h_ = y + 4;

        // restore the selection
        int found = -1;
        if (keep_kind == K_ROW && keep_id) {
            for (int i = 0; i < n_; i++)
                if (it_[i].kind == K_ROW && rems_[it_[i].ri].id == keep_id) { found = i; break; }
        } else if (keep_kind == K_NEW || keep_kind == K_DONEHEAD || keep_kind == K_CLEAR) {
            for (int i = 0; i < n_; i++)
                if (it_[i].kind == keep_kind) { found = i; break; }
        }
        if (found < 0 && !first) {
            found = keep_idx < n_ ? keep_idx : n_ - 1;
            while (found > 0 && !selectable(it_[found].kind)) found--;
        }
        if (found < 0) {
            found = 0;
            while (found < n_ - 1 && !selectable(it_[found].kind)) found++;
        }
        sel_ = found;
        sig_ = signature();
        ensure_visible();
        if (first) snap_view();
        invalidate();
    }

    static int row2_h(const Theme &th)
    {
        // text line + due line; see draw_items for the baselines
        return 3 + th.f_body->ascent + 19;
    }

    void ensure_visible()
    {
        if (!n_) return;
        int top = it_[sel_].y, bot = top + it_[sel_].h;
        if (sel_ > 0 && it_[sel_ - 1].kind == K_HEAD) top = it_[sel_ - 1].y;
        bool first = true;
        for (int i = 0; i < sel_; i++)
            if (selectable(it_[i].kind)) first = false;
        if (first) top = 0;
        int view = view_h_;
        float s = scroll_to_;
        if (top < s) s = (float)top;
        if (bot + 3 > s + view) s = (float)(bot + 3 - view);
        float mx = (float)(total_h_ - view);
        if (s > mx) s = mx;
        if (s < 0) s = 0;
        scroll_to_ = s;
    }
    int view_h_ = 119;

    void step_sel(int dir, bool page)
    {
        if (!n_) return;
        int cnt = page ? 3 : 1;
        int i = sel_;
        for (int k = 0; k < cnt; k++) {
            int j = i;
            do {
                j += dir;
                if (j < 0) j = n_ - 1;
                if (j >= n_) j = 0;
            } while (!selectable(it_[j].kind) && j != i);
            i = j;
        }
        sel_ = i;
        ensure_visible();
        invalidate();
        sound::blip(sound::Blip::Move);
    }

    void toggle_done_open()
    {
        commit_tick();
        done_open_ = !done_open_;
        rebuild(0, 0, false);
    }

    // ----- actions
    void activate()
    {
        switch (cur_kind()) {
            case K_NEW: start_new(nullptr); break;
            case K_ROW: {
                commit_tick();
                uint32_t id = rems_[it_[sel_].ri].id;
                if (reminders::find(id) >= 0) push(make_editor(id));
                break;
            }
            case K_DONEHEAD: toggle_done_open(); break;
            case K_CLEAR: commit_tick(); OptionsScreen::confirm_clear_done(); break;
            default: break;
        }
    }

    void start_new(const char *initial)
    {
        commit_tick();
        if (reminders::count() >= reminders::kMax) {
            toast("The list is full (48)");
            return;
        }
        push(new TextInputScreen("New reminder", initial, kTextMax,
                                 [](void *c, const char *t) { ((RemList *)c)->added(t); }, nullptr, this, false,
                                 "e.g. Hand in essay"));
    }

    void added(const char *t)
    {
        while (*t == ' ') t++;
        if (!*t) return;
        Reminder r = {};
        strncpy(r.text, t, sizeof r.text - 1);
        size_t n = strlen(r.text);
        while (n && r.text[n - 1] == ' ') r.text[--n] = 0;
        uint32_t id = reminders::add(r);
        if (!id) { toast("Could not save: storage is full"); return; }
        sound::blip(sound::Blip::Select);
        toast("Added. ENTER to set a date");
        rebuild(id, 0, false);
    }

    void toggle_row()
    {
        if (cur_kind() != K_ROW) return;
        const Reminder &r = rems_[it_[sel_].ri];
        if (tick_id_ == r.id) return;
        if (tick_id_) commit_tick();
        if (r.done) {
            uint32_t id = r.id;
            reminders::set_done(id, false);
            sound::blip(sound::Blip::Toggle);
            toast("Back on your list");
            rebuild(id, 0, false);
            return;
        }
        tick_id_ = r.id;
        tick_t_ = 0;
        sound::blip(sound::Blip::Select);
        invalidate();
    }

    void commit_tick()
    {
        if (!tick_id_) return;
        uint32_t id = tick_id_;
        tick_id_ = 0;
        int idx = reminders::find(id);
        if (idx < 0) return;
        Reminder r = reminders::get(idx);
        bool rep = r.repeat && r.when;
        bool was_sel = cur_id() == id;
        reminders::set_done(id, true);
        if (rep) {
            int j = reminders::find(id);
            if (j >= 0) {
                char d[32], m[48];
                day_text(reminders::get(j).when, d, sizeof d);
                snprintf(m, sizeof m, "Next: %s", d);
                toast(m);
            }
        }
        if (was_sel) rebuild(0, sel_, false);
        else rebuild(0, 0, false);
    }

    void ask_delete()
    {
        if (cur_kind() != K_ROW) return;
        commit_tick();
        del_id_ = rems_[it_[sel_].ri].id;
        static const char *const b[] = {"Cancel", "Delete"};
        push(new DialogScreen("Delete reminder?", rems_[it_[sel_].ri].text, b, 2,
                              [](void *c, int ch) {
                                  if (ch != 1) return;
                                  auto *s = (RemList *)c;
                                  reminders::remove(s->del_id_);
                                  toast("Deleted");
                                  s->rebuild(0, s->sel_, false);
                              },
                              this, 0));
    }

    // ----- drawing
    void draw_empty(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const bool bd = bold_face(th);
        float cx = a.x + a.w / 2.0f, cy = a.y + 30.0f;
        if (bd) {
            c.fillRoundRect((int)cx - 20, (int)cy - 20, 40, 40, 4, th.accent);
            icon(c, IconId::Reminder, cx, cy, 26, th.on_accent, th.icons, 0, th.accent);
        } else {
            c.fillCircle(cx, cy, 22, mixf(th.bg, th.accent, 0.16f));
            c.ring(cx, cy, 22, 1.5f, mixf(th.bg, th.accent, 0.5f));
            icon(c, IconId::Reminder, cx, cy, 26, th.accent, th.icons, 0, mixf(th.bg, th.accent, 0.16f));
        }
        c.text(*th.f_bold, a.x + a.w / 2, a.y + 55, "Nothing to remember", th.text, Align::Center);
        c.text(*th.f_small, a.x + a.w / 2, a.y + 74, "Just start typing to add a to-do", th.text_dim, Align::Center);
        static const KeyHint hints[] = {{"ENTER", "new"}, {"TAB", "options"}};
        draw_key_hints(c, a, a.y + 98, hints, 2);
    }

    void draw_items(Canvas &c, Rect a, const Theme &th, bool bd)
    {
        const int L = a.x + 5, R = a.x + a.w - 11;
        const int scr = iround(scroll_);
        const Font &fb = *th.f_body;
        const int hy = a.y + iround(hl_y_) - scr, hh = iround(hl_h_);
        const int cw = R - L;

        // selection card
        if (n_) {
            if (bd) {
                const float x = (float)L, y = (float)hy, w = (float)cw, h = (float)hh;
                const float cut = 5, p[] = {x, y, x + w - cut, y, x + w, y + cut, x + w, y + h, x + cut, y + h, x, y + h - cut};
                c.fillPolygon(p, 6, th.accent);
                c.fillRect(L, hy + 4, 3, hh - 8, th.accent2);
            } else {
                c.fillRoundRect(L, hy + 2, cw, hh - 1, th.radius, mixf(th.bg, th.line, 0.55f));
                c.fillRoundRect(L, hy, cw, hh - 1, th.radius, th.surface);
                c.roundRect(L, hy, cw, hh - 1, th.radius, th.line, 1);
                c.fillRoundRect(L + 3, hy + 6, 3, hh - 13, 1, th.accent);
            }
        }

        for (int i = 0; i < n_; i++) {
            const Item &it = it_[i];
            int y = a.y + it.y - scr;
            if (y + it.h < a.y || y > a.y + a.h) continue;
            float sel = n_ ? 1.0f - clampf(fabsf((float)it.y - hl_y_) / 18.0f, 0, 1) : 0.0f;
            if (!selectable(it.kind)) sel = 0;
            Color ink = bd ? mixf(th.text, th.on_accent, sel) : th.text;
            Color dim = bd ? mixf(th.text_dim, th.on_accent, sel * 0.85f) : th.text_dim;
            Color under = bd ? mixf(th.bg, th.accent, sel) : mixf(th.bg, th.surface, sel);
            Color ring = bd ? mixf(th.text_dim, th.on_accent, sel) : mixf(th.text_dim, th.accent, sel);
            const int tx = L + 34;
            switch (it.kind) {
                case K_NOTICE: draw_notice(c, Rect{(int16_t)L, (int16_t)y, (int16_t)cw, (int16_t)(it.h - 4)}, th, bd); break;
                case K_NEW: {
                    float cx = (float)(L + 18), cy = y + it.h / 2.0f;
                    Color pc = bd ? mixf(th.accent2, th.on_accent, sel) : th.accent;
                    if (bd) {
                        c.roundRect((int)(cx - 7), (int)(cy - 7), 14, 14, 2, pc, 2);
                    } else {
                        c.ring(cx, cy, 7.2f, 1.5f, pc);
                    }
                    c.line(cx - 3, cy, cx + 3, cy, pc, bd ? 2.0f : 1.5f);
                    c.line(cx, cy - 3, cx, cy + 3, pc, bd ? 2.0f : 1.5f);
                    int hx = R - 6;
                    if (sel > 0.5f) {  // key cap, label in the row's own ink (readable on the STUDIO highlight too)
                        int lw = Canvas::textWidth(*th.f_small, "options");
                        int w = key_hint_width("TAB", nullptr);
                        c.text(*th.f_small, hx - lw, y + (it.h - th.f_small->line_height) / 2, "options", dim);
                        draw_key_hint(c, hx - lw - 4 - w, y + (it.h - kKeyHintH) / 2, "TAB", nullptr);
                        hx -= lw + w + 10;
                    }
                    c.textClip(fb, tx, y + (it.h - fb.line_height) / 2, hx - tx, "New reminder", bd ? ink : mixf(th.text, th.accent, 0.55f));
                    break;
                }
                case K_HEAD: draw_head(c, L, y, R, (Sec)it.sec, th, bd); break;
                case K_DONEHEAD: {
                    float cx = (float)(L + 18), cy = y + it.h / 2.0f;
                    draw_chevron(c, cx, cy, 3.4f, dim, done_open_ ? 3 : 0, bd ? 2.0f : 1.6f);
                    char b[24];
                    snprintf(b, sizeof b, "Done (%d)", ndone_);
                    c.textClip(fb, tx, y + (it.h - fb.line_height) / 2, R - tx - 6, b, dim);
                    break;
                }
                case K_CLEAR: {
                    float cx = (float)(L + 18), cy = y + it.h / 2.0f;
                    Color dc = bd ? mixf(th.danger, th.on_accent, sel) : th.danger;
                    icon(c, IconId::Trash, cx, cy, 14, dc, th.icons, 0, under);
                    c.textClip(fb, tx, y + (it.h - fb.line_height) / 2, R - tx - 6, "Clear done", bd ? ink : dc);
                    break;
                }
                case K_ROW: draw_row(c, it, y, L, R, tx, sel, ink, dim, ring, under, th, bd); break;
                default: break;
            }
        }

        // scroll indicator
        if (total_h_ > a.h) {
            int trk_y = a.y + 5, trk_h = a.h - 10;
            int th_h = trk_h * a.h / total_h_;
            if (th_h < 10) th_h = 10;
            float f = scroll_ / (float)(total_h_ - a.h);
            int ty = trk_y + iround((trk_h - th_h) * clampf(f, 0, 1));
            int x = a.x + a.w - (bd ? 6 : 8);
            if (bd) c.fillRect(x, ty, 3, th_h, th.accent2);
            else {
                c.vline(x + 1, trk_y, trk_h, th.line);
                c.fillRoundRect(x, ty, 3, th_h, 1, th.accent);
            }
        }
    }

    void draw_notice(Canvas &c, Rect r, const Theme &th, bool bd)
    {
        Color col = bd ? th.warn : mixf(th.warn, th.text, 0.35f);
        c.fillRoundRect(r.x, r.y, r.w, r.h, th.radius, mixf(th.bg, th.warn, 0.14f));
        c.roundRect(r.x, r.y, r.w, r.h, th.radius, th.warn, 1);
        c.textBox(*th.f_small, Rect{(int16_t)(r.x + 8), (int16_t)(r.y + 5), (int16_t)(r.w - 16), (int16_t)(r.h - 8)},
                  "Reminders file is damaged. New reminders will replace it.", col);
    }

    void draw_head(Canvas &c, int L, int y, int R, Sec s, const Theme &th, bool bd)
    {
        int n = 0;
        for (int i = 0; i < nrem_; i++) n += secs_[i] == s;
        const Font &fs = *th.f_small;
        bool od = s == Sec::Overdue;
        const char *name = sec_name(s);
        int tw = Canvas::textWidth(fs, name);
        int ty = y + (17 - fs.line_height) / 2 + 1;
        int x = L + 3;
        if (bd) {
            Color tag = od ? th.warn : th.accent2;
            c.fillRect(x, y + 2, tw + 10, 14, tag);
            c.text(fs, x + 5, ty, name, th.bg);
            x += tw + 10;
        } else {
            Color col = od ? mixf(th.warn, th.text, 0.4f) : th.accent;
            c.text(fs, x, ty, name, col);
            x += tw;
        }
        char cnt[8];
        snprintf(cnt, sizeof cnt, "%d", n);
        int cw = Canvas::textWidth(fs, cnt);
        c.text(fs, R - 2, ty, cnt, th.text_dim, Align::Right);
        c.hline(x + 6, y + 9, R - cw - 8 - (x + 6), od && !bd ? mixf(th.line, th.warn, 0.5f) : th.line);
    }

    void draw_row(Canvas &c, const Item &it, int y, int L, int R, int tx, float sel, Color ink, Color dim, Color ring,
                  Color under, const Theme &th, bool bd)
    {
        const Reminder &r = rems_[it.ri];
        const Font &fb = *th.f_body, &fs = *th.f_small;
        const bool two = r.when && !r.done;
        const bool overdue = secs_[it.ri] == Sec::Overdue;
        const bool ticking = tick_id_ == r.id;
        float p = r.done ? 1.0f : 0.0f;
        if (ticking) p = clampf((float)tick_t_ / (float)kTickMs, 0, 1);
        int ty = two ? y + 3 : y + (it.h - fb.line_height) / 2;
        float cy = two ? y + 3 + fb.line_height / 2.0f : y + it.h / 2.0f;
        Color rc = overdue ? (bd ? mixf(th.warn, th.on_accent, sel) : th.warn) : ring;
        Color fill = bd ? mixf(th.accent2, th.on_accent, sel) : th.accent;
        Color tick = bd ? (sel > 0.5f ? th.accent : th.bg) : th.on_accent;
        draw_box(c, (float)(L + 18), cy, p, rc, r.done && !ticking ? (bd ? mixf(th.text_dim, th.on_accent, sel) : mixf(th.text_dim, th.accent, 0.5f)) : fill,
                 tick, under, bd);

        int maxw = R - 6 - tx;
        Color tcol = (r.done || p > 0.6f) ? dim : ink;
        // a long reminder: the selected row scrolls it, the others fade its end (never "...")
        const bool focus = sel > 0.5f;
        int w = focus ? draw_marquee(c, fb, tx, ty, maxw, r.text, tcol) : c.textClip(fb, tx, ty, maxw, r.text, tcol);
        if (p > 0.3f) {  // strike-through grows from the left
            float k = r.done ? 1.0f : clampf((p - 0.3f) / 0.5f, 0, 1);
            int sw = iround(w * k);
            c.hline(tx, ty + fb.ascent - fb.size / 3, sw, tcol);
            if (bd) c.hline(tx, ty + fb.ascent - fb.size / 3 + 1, sw, tcol);
        }
        if (two) {
            char d[64];
            due_text(r, d, sizeof d);
            int dy = ty + fb.ascent + 13 - fs.ascent;
            Color dc = overdue ? (bd ? mixf(th.warn, th.on_accent, sel) : mixf(th.warn, th.text, 0.42f)) : dim;
            if (focus) draw_marquee(c, fs, tx, dy, maxw, d, dc);
            else c.textClip(fs, tx, dy, maxw, d, dc);
        }
    }
};

}  // namespace
}  // namespace rem

jx::ui::Screen *make_reminders() { return new rem::RemList(); }

void reminders_subtitle(char *out, size_t cap)
{
    using namespace jx;
    if (reminders::load_failed()) { snprintf(out, cap, "File damaged"); return; }
    int n = reminders::count();
    if (n == 0) { snprintf(out, cap, "Add a reminder"); return; }
    bool valid = clock::valid();
    time_t now = clock::now();
    time_t eod = valid ? rem::end_of_day(now) : 0;
    int overdue = 0, today = 0, timed = 0;
    for (int i = 0; i < n; i++) {
        reminders::Reminder r = reminders::get(i);
        if (r.done || !r.when) continue;
        timed++;
        if (!valid) continue;
        if (r.rung || r.when <= now) overdue++;
        else if (r.when <= eod) today++;
    }
    if (timed && !valid) snprintf(out, cap, "Set the clock first");
    else if (overdue && today) snprintf(out, cap, "%d overdue, %d today", overdue, today);
    else if (overdue) snprintf(out, cap, "%d overdue", overdue);
    else if (today) snprintf(out, cap, "%d due today", today);
    else snprintf(out, cap, "Nothing due");
}

}  // namespace school
