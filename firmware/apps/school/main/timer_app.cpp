// Timer app: countdown, stopwatch and pomodoro in one screen with a tab bar.
//
// The countdown itself lives in jx::timer (jx_core): it keeps running outside the app and the SHELL rings it.
// This file is only the UI plus the stopwatch, which is app-level state kept in settings blob "tmr_sw"
// (start time from clock::now_ms(), accumulated ms, running flag, laps) so it keeps running while the app is
// closed and across restarts.
//
// Settings keys: tmr_ring (ringtone, default built-in:chime, read by the shell), tmr_sw (stopwatch blob),
// tmr_mode (last tab), tmr_last (last countdown seconds), tmr_lbl (countdown label).
#include <stdio.h>
#include <string.h>
#include "school_apps.h"
#include "jx_core.h"
#include "jx_widgets.h"

namespace school {
using namespace jx;
using namespace jx::ui;

namespace {

// ============================================================== helpers
constexpr int kMaxLaps = 30;
const uint8_t kPresets[8] = {1, 3, 5, 10, 15, 25, 45, 60};

void fmt_hms(uint32_t s, char *out, size_t cap, bool pad_min)
{
    uint32_t h = s / 3600, m = s / 60 % 60, sec = s % 60;
    if (h) snprintf(out, cap, "%u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)sec);
    else snprintf(out, cap, pad_min ? "%02u:%02u" : "%u:%02u", (unsigned)m, (unsigned)sec);
}

uint32_t ceil_s(uint32_t ms) { return (ms + 999) / 1000; }

// ============================================================== stopwatch state (shared with the subtitle)
struct Sw {
    uint8_t ver, running, nlaps, pad;
    int64_t start_ms;          // clock::now_ms() when it last started
    uint32_t acc_ms;           // time accumulated before the current run
    uint32_t laps[kMaxLaps];   // cumulative elapsed ms at each lap
};
Sw g_sw;
bool g_sw_loaded;

void sw_load()
{
    if (g_sw_loaded) return;
    g_sw_loaded = true;
    memset(&g_sw, 0, sizeof g_sw);
    Sw t;
    memset(&t, 0, sizeof t);
    if (settings::get_blob("tmr_sw", &t, sizeof t) && t.ver == 1 && t.nlaps <= kMaxLaps) g_sw = t;
    g_sw.ver = 1;
}
void sw_save() { settings::set_blob("tmr_sw", &g_sw, sizeof g_sw); }

uint32_t sw_elapsed()
{
    sw_load();
    int64_t e = g_sw.acc_ms;
    if (g_sw.running) {
        int64_t d = clock::now_ms() - g_sw.start_ms;
        if (d > 0) e += d;
    }
    const int64_t cap = 359999999;  // 99:59:59.99
    return (uint32_t)(e > cap ? cap : e);
}

// ============================================================== pomodoro
// Finished focus sessions are counted by the core when their ring starts (exact, also across deep sleep).
int pomo_today() { return timer::pomodoro_today(); }

// Position inside the round: how many focus sessions are done, and is the current phase a focus.
void pomo_round(int phase, int every, int *done, bool *focus)
{
    if (every < 1) every = 1;
    *focus = phase % 2 == 1;
    if (*focus) *done = (phase / 2) % every;
    else {
        int c = (phase / 2) % every;
        *done = c == 0 ? every : c;
    }
}

// ============================================================== drawing helpers
int digit_cell(const Font &f, int *colon_w)
{
    static const Font *cf;
    static int cw, cc;
    if (cf != &f) {
        cf = &f;
        cw = 0;
        char s[2] = {0, 0};
        for (char d = '0'; d <= '9'; d++) {
            s[0] = d;
            int w = Canvas::textWidth(f, s);
            if (w > cw) cw = w;
        }
        cc = Canvas::textWidth(f, ":");
    }
    *colon_w = cc;
    return cw;
}

int big_width(const Font &f, const char *s)
{
    int cw, w = 0, cl;
    cw = digit_cell(f, &cl);
    for (; *s; s++) w += *s == ':' ? cl : cw;
    return w;
}

// Fixed-cell digits: the number does not jitter while it counts. x = left edge.
void big_text(Canvas &c, const Font &f, int x, int y, const char *s, Color col)
{
    int cl, cw = digit_cell(f, &cl);
    for (; *s; s++) {
        char ch[2] = {*s, 0};
        int cell = *s == ':' ? cl : cw;
        int w = Canvas::textWidth(f, ch);
        c.text(f, x + (cell - w) / 2, y, ch, col);
        x += cell;
    }
}

void bar(Canvas &c, int x, int y, int w, int h, float v, Color fill)
{
    const Theme &th = theme();
    c.fillRoundRect(x, y, w, h, h / 2, th.line);
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    int fw = (int)(v * w + 0.5f);
    if (fw >= 2) {
        if (fw < h) fw = h;
        c.fillRoundRect(x, y, fw, h, h / 2, fill);
    }
}

// ============================================================== ringtone picker
class RingPicker : public ListScreen {
public:
    explicit RingPicker(const char *current) : ListScreen("Ring sound", kMax)
    {
        const char *names[kMax];
        int nb = sound::builtins(names, kMax);
        for (int i = 0; i < nb; i++) {
            snprintf(paths_[n_], sizeof paths_[n_], "built-in:%s", names[i]);
            sound::display_name(paths_[n_], labels_[n_], sizeof labels_[n_]);
            add(labels_[n_], ItemKind::Action, IconId::Music);
            n_++;
        }
        for (int i = 0; i < n_; i++)
            if (current && !strcmp(current, paths_[i])) set_selected(i);
        set_callbacks(this, [](void *c, int i) {
            auto *self = (RingPicker *)c;
            char chosen[64];
            snprintf(chosen, sizeof chosen, "%s", self->paths_[i]);
            sound::stop();
            settings::set_s("tmr_ring", chosen);
            ui::pop();
            ui::toast("Ring sound saved");
        });
    }
    void enter() override { preview(); }
    void leave() override { sound::stop(); }
    bool key(const KeyEvent &e) override
    {
        int before = selected();
        bool r = ListScreen::key(e);
        if (selected() != before) preview();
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
};

// ============================================================== options
bool g_opts_dirty;

class OptionsScreen : public ListScreen {
public:
    OptionsScreen() : ListScreen("Timer options", 8)
    {
        i_ring_ = add_value("Ring sound", "", IconId::Music);
        i_label_ = add_value("Timer label", "", IconId::Edit);
        i_work_ = add_value("Focus", "", IconId::Timer);
        i_short_ = add_value("Short break", "", IconId::Sleep);
        i_long_ = add_value("Long break", "", IconId::Moon);
        i_every_ = add_value("Long break every", "", IconId::Reminder);
        refresh();
        set_callbacks(this, on_select);
    }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        if (g_opts_dirty) { g_opts_dirty = false; refresh(); }
    }

private:
    void refresh()
    {
        char b[48], r[64];
        settings::get_s("tmr_ring", r, sizeof r, "built-in:chime");
        sound::display_name(r, b, sizeof b);
        set_value(i_ring_, b);
        char l[24];
        settings::get_s("tmr_lbl", l, sizeof l, "");
        set_value(i_label_, l[0] ? l : "None");
        timer::Pomodoro p = timer::pomodoro_cfg();
        snprintf(b, sizeof b, "%u min", p.work_min);
        set_value(i_work_, b);
        snprintf(b, sizeof b, "%u min", p.short_min);
        set_value(i_short_, b);
        snprintf(b, sizeof b, "%u min", p.long_min);
        set_value(i_long_, b);
        snprintf(b, sizeof b, "%u focus", p.every);
        set_value(i_every_, b);
    }
    static void number(OptionsScreen *s, const char *title, int v, int mn, int mx, const char *suffix, int which)
    {
        struct Ctx { OptionsScreen *s; int which; };
        static Ctx ctx;  // only one picker is open at a time
        ctx = {s, which};
        ui::push(new NumberPickerScreen(title, v, mn, mx, 1, suffix,
                                        [](void *c, int val) {
                                            auto *x = (Ctx *)c;
                                            timer::Pomodoro p = timer::pomodoro_cfg();
                                            if (x->which == 0) p.work_min = (uint8_t)val;
                                            else if (x->which == 1) p.short_min = (uint8_t)val;
                                            else if (x->which == 2) p.long_min = (uint8_t)val;
                                            else p.every = (uint8_t)val;
                                            timer::set_pomodoro_cfg(p);
                                            g_opts_dirty = true;
                                        },
                                        nullptr, &ctx));
    }
    static void on_select(void *c, int i)
    {
        auto *s = (OptionsScreen *)c;
        timer::Pomodoro p = timer::pomodoro_cfg();
        if (i == s->i_ring_) {
            char r[64];
            settings::get_s("tmr_ring", r, sizeof r, "built-in:chime");
            ui::push(new RingPicker(r));
        } else if (i == s->i_label_) {
            char l[24];
            settings::get_s("tmr_lbl", l, sizeof l, "");
            ui::push(new TextInputScreen("Timer label", l, 23,
                                         [](void *, const char *t) {
                                             settings::set_s("tmr_lbl", t);
                                             g_opts_dirty = true;
                                         },
                                         nullptr, nullptr, false, "Study, tea, laundry..."));
        } else if (i == s->i_work_) number(s, "Focus length", p.work_min, 1, 120, " min", 0);
        else if (i == s->i_short_) number(s, "Short break", p.short_min, 1, 60, " min", 1);
        else if (i == s->i_long_) number(s, "Long break", p.long_min, 1, 90, " min", 2);
        else if (i == s->i_every_) number(s, "Long break every", p.every, 2, 8, " focus", 3);
    }
    int i_ring_, i_label_, i_work_, i_short_, i_long_, i_every_;
};

// ============================================================== the app
enum class Mode : uint8_t { Count, Watch, Pomo };

class TimerApp : public Screen {
public:
    TimerApp()
    {
        sw_load();
        settings::get_s("tmr_lbl", label_, sizeof label_, "");
        value_s_ = (uint32_t)settings::get_i("tmr_last", 5 * 60);
        if (value_s_ < 1) value_s_ = 300;
        sel_ = -1;
        for (int i = 0; i < 8; i++)
            if (kPresets[i] * 60u == value_s_) sel_ = i;
        int m = settings::get_i("tmr_mode", 0);
        mode_ = m == 1 ? Mode::Watch : m == 2 ? Mode::Pomo : Mode::Count;
        if (timer::state() != timer::State::Idle) mode_ = timer::pomodoro_phase() ? Mode::Pomo : Mode::Count;
        else if (g_sw.running) mode_ = Mode::Watch;
        tab_.snap((float)(int)mode_);
    }
    ~TimerApp() override { settings::set_i("tmr_mode", (int)mode_); }

    void leave() override { settings::set_i("tmr_mode", (int)mode_); }

    const char *title() const override { return "Timer"; }
    bool animating() const override { return !tab_.done() || (mode_ == Mode::Watch && g_sw.running); }

    // ---------------------------------------------------------------- update
    void update(uint32_t dt) override
    {
        if (!tab_.done()) { tab_.step(dt); invalidate(); }
        if (arm_ms_) {
            arm_ms_ = arm_ms_ > dt ? arm_ms_ - dt : 0;
            if (!arm_ms_) invalidate();
        }
        // redraw only when the visible text or the bar pixel changes
        uint32_t k = view_key();
        if (k != last_key_) { last_key_ = k; invalidate(); }
    }

    // ---------------------------------------------------------------- keys
    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        bool down = e.flags & KF_DOWN;
        Nav nv = nav_rep(e);
        if (nv == Nav::None && !down) return false;

        if (down && e.key == K_ESC) { ui::pop(); return true; }
        if (down && e.key == K_TAB) { go_mode((int)mode_ + ((e.mods & MOD_SHIFT) ? 2 : 1)); return true; }
        if (down && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT)) && (e.ch == 'o' || e.ch == 'O')) {
            ui::push(new OptionsScreen());
            return true;
        }
        switch (mode_) {
            case Mode::Count: return key_count(e, nv, down);
            case Mode::Watch: return key_watch(e, nv, down);
            case Mode::Pomo: return key_pomo(e, nv, down);
        }
        return false;
    }

