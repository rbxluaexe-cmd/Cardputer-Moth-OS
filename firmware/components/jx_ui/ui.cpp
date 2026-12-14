#include "jx_ui.h"
#include "jx_icons.h"
#include <math.h>
#include <string.h>

namespace jx::ui {

// ---------------- easing ----------------
float lerp(float a, float b, float t) { return a + (b - a) * t; }

float ease(Ease e, float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    switch (e) {
        case Ease::Linear: return t;
        case Ease::OutCubic: { float u = 1 - t; return 1 - u * u * u; }
        case Ease::InOutCubic: return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2;
        case Ease::OutQuint: { float u = 1 - t; return 1 - u * u * u * u * u; }
        case Ease::OutBack: { const float c1 = 1.70158f, c3 = c1 + 1; float u = t - 1; return 1 + c3 * u * u * u + c1 * u * u; }
        case Ease::Spring: return 1 - cosf(t * 4.5f * 3.14159265f) * expf(-t * 6.0f);
    }
    return t;
}

void Tween::start(float target, uint16_t ms, Ease ease_fn)
{
    from = value;
    to = target;
    dur_ms = ms ? ms : 1;
    t_ms = 0;
    e = ease_fn;
}

bool Tween::step(uint32_t dt_ms)
{
    if (t_ms >= dur_ms) { value = to; return false; }
    uint32_t t = t_ms + dt_ms;
    t_ms = (uint16_t)(t > dur_ms ? dur_ms : t);
    value = lerp(from, to, ease(e, (float)t_ms / dur_ms));
    return t_ms < dur_ms;
}

// ---------------- theme / status ----------------
static const Theme *s_theme;
static Status s_status;
void set_theme(const Theme *t) { s_theme = t; request_redraw(); }
const Theme &theme() { return *s_theme; }

void set_status(const Status &st)
{
    if (memcmp(&st, &s_status, sizeof st) != 0) {
        s_status = st;
        request_redraw();
    }
}
const Status &status() { return s_status; }

// ---------------- stack ----------------
static constexpr int kMaxDepth = 12;
static Screen *s_stack[kMaxDepth];
static int s_depth;
static bool s_dirty = true;
static KeyHook s_hook;

// transition state
static Screen *s_from;          // screen being covered or popped
static bool s_from_owned;       // delete s_from when the transition ends (pop)
static Transition s_tr = Transition::None;
static bool s_tr_back;          // pop direction
static Tween s_tr_t;

// toast
static char s_toast[64];
static uint32_t s_toast_until, s_toast_start;
static uint32_t s_now;

// marquee: all marquees share one clock that restarts on a key press or a screen change
static uint32_t s_mq_epoch;      // when the current marquee round started
static uint32_t s_mq_next;       // when a marquee needs the next frame (0 = none)
static void marquee_restart() { s_mq_epoch = s_now; s_mq_next = 0; }
uint32_t now_ms() { return s_now; }
uint32_t next_frame_due() { return s_mq_next; }

int draw_marquee(Canvas &c, const Font &f, int x, int y, int w, const char *s, Color col, Align a, uint8_t alpha, int loops)
{
    if (!s || w <= 0) return 0;
    const int over = Canvas::textWidth(f, s) - w;
    if (over <= 0) return c.textClip(f, x, y, w, s, col, a, 0, alpha);
    const uint32_t kPause0 = 1400, kPause1 = 1100, kPxPerS = 30;
    const uint32_t glide = (uint32_t)over * 1000 / kPxPerS;
    const uint32_t cycle = kPause0 + glide + kPause1;
    uint32_t e = s_now - s_mq_epoch;
    int off = 0;
    uint32_t next = 0;  // absolute time of the next change
    if (loops <= 0 || e < cycle * (uint32_t)loops) {
        uint32_t round0 = s_mq_epoch + e / cycle * cycle, t = e % cycle;
        if (t < kPause0) next = round0 + kPause0;
        else if (t < kPause0 + glide) {
            off = (int)((t - kPause0) * kPxPerS / 1000);
            next = round0 + kPause0 + ((uint32_t)off + 1) * 1000 / kPxPerS;
        } else {
            off = over;
            next = round0 + cycle;
        }
        if (next <= s_now) next = s_now + 1;
        if (!s_mq_next || next < s_mq_next) s_mq_next = next;
    }
    return c.textClip(f, x, y, w, s, col, a, off, alpha);
}

void Screen::invalidate() { s_dirty = true; }
void request_redraw() { s_dirty = true; }
Screen *top() { return s_depth ? s_stack[s_depth - 1] : nullptr; }
int depth() { return s_depth; }
void set_key_hook(KeyHook h) { s_hook = h; }

// Screens are never deleted while one of their own methods may still be running (a dialog that pops
// itself from key(), a busy screen from update()): they are parked here and freed at the next step().
static Screen *s_dead[kMaxDepth + 2];
static int s_ndead;
static void retire(Screen *s)
{
    if (!s) return;
    if (s_ndead < (int)(sizeof s_dead / sizeof s_dead[0])) s_dead[s_ndead++] = s;
    else delete s;  // cannot happen in practice (bounded by stack depth)
}
static void flush_dead()
{
    while (s_ndead) delete s_dead[--s_ndead];
}

static void finish_transition()
{
    if (s_from && s_from_owned) retire(s_from);
    s_from = nullptr;
    s_from_owned = false;
    s_tr = Transition::None;
    s_dirty = true;  // the last transition step must still produce one final, exact frame
}

static void begin(Screen *from, bool owned, Transition t, bool back)
{
    finish_transition();
    marquee_restart();
    if (!from || t == Transition::None || !s_theme) {
        if (from && owned) retire(from);
        s_dirty = true;
        return;
    }
    s_from = from;
    s_from_owned = owned;
    s_tr = t;
    s_tr_back = back;
    s_tr_t.snap(0);
    s_tr_t.start(1, s_theme->anim_ms, s_theme->ease);
    s_dirty = true;
}

void push(Screen *s, Transition t)
{
    if (!s) return;
    if (s_depth >= kMaxDepth) { delete s; return; }
    Screen *prev = top();
    if (prev) prev->leave();
    s_stack[s_depth++] = s;
    s->enter();
    begin(prev, false, s->modal() ? Transition::None : t, false);
}

void pop(Transition t)
{
    if (s_depth <= 1) return;  // never pop the home screen
    Screen *old = s_stack[--s_depth];
    old->leave();
    top()->enter();
    begin(old, true, old->modal() ? Transition::None : t, true);
}

void replace(Screen *s, Transition t)
{
    if (!s) return;
    if (!s_depth) { push(s, t); return; }
    Screen *old = s_stack[s_depth - 1];
    old->leave();
    s_stack[s_depth - 1] = s;
    s->enter();
    begin(old, true, t, false);
}

void pop_to_root()
{
    if (s_depth <= 1) return;
    Screen *old = s_stack[s_depth - 1];
    old->leave();
    for (int i = s_depth - 2; i >= 1; i--) retire(s_stack[i]);
    s_depth = 1;
    top()->enter();
    begin(old, true, Transition::Slide, true);
}

void toast(const char *msg, uint16_t ms)
{
    strncpy(s_toast, msg, sizeof s_toast - 1);
    s_toast[sizeof s_toast - 1] = 0;
    s_toast_start = s_now;
    s_toast_until = s_now + ms;
    s_dirty = true;
}

bool needs_frame()
{
    if (s_dirty || s_tr != Transition::None) return true;
    if (s_toast_until && s_now < s_toast_until + 200) return true;
    if (s_mq_next && s_now >= s_mq_next) return true;
    Screen *t = top();
    return t && t->animating();
}

// ---------------- drawing ----------------
void draw_bg(Canvas &c, Rect r, uint32_t t_ms)
{
    const Theme &th = theme();
    if (th.paint_bg) th.paint_bg(c, r, t_ms);
    else c.fillRect(r.x, r.y, r.w, r.h, th.bg);
}

void draw_battery(Canvas &c, int x, int y, uint8_t pct, bool charging, Color fg)
{
    // 18x9 body + 2px nub, rounded; fill level; bolt when charging.
    const Theme &th = theme();
    Color fill = pct <= 15 ? th.danger : (charging ? th.ok : fg);
    c.roundRect(x, y, 18, 9, 2, fg, 1);
    c.fillRect(x + 18, y + 3, 2, 3, fg);
    int w = (pct * 14 + 50) / 100;
    if (w > 0) c.fillRoundRect(x + 2, y + 2, w, 5, 1, fill);
    if (charging) {
        float bx = x + 9, by = y + 4.5f;
        const float bolt[] = {bx + 1, by - 4, bx - 3, by + 0.5f, bx, by + 0.5f, bx - 1, by + 4, bx + 3, by - 0.5f, bx, by - 0.5f};
        c.fillPolygon(bolt, 6, th.bg);
        c.fillPolygon(bolt, 6, fg, 220);
    }
}

// Status bar with a title that can fade from one screen's to the next (a transition between two screens that both
// have the bar keeps the bar still and crossfades only the title).
static void draw_status_bar_titled(Canvas &c, Rect r, const char *title, uint8_t title_alpha, const char *title2,
                                   uint8_t title2_alpha);

void draw_status_bar(Canvas &c, Rect r)
{
    Screen *t = top();
    draw_status_bar_titled(c, r, t ? t->title() : nullptr, 255, nullptr, 0);
}

static void draw_status_bar_titled(Canvas &c, Rect r, const char *title, uint8_t title_alpha, const char *title2,
                                   uint8_t title2_alpha)
{
    const Theme &th = theme();
    const Status &st = s_status;
    const Font &f = *th.f_status;
    int ty = r.y + (r.h - f.line_height) / 2;
    Color fg = th.text;
    // time (left)
    if (st.time_valid) {
        int w = c.text(f, r.x + 6, ty, st.time, fg);
        if (st.ampm[0]) c.text(f, r.x + 8 + w, ty, st.ampm, th.text_dim);
    } else {
        c.text(f, r.x + 6, ty, "--:--", th.text_dim);
    }
    // right cluster: battery %, battery icon, indicators
    int x = r.x + r.w - 6 - 20;
    draw_battery(c, x, r.y + (r.h - 9) / 2, st.battery, st.charging, fg);
    char pct[6];
    int n = 0;
    int v = st.battery;
    if (v >= 100) pct[n++] = '1', pct[n++] = '0', pct[n++] = '0';
    else { if (v >= 10) pct[n++] = (char)('0' + v / 10); pct[n++] = (char)('0' + v % 10); }
    pct[n++] = '%';
    pct[n] = 0;
    x -= Canvas::textWidth(f, pct) + 4;
    c.text(f, x, ty, pct, th.text_dim);
    float cy = r.y + r.h / 2.0f;
    // Indicators use the shared icon set (same shapes as the apps), in the theme's style, on whole pixels.
    float icy = (float)(int)cy;
    if (st.alarm) {  // bell
        x -= 15;
        icon(c, IconId::Alarm, x + 6.0f, icy, 12.0f, th.text_dim, th.icons, 0, th.bg);
    }
    if (st.timer) {  // hourglass: the countdown timer is running
        x -= 13;
        icon(c, IconId::Timer, x + 6.0f, icy, 12.0f, th.text_dim, th.icons, 0, th.bg);
    }
    if (st.wifi) {  // three arcs
        x -= 13;
        for (int i = 0; i < 3; i++) c.arc(x + 6, cy + 4, 2.0f + i * 2.6f, 1.3f, -45, 45, th.text_dim);
    }
    // title (center)
    const char *ts[2] = {title, title2};
    const uint8_t ta[2] = {title_alpha, title2_alpha};
    const int lim_l = r.x + 6 + Canvas::textWidth(f, "00:00") + (st.ampm[0] ? 2 + Canvas::textWidth(f, st.ampm) : 0) + 8;
    const int lim_r = x - 8;
    for (int i = 0; i < 2; i++) {
        if (!ts[i] || !ts[i][0] || !ta[i]) continue;
        int tw = Canvas::textWidth(f, ts[i]);
        int tx = r.x + (r.w - tw) / 2;  // centred on the screen when it fits between the time and the icons
        if (tx < lim_l || tx + tw > lim_r) tx = lim_l + ((lim_r - lim_l) - tw) / 2;
        if (tx < lim_l) tx = lim_l;
        c.textClip(f, tx, ty, lim_r - tx, ts[i], th.text_dim, Align::Left, 0, ta[i]);
    }
}

static Rect content_rect(Screen *s)
{
    const Theme &th = theme();
    if (!s || s->fullscreen()) return {0, 0, 240, 135};
    return {0, (int16_t)th.status_h, 240, (int16_t)(135 - th.status_h)};
}

static void draw_screen(Canvas &c, Screen *s, int dx, int dy)
{
    if (!s) return;
    Rect a = content_rect(s);
    a.x = (int16_t)(a.x + dx);
    a.y = (int16_t)(a.y + dy);
    c.pushClip(a);
    s->draw(c, a);
    c.popClip();
}

static void draw_stack_top(Canvas &c, Screen *s, int dx, int dy)
{
    // While a screen is offset by a transition it needs its own backdrop (the frame's bg only covers 0,0).
    if (s && !s->modal() && (dx || dy)) {
        Rect r = {(int16_t)dx, (int16_t)dy, 240, 135};
        c.pushClip(r);
        draw_bg(c, r, s_now);
        c.popClip();
    }
    // Modal screens draw over the one below them (dimmed).
    if (s && s->modal() && s_depth >= 2 && s == top()) {
        draw_screen(c, s_stack[s_depth - 2], dx, dy);
        c.darken({0, 0, 240, 135}, 110);
    }
    draw_screen(c, s, dx, dy);
}

static bool has_bar(const Screen *s) { return s && !s->fullscreen(); }

// A screen during a transition between a screen with the status bar and one without: the bar belongs to the screen
// and moves (and dims) with it. Drawing one bar for the whole frame instead made it vanish or appear at once over
// the other screen, a one-frame flash of the wrong chrome at the start of every such change.
static void draw_layer(Canvas &c, Screen *s, int dx, int dy, bool own_bar)
{
    draw_stack_top(c, s, dx, dy);
    if (own_bar && has_bar(s)) {
        Rect sb = {(int16_t)dx, (int16_t)dy, 240, (int16_t)theme().status_h};
        draw_status_bar_titled(c, sb, s->title(), 255, nullptr, 0);
    }
}

static void draw_toast(Canvas &c)
{
    if (!s_toast_until) return;
    if (s_now > s_toast_until + 200) { s_toast_until = 0; return; }
    const Theme &th = theme();
    float in = (s_now - s_toast_start) / 160.0f;
    float out = (s_toast_until + 200 - s_now) / 200.0f;
    float k = ease(Ease::OutCubic, in < 1 ? in : 1) * (out < 1 ? out : 1);
    const Font &f = *th.f_body;
    // a long message wraps to two lines (never cut with "...")
    int tw = Canvas::textWidth(f, s_toast);
    int lines = 1;
    if (tw > 240 - 4 - 20) lines = Canvas::textBoxMeasure(f, 240 - 12 - 20, s_toast, &tw);
    if (lines < 1) lines = 1;
    if (lines > 2) lines = 2;
    if (lines > 1) tw = 240 - 12 - 20;
    int w = tw + 20, h = f.line_height * lines + 8;
    int x = (240 - w) / 2;
    int y = (int)(135 - (h + 6) * k);
    c.fillRoundRect(x, y, w, h, lines > 1 ? 9 : h / 2, th.text, (uint8_t)(235 * k));
    c.textBox(f, {(int16_t)(x + 10), (int16_t)(y + 4), (int16_t)tw, (int16_t)(f.line_height * lines)}, s_toast, th.bg,
              lines > 1 ? Align::Center : Align::Left, 0, (uint8_t)(255 * k));
}

void feed(const KeyEvent &k)
{
    flush_dead();  // safe here: no screen code is on the stack, and a burst of keys never fills the list
    if (!s_theme || !s_depth) return;
    bool used = s_hook && s_hook(k);
    if (!used && s_tr != Transition::None && (k.flags & KF_DOWN)) {
        s_tr_t.t_ms = s_tr_t.dur_ms;  // a key during a transition finishes it instantly (no lag)
        finish_transition();
    }
    if (!used && top()) used = top()->key(k);
    if (k.flags & KF_DOWN) marquee_restart();
    s_dirty = true;
}

void advance(uint32_t dt_ms, uint32_t now_ms)
{
    s_now = now_ms;
    flush_dead();
    if (!s_theme || !s_depth || !dt_ms) return;
    if (top()) top()->update(dt_ms);
    if (s_tr != Transition::None && !s_tr_t.step(dt_ms)) finish_transition();
}

bool step(Canvas &c, const KeyEvent *key, uint32_t dt_ms, uint32_t now_ms)
{
    s_now = now_ms;
    if (key) feed(*key);
    advance(dt_ms, now_ms);
    if (!s_theme || !s_depth) return false;
    if (!needs_frame()) return false;
    s_dirty = false;
    s_mq_next = 0;  // the marquees drawn in this frame ask again

    Screen *cur = top();
    c.resetClip();
    // One still status bar when both screens of a transition have it; otherwise each screen carries its own.
    const bool shared_bar = has_bar(cur) && (s_tr == Transition::None || has_bar(s_from));
    const bool own = !shared_bar;
    float p = s_tr_t.value;  // 0 -> 1
    draw_bg(c, {0, 0, 240, 135}, now_ms);
    if (s_tr == Transition::None) {
        draw_stack_top(c, cur, 0, 0);
    } else {
        switch (s_tr) {
            case Transition::Slide: {
                // push: new slides in from the right, old drifts left (parallax); pop mirrors it.
                int W = 240;
                // Screens draw on the background without filling it, so the screen on top gets fresh background
                // under it first: otherwise the one below shows through it (the old menu over the new screen).
                if (!s_tr_back) {
                    int x = (int)(W * (1 - p));
                    draw_layer(c, s_from, (int)(-W * 0.35f * p), 0, own);
                    c.darken({0, 0, 240, 135}, (uint8_t)(90 * p));
                    draw_bg(c, {(int16_t)x, 0, (int16_t)(W - x), 135}, now_ms);
                    draw_layer(c, cur, x, 0, own);
                } else {
                    int x = (int)(W * p);
                    draw_layer(c, cur, (int)(-W * 0.35f * (1 - p)), 0, own);
                    c.darken({0, 0, 240, 135}, (uint8_t)(90 * (1 - p)));
                    draw_bg(c, {(int16_t)x, 0, (int16_t)(W - x), 135}, now_ms);
                    draw_layer(c, s_from, x, 0, own);
                }
                break;
            }
            case Transition::SlideUp: {
                int H = 135;
                int y = (int)(H * (s_tr_back ? p : 1 - p));
                draw_layer(c, s_tr_back ? cur : s_from, 0, 0, own);
                draw_bg(c, {0, (int16_t)y, 240, (int16_t)(H - y)}, now_ms);
                draw_layer(c, s_tr_back ? s_from : cur, 0, y, own);
                break;
            }
            default: {  // Fade / Zoom: dip through the background
                if (p < 0.5f) { draw_layer(c, s_from, 0, 0, own); c.darken({0, 0, 240, 135}, (uint8_t)(255 * p * 2)); }
                else { draw_layer(c, cur, 0, 0, own); c.darken({0, 0, 240, 135}, (uint8_t)(255 * (1 - p) * 2)); }
                break;
            }
        }
    }
    if (shared_bar) {
        const Theme &th = theme();
        Rect sb = {0, 0, 240, (int16_t)th.status_h};
        if (s_tr == Transition::None) {
            draw_status_bar(c, sb);
        } else {
            // The bar stays put: fresh background under it (not the dimmed, half-slid screens) and the title fades
            // from the old screen's to the new one's.
            draw_bg(c, sb, now_ms);
            const char *a = s_from->title(), *b = cur->title();
            uint8_t k = (uint8_t)(255 * (p < 0 ? 0 : p > 1 ? 1 : p));
            if (a && b && !strcmp(a, b)) draw_status_bar_titled(c, sb, b, 255, nullptr, 0);
            else draw_status_bar_titled(c, sb, a, (uint8_t)(255 - k), b, k);
        }
    }
    draw_toast(c);
    return true;
}

}  // namespace jx::ui