    // ---------------------------------------------------------------- draw
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        draw_tabs(c, a);
        switch (mode_) {
            case Mode::Count: draw_count(c, a, th); break;
            case Mode::Watch: draw_watch(c, a, th); break;
            case Mode::Pomo: draw_pomo(c, a, th); break;
        }
    }

private:
    // ---------------------------------------------------------------- state queries
    static bool timer_done() { return timer::state() == timer::State::Running && timer::remaining_ms() == 0; }

    uint32_t view_key() const
    {
        uint32_t k = (uint32_t)mode_ << 29;
        if (mode_ == Mode::Watch) return k | (g_sw.running ? 1u : 0u) | ((uint32_t)g_sw.nlaps << 1) | ((uint32_t)lap_scroll_ << 8);
        uint32_t st = (uint32_t)timer::state();
        uint32_t rem = timer::remaining_ms();
        uint32_t tot = timer::total_s() * 1000u;
        uint32_t q = tot ? (uint32_t)((uint64_t)rem * 800 / tot) : 0;  // bar in 1/4 px steps
        return k ^ (st << 27) ^ (ceil_s(rem) * 7919u) ^ (q << 4) ^ ((uint32_t)timer::pomodoro_phase() << 20);
    }

    void go_mode(int m)
    {
        m = ((m % 3) + 3) % 3;
        if (m == (int)mode_) return;
        mode_ = (Mode)m;
        tab_.start((float)m, 220, theme().ease);
        arm_ms_ = 0;
        invalidate();
    }

    void toast_arm(const char *msg)
    {
        arm_ms_ = 2000;
        ui::toast(msg, 1600);
        invalidate();
    }

    // ---------------------------------------------------------------- countdown keys
    uint32_t typed_value() const
    {
        uint32_t v = 0;
        for (int i = 0; i < typed_n_; i++) v = v * 10 + (uint32_t)(typed_[i] - '0');
        uint32_t ss = v % 100, mm = v / 100 % 100, hh = v / 10000;
        return hh * 3600 + mm * 60 + ss;
    }

    void select_chip(int i)
    {
        sel_ = i;
        typed_n_ = 0;
        value_s_ = kPresets[i] * 60u;
        invalidate();
    }

    void start_count()
    {
        if (typed_n_) { value_s_ = typed_value(); }
        if (value_s_ < 1) { ui::toast("Type a time first"); return; }
        if (value_s_ > 99u * 3600u) value_s_ = 99u * 3600u;
        settings::set_i("tmr_last", (int32_t)value_s_);
        timer::start(value_s_, label_);
        typed_n_ = 0;
        invalidate();
    }

    bool key_count(const KeyEvent &e, Nav nv, bool down)
    {
        timer::State st = timer::state();
        if (st != timer::State::Idle) {
            if (!down) return false;
            if (e.key == K_BACKSPACE || e.key == K_DEL) {
                if (timer_done() || timer::remaining_ms() <= 60000 || arm_ms_) {
                    timer::cancel();
                    arm_ms_ = 0;
                    ui::toast("Timer cancelled");
                } else toast_arm("Backspace again to cancel");
                invalidate();
                return true;
            }
            if (nv == Nav::Ok) {
                if (timer_done()) timer::cancel();
                else if (st == timer::State::Running) timer::pause();
                else timer::resume();
                invalidate();
                return true;
            }
            if (e.ch == '+' || e.key == '=') {
                if (!timer_done()) timer::add_seconds(60);
                invalidate();
                return true;
            }
            if (nv == Nav::Right) { go_mode((int)mode_ + 1); return true; }
            if (nv == Nav::Left) { go_mode((int)mode_ - 1); return true; }
            if (nv == Nav::Back) { ui::pop(); return true; }
            return false;
        }
        // idle: choose a time
        if (down && e.ch >= '0' && e.ch <= '9' && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT))) {
            if (typed_n_ == 0 && e.ch == '0') return true;  // leading zeros mean nothing
            if (typed_n_ < 5) { typed_[typed_n_++] = e.ch; sel_ = -1; invalidate(); }
            return true;
        }
        if (down && (e.key == K_BACKSPACE || e.key == K_DEL)) {
            if (typed_n_) {
                typed_n_--;
                if (!typed_n_) reselect();
                invalidate();
            } else ui::pop();
            return true;
        }
        if (nv == Nav::Ok && down) { start_count(); return true; }
        if (nv == Nav::Left || nv == Nav::Right) {
            int d = nv == Nav::Left ? -1 : 1;
            if (typed_n_ || sel_ < 0) {
                // from a custom value jump to the nearest preset on that side
                uint32_t v = typed_n_ ? typed_value() : value_s_;
                int pick = -1;
                if (d < 0) { for (int i = 0; i < 8; i++) if (kPresets[i] * 60u < v) pick = i; }
                else { for (int i = 7; i >= 0; i--) if (kPresets[i] * 60u > v) pick = i; }
                if (pick >= 0) select_chip(pick);
                else if (d > 0) go_mode((int)mode_ + 1);
                return true;
            }
            int n = sel_ + d;
            if (n < 0) return true;
            if (n > 7) { go_mode((int)mode_ + 1); return true; }
            select_chip(n);
            return true;
        }
        if (nv == Nav::Back && down) { ui::pop(); return true; }
        return false;
    }

    void reselect()
    {
        sel_ = -1;
        for (int i = 0; i < 8; i++)
            if (kPresets[i] * 60u == value_s_) sel_ = i;
    }

    // ---------------------------------------------------------------- stopwatch keys
    void sw_toggle()
    {
        sw_load();
        if (g_sw.running) {
            g_sw.acc_ms = sw_elapsed();
            g_sw.running = 0;
        } else {
            g_sw.start_ms = clock::now_ms();
            g_sw.running = 1;
        }
        sw_save();
        invalidate();
    }
    void sw_lap()
    {
        if (!g_sw.running) return;
        if (g_sw.nlaps >= kMaxLaps) { ui::toast("30 laps is the limit"); return; }
        uint32_t el = sw_elapsed();
        if (g_sw.nlaps && el <= g_sw.laps[g_sw.nlaps - 1]) return;
        g_sw.laps[g_sw.nlaps++] = el;
        lap_scroll_ = 0;
        sw_save();
        invalidate();
    }
    void sw_reset()
    {
        memset(&g_sw, 0, sizeof g_sw);
        g_sw.ver = 1;
        lap_scroll_ = 0;
        sw_save();
        invalidate();
    }

    bool key_watch(const KeyEvent &e, Nav nv, bool down)
    {
        if (nv == Nav::Up || nv == Nav::Down) {
            int rows = watch_rows();
            if (nv == Nav::Up && lap_scroll_ > 0) lap_scroll_--;
            if (nv == Nav::Down && lap_scroll_ < rows - 3) lap_scroll_++;
            invalidate();
            return true;
        }
        if (!down) return false;
        if (nv == Nav::Ok) { sw_toggle(); return true; }
        if (e.ch == ' ' || e.ch == 'l' || e.ch == 'L') { sw_lap(); return true; }
        if (e.key == K_BACKSPACE || e.key == K_DEL) {
            if (g_sw.running) { ui::toast("Stop it first"); return true; }
            if (sw_elapsed() == 0 && !g_sw.nlaps) { ui::pop(); return true; }
            if (sw_elapsed() > 60000 && !arm_ms_) { toast_arm("Backspace again to reset"); return true; }
            arm_ms_ = 0;
            sw_reset();
            ui::toast("Stopwatch reset");
            return true;
        }
        if (nv == Nav::Right) { go_mode((int)mode_ + 1); return true; }
        if (nv == Nav::Left) { go_mode((int)mode_ - 1); return true; }
        if (nv == Nav::Back) { ui::pop(); return true; }
        return false;
    }

    // ---------------------------------------------------------------- pomodoro keys
    static void do_start_pomo() { timer::start_pomodoro(); }

    bool key_pomo(const KeyEvent &e, Nav nv, bool down)
    {
        if (!down) return false;
        timer::State st = timer::state();
        bool active = st != timer::State::Idle && timer::pomodoro_phase() != 0;
        if (e.key == K_BACKSPACE || e.key == K_DEL) {
            if (active) {
                if (timer_done() || arm_ms_) {
                    timer::cancel();
                    arm_ms_ = 0;
                    ui::toast("Pomodoro ended");
                } else toast_arm("Backspace again to end");
                invalidate();
            } else ui::pop();
            return true;
        }
        if (nv == Nav::Ok) {
            if (active) {
                if (timer_done()) { timer::next_pomodoro_phase(); }
                else if (st == timer::State::Running) timer::pause();
                else timer::resume();
            } else if (st != timer::State::Idle) {
                static const char *const btns[2] = {"Replace", "Keep"};
                ui::push(new DialogScreen("Timer running", "Replace the running timer with a pomodoro?", btns, 2,
                                          [](void *, int ch) { if (ch == 0) do_start_pomo(); }, nullptr, 1));
            } else do_start_pomo();
            invalidate();
            return true;
        }
        if (active && (e.ch == '+' || e.key == '=')) { if (!timer_done()) timer::add_seconds(60); invalidate(); return true; }
        if (nv == Nav::Right) { go_mode((int)mode_ + 1); return true; }
        if (nv == Nav::Left) { go_mode((int)mode_ - 1); return true; }
        if (nv == Nav::Back) { ui::pop(); return true; }
        return false;
    }

    // ---------------------------------------------------------------- drawing: tabs
    void draw_tabs(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        static const char *const names[3] = {"Timer", "Stopwatch", "Pomodoro"};
        const Font &f = *th.f_small;
        int w[3], x[3], total = 0;
        for (int i = 0; i < 3; i++) { w[i] = Canvas::textWidth(f, names[i]) + 16; total += w[i]; }
        total += 2 * 4;
        int px = a.x + (a.w - total) / 2;
        for (int i = 0; i < 3; i++) { x[i] = px; px += w[i] + 4; }
        const int y = a.y + 3, h = 16;
        c.fillRoundRect(a.x + 8, y, a.w - 16, h, h / 2, th.surface);
        // sliding highlight
        float v = tab_.value;
        if (v < 0) v = 0;
        if (v > 2) v = 2;
        int i0 = (int)v;
        if (i0 > 1) i0 = 1;
        float fr = v - i0;
        int hx = (int)lerp((float)x[i0], (float)x[i0 + 1], fr);
        int hw = (int)lerp((float)w[i0], (float)w[i0 + 1], fr);
        c.fillRoundRect(hx, y, hw, h, h / 2, th.accent);
        int cur = (int)(v + 0.5f);
        for (int i = 0; i < 3; i++) {
            Color col = i == cur ? th.on_accent : th.text_dim;
            c.text(f, x[i] + 8, y + (h - f.line_height) / 2, names[i], col);
        }
    }

    // ---------------------------------------------------------------- drawing: countdown
    void draw_count(Canvas &c, Rect a, const Theme &th)
    {
        const Font &fc = *th.f_clock;
        const int top = a.y + 24;
        timer::State st = timer::state();
        char buf[16];
        if (st == timer::State::Idle) {
            uint32_t v = typed_n_ ? typed_value() : value_s_;
            fmt_hms(v, buf, sizeof buf, true);
            int w = big_width(fc, buf);
            big_text(c, fc, a.x + (a.w - w) / 2, top, buf, typed_n_ ? th.accent : th.text);
            // preset chips
            const int cw = 26, gap = 3, cy = a.y + 64, ch = 20;
            int cx = a.x + (a.w - (8 * cw + 7 * gap)) / 2;
            for (int i = 0; i < 8; i++) {
                bool on = i == sel_;
                c.fillRoundRect(cx, cy, cw, ch, th.radius > 8 ? 8 : th.radius, on ? th.accent : th.surface);
                snprintf(buf, sizeof buf, "%u", kPresets[i]);
                const Font &f = on ? *th.f_bold : *th.f_body;
                c.text(f, cx + (cw - Canvas::textWidth(f, buf)) / 2, cy + (ch - f.line_height) / 2, buf,
                       on ? th.on_accent : th.text);
                cx += cw + gap;
            }
            const char *cap = typed_n_ ? "typed time" : "minutes";
            c.text(*th.f_small, a.x + (a.w - Canvas::textWidth(*th.f_small, cap)) / 2, cy + ch + 3, cap, th.text_dim);
            static const KeyHint h[3] = {{"ENTER", "start"}, {"TAB", "mode"}, {"O", "options"}};
            static const KeyHint ht[3] = {{"ENTER", "start"}, {"BKSP", "erase"}, {"O", "options"}};
            draw_key_hints(c, a, a.y + a.h - 15, typed_n_ ? ht : h, 3);
            return;
        }
        bool done = timer_done();
        uint32_t rem = timer::remaining_ms();
        uint32_t tot_ms = timer::total_s() * 1000u;
        fmt_hms(ceil_s(rem), buf, sizeof buf, true);
        int w = big_width(fc, buf);
        bool paused = st == timer::State::Paused;
        big_text(c, fc, a.x + (a.w - w) / 2, top, buf, paused ? th.text_dim : th.text);
        float frac = tot_ms ? (float)rem / (float)tot_ms : 0;
        bar(c, a.x + 20, a.y + 64, a.w - 40, 7, frac, paused ? th.text_dim : th.accent);
        // label + state
        const char *lab = timer::label()[0] ? timer::label() : "Timer";
        draw_marquee(c, *th.f_bold, a.x + 20, a.y + 76, 110, lab, th.text);  // a long label scrolls, never "..."
        char s[28];
        if (done) snprintf(s, sizeof s, "Time's up");
        else if (paused) snprintf(s, sizeof s, "Paused");
        else if (clock::valid() && timer::end()) {
            char t[12];
            clock::fmt_time(t, sizeof t, clock::local(timer::end()));
            snprintf(s, sizeof s, "Rings %s", t);
        } else snprintf(s, sizeof s, "Running");
        c.textClip(*th.f_small, a.x + a.w - 20 - 100, a.y + 79, 100, s, done ? th.warn : th.text_dim, Align::Right);
        draw_run_hints(c, a, th, done, paused);
    }

    void draw_run_hints(Canvas &c, Rect a, const Theme &th, bool done, bool paused)
    {
        if (arm_ms_) {
            const char *m = "Press Backspace again to confirm";
            const Font &f = *th.f_small;
            c.text(f, a.x + (a.w - Canvas::textWidth(f, m)) / 2, a.y + a.h - 15, m, th.warn);
            return;
        }
        static const KeyHint run[3] = {{"ENTER", "pause"}, {"+", "1 min"}, {"BKSP", "stop"}};
        static const KeyHint pau[3] = {{"ENTER", "resume"}, {"+", "1 min"}, {"BKSP", "stop"}};
        static const KeyHint dn[2] = {{"ENTER", "new timer"}, {"BKSP", "clear"}};
        if (done) draw_key_hints(c, a, a.y + a.h - 15, dn, 2);
        else draw_key_hints(c, a, a.y + a.h - 15, paused ? pau : run, 3);
    }

    // ---------------------------------------------------------------- drawing: stopwatch
    int watch_rows() const
    {
        int n = g_sw.nlaps;
        if (sw_elapsed() > 0) n++;  // the lap in progress
        return n;
    }

    void draw_watch(Canvas &c, Rect a, const Theme &th)
    {
        const Font &fc = *th.f_clock;
        const int top = a.y + 22;
        uint32_t el = sw_elapsed();
        uint32_t secs = el / 1000;
        char buf[20];
        fmt_hms(secs, buf, sizeof buf, true);
        int w = big_width(fc, buf);
        char hs[8] = "";
        int hw = 0;
        if (secs < 3600) {
            snprintf(hs, sizeof hs, ".%02u", (unsigned)(el / 10 % 100));
            hw = 3 + Canvas::textWidth(*th.f_title, hs);
        }
        int x0 = a.x + (a.w - (w + hw)) / 2;
        big_text(c, fc, x0, top, buf, g_sw.running ? th.text : (el ? th.text_dim : th.text));
        if (hw) c.text(*th.f_title, x0 + w + 3, top + fc.ascent - th.f_title->ascent, hs, th.text_dim);

        // laps
        const int ly = a.y + 57, pitch = 14;
        int rows = watch_rows();
        if (rows == 0) {
            const char *m = "ENTER starts, L marks a lap";
            c.text(*th.f_small, a.x + (a.w - Canvas::textWidth(*th.f_small, m)) / 2, ly + 14, m, th.text_dim);
        } else {
            // best / worst among finished laps
            int best = -1, worst = -1;
            uint32_t bt = 0xFFFFFFFF, wt = 0;
            for (int i = 0; i < g_sw.nlaps; i++) {
                uint32_t t = g_sw.laps[i] - (i ? g_sw.laps[i - 1] : 0);
                if (t < bt) { bt = t; best = i; }
                if (t >= wt) { wt = t; worst = i; }
            }
            if (g_sw.nlaps < 3) best = worst = -1;
            const Font &f = *th.f_mono;
            for (int r = 0; r < 3; r++) {
                int idx = lap_scroll_ + r;  // 0 = newest row
                if (idx >= rows) break;
                int lap_no;   // 0-based lap index
                uint32_t lt, split;
                bool current = false;
                if (el > 0) {
                    if (idx == 0) { lap_no = g_sw.nlaps; current = true; }
                    else lap_no = g_sw.nlaps - idx;
                } else lap_no = g_sw.nlaps - 1 - idx;
                if (current) {
                    split = el;
                    lt = el - (g_sw.nlaps ? g_sw.laps[g_sw.nlaps - 1] : 0);
                } else {
                    split = g_sw.laps[lap_no];
                    lt = split - (lap_no ? g_sw.laps[lap_no - 1] : 0);
                }
                int y = ly + r * pitch;
                if (r == 0) c.fillRoundRect(a.x + 12, y - 1, a.w - 24, pitch, 5, th.surface);
                Color col = current ? th.text_dim : th.text;
                if (!current && lap_no == best) col = th.ok;
                else if (!current && lap_no == worst) col = th.warn;
                char t1[20], t2[20], n[12];
                lap_text(lt, t1, sizeof t1);
                lap_text(split, t2, sizeof t2);
                snprintf(n, sizeof n, "%d", lap_no + 1);
                int ty = y + (pitch - f.line_height) / 2 - 1;
                c.text(f, a.x + 20, ty, n, th.text_dim);
                c.text(f, a.x + 78, ty, t1, col);
                c.text(f, a.x + a.w - 20, ty, t2, th.text_dim, Align::Right);
            }
            if (rows > 3) {  // scroll indicator
                int th_ = 42, bh = th_ * 3 / rows;
                if (bh < 6) bh = 6;
                int by = ly + (th_ - bh) * lap_scroll_ / (rows - 3);
                c.fillRoundRect(a.x + a.w - 6, by, 2, bh, 1, th.line);
            }
        }
        if (arm_ms_) {
            const char *m = "Press Backspace again to reset";
            c.text(*th.f_small, a.x + (a.w - Canvas::textWidth(*th.f_small, m)) / 2, a.y + a.h - 15, m, th.warn);
            return;
        }
        static const KeyHint run[3] = {{"ENTER", "stop"}, {"L", "lap"}, {"TAB", "mode"}};
        static const KeyHint stop[3] = {{"ENTER", "start"}, {"BKSP", "reset"}, {"TAB", "mode"}};
        draw_key_hints(c, a, a.y + a.h - 15, g_sw.running ? run : stop, 3);
    }

    static void lap_text(uint32_t ms, char *out, size_t cap)
    {
        uint32_t s = ms / 1000;
        if (s >= 3600) snprintf(out, cap, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
        else snprintf(out, cap, "%02u:%02u.%02u", (unsigned)(s / 60), (unsigned)(s % 60), (unsigned)(ms / 10 % 100));
    }

    // ---------------------------------------------------------------- drawing: pomodoro
    void draw_pomo(Canvas &c, Rect a, const Theme &th)
    {
        const Font &fc = *th.f_clock;
        timer::Pomodoro cfg = timer::pomodoro_cfg();
        int phase = timer::pomodoro_phase();
        timer::State st = timer::state();
        bool active = st != timer::State::Idle && phase != 0;
        bool other = st != timer::State::Idle && phase == 0;  // a plain countdown owns the timer
        char buf[24], lab[24];
        uint32_t secs;
        float frac;
        bool paused = st == timer::State::Paused, done = active && timer_done();
        int shown_phase = active ? phase : 1;
        int dn;
        bool focus;
        pomo_round(shown_phase, cfg.every, &dn, &focus);
        if (active) {
            snprintf(lab, sizeof lab, "%s", timer::label());
            uint32_t rem = timer::remaining_ms();
            secs = ceil_s(rem);
            frac = timer::total_s() ? (float)rem / (timer::total_s() * 1000.0f) : 0;
        } else {
            snprintf(lab, sizeof lab, "Focus 1/%u", cfg.every);
            secs = cfg.work_min * 60u;
            frac = 1;
        }
        // phase name
        const Font &fb = *th.f_bold;
        c.text(fb, a.x + (a.w - Canvas::textWidth(fb, lab)) / 2, a.y + 22, lab, active ? (focus ? th.accent : th.ok) : th.text_dim);
        fmt_hms(secs, buf, sizeof buf, true);
        int w = big_width(fc, buf);
        big_text(c, fc, a.x + (a.w - w) / 2, a.y + 40, buf, !active || paused ? th.text_dim : th.text);
        bar(c, a.x + 20, a.y + 75, a.w - 40, 6, frac, active ? (paused ? th.text_dim : (focus ? th.accent : th.ok)) : th.line);
        // round dots
        int n = cfg.every > 8 ? 8 : cfg.every;
        const int pitch = 14;
        int dx = a.x + 20 + 4;
        int dy = a.y + 91;
        for (int i = 0; i < n; i++) {
            float cx = (float)(dx + i * pitch);
            bool isdone = active && (i < dn || (done && focus && i == dn));
            bool cur = active && focus && i == dn && !done;
            if (isdone) c.fillCircle(cx, (float)dy, 4, th.accent);
            else if (cur) { c.ring(cx, (float)dy, 4.5f, 1.6f, th.accent); c.fillCircle(cx, (float)dy, 1.8f, th.accent); }
            else c.ring(cx, (float)dy, 4, 1.4f, th.line);
        }
        int today = pomo_today();
        if (clock::valid() || today) {
            snprintf(buf, sizeof buf, "%d today", today);
            c.text(*th.f_small, a.x + a.w - 20 - Canvas::textWidth(*th.f_small, buf), dy - th.f_small->line_height / 2, buf, th.text_dim);
        }
        if (arm_ms_) {
            const char *m = "Press Backspace again to end";
            c.text(*th.f_small, a.x + (a.w - Canvas::textWidth(*th.f_small, m)) / 2, a.y + a.h - 15, m, th.warn);
            return;
        }
        if (other) {
            const char *m = "A countdown is running";
            c.text(*th.f_small, a.x + (a.w - Canvas::textWidth(*th.f_small, m)) / 2, a.y + a.h - 15, m, th.warn);
            return;
        }
        static const KeyHint idle[3] = {{"ENTER", "start"}, {"O", "settings"}, {"TAB", "mode"}};
        static const KeyHint run[3] = {{"ENTER", "pause"}, {"+", "1 min"}, {"BKSP", "end"}};
        static const KeyHint pau[3] = {{"ENTER", "resume"}, {"+", "1 min"}, {"BKSP", "end"}};
        static const KeyHint dne[2] = {{"ENTER", "next phase"}, {"BKSP", "end"}};
        if (!active) draw_key_hints(c, a, a.y + a.h - 15, idle, 3);
        else if (done) draw_key_hints(c, a, a.y + a.h - 15, dne, 2);
        else draw_key_hints(c, a, a.y + a.h - 15, paused ? pau : run, 3);
    }

    // ---------------------------------------------------------------- members
    Mode mode_ = Mode::Count;
    Tween tab_;
    uint32_t value_s_ = 300;
    int sel_ = -1;
    char typed_[6] = {};
    int typed_n_ = 0;
    char label_[24] = {};
    int lap_scroll_ = 0;
    uint32_t arm_ms_ = 0, last_key_ = 0;
};

}  // namespace

Screen *make_timer() { return new TimerApp(); }

// Home carousel subtitle: cheap (no flash reads after the first call).
void timer_subtitle(char *out, size_t cap)
{
    timer::State st = timer::state();
    char t[16];
    if (st != timer::State::Idle) {
        uint32_t rem = timer::remaining_ms();
        fmt_hms(ceil_s(rem), t, sizeof t, false);
        int ph = timer::pomodoro_phase();
        if (st == timer::State::Running && rem == 0) { snprintf(out, cap, "Time's up"); return; }
        if (ph) {
            snprintf(out, cap, "%s · %s", timer::label(), t);
            return;
        }
        if (st == timer::State::Paused) snprintf(out, cap, "Paused %s", t);
        else snprintf(out, cap, "%s left", t);
        return;
    }
    sw_load();
    if (g_sw.running) {
        fmt_hms(sw_elapsed() / 1000, t, sizeof t, false);
        snprintf(out, cap, "Stopwatch %s", t);
        return;
    }
    snprintf(out, cap, "Countdown, stopwatch");
}

}  // namespace school
