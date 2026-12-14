// TimePickerScreen, DaysPickerScreen, NumberPickerScreen.
#include "widget_util.h"
#include "jx_assets.h"

namespace jx::ui {
using namespace wu;

namespace {

int utoa2(int v, char *out, int digits)  // zero padded
{
    for (int i = digits - 1; i >= 0; i--) { out[i] = (char)('0' + v % 10); v /= 10; }
    out[digits] = 0;
    return digits;
}
int itoa_(int v, char *out)
{
    char t[12];
    int n = 0, neg = v < 0;
    unsigned u = neg ? (unsigned)(-v) : (unsigned)v;
    do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    int k = 0;
    if (neg) out[k++] = '-';
    while (n) out[k++] = t[--n];
    out[k] = 0;
    return k;
}

// text that slides vertically from the old value to the new one (clipped to `clip`)
void draw_roll(Canvas &c, const Font &f, int cx, int ty, Rect clip, const char *cur, const char *old, float p, int dir, Color col, Color bgc)
{
    if (!old || !old[0] || p >= 1.0f || dir == 0) {
        c.text(f, cx, ty, cur, col, Align::Center);
        return;
    }
    (void)bgc;
    float H = f.line_height * 0.7f;
    c.pushClip(clip);
    c.text(f, cx, ty + iround(dir * (1.0f - p) * H), cur, col, Align::Center, u8(255 * p));
    c.text(f, cx, ty - iround(dir * p * H), old, col, Align::Center, u8(255 * (1.0f - p)));
    c.popClip();
}

void accent_plate(Canvas &c, float x, float y, float w, float h, float sel)
{
    const Theme &th = theme();
    (void)sel;
    if (bold(th)) {
        chamfer(c, x, y, w, h, 8, th.accent);
        c.fillRect(iround(x), iround(y) + 5, 3, iround(h) - 13, th.accent2);
    } else {
        int xi = iround(x), yi = iround(y), wi = iround(w), hi = iround(h);
        c.fillRoundRect(xi, yi + 2, wi, hi, th.radius, mixf(th.bg, th.line, 0.55f));
        c.fillRoundRect(xi, yi, wi, hi, th.radius, th.surface);
        c.roundRect(xi, yi, wi, hi, th.radius, th.line, 1);
        c.fillRoundRect(xi + 12, yi + hi - 7, wi - 24, 3, 1, th.accent);
    }
}

void idle_plate(Canvas &c, int x, int y, int w, int h)
{
    const Theme &th = theme();
    if (bold(th)) {
        chamfer(c, (float)x, (float)y, (float)w, (float)h, 8, th.surface);
    } else {
        c.fillRoundRect(x, y, w, h, th.radius, mixf(th.bg, th.surface, 0.45f));
        c.roundRect(x, y, w, h, th.radius, mixf(th.bg, th.line, 0.8f), 1);
    }
}

}  // namespace

// ==========================================================================================
// TimePickerScreen
// ==========================================================================================
TimePickerScreen::TimePickerScreen(const char *title, int hour, int minute, DoneFn done, CancelFn cancel, void *ctx, int minute_step)
    : step_(clampi(minute_step, 1, 30)), done_(done), cancel_(cancel), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    val_[0] = clampi(hour, 0, 23);
    val_[1] = clampi(minute, 0, 59);
    max_[0] = 23;
    max_[1] = 59;
    old_[0][0] = old_[1][0] = 0;
    roll_[0].snap(1);
    roll_[1].snap(1);
    focus_t_.snap(0);
}


void TimePickerScreen::change(int dir)
{
    int f = focus_;
    int step = f == 1 ? step_ : 1;
    utoa2(val_[f], old_[f], 2);
    int m = max_[f] + 1;
    int v = val_[f] + dir * step;
    v = ((v % m) + m) % m;
    if (f == 1 && step_ > 1 && dir > 0) v = v / step_ * step_;
    val_[f] = v;
    roll_dir_[f] = dir;
    roll_[f].snap(0);
    roll_[f].start(1, 150, Ease::OutCubic);
    typed_ = 0;
    anim_ = true;
    invalidate();
}

bool TimePickerScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    const Theme &th = theme();
    auto focus_to = [&](int f) {
        if (f == focus_) return;
        focus_ = f;
        typed_ = 0;
        focus_t_.start((float)f, (uint16_t)(th.anim_ms * 3 / 4), th.ease_pop);
        anim_ = true;
        invalidate();
    };
    switch (nv) {
        case Nav::Up: change(1); return true;
        case Nav::Down: change(-1); return true;
        case Nav::Left: focus_to(0); return true;
        case Nav::Right: focus_to(1); return true;
        case Nav::Tab: focus_to(focus_ ^ 1); return true;
        case Nav::Ok: {
            DoneFn d = done_;
            void *ctx = ctx_;
            int h = val_[0], m = val_[1];
            pop();
            if (d) d(ctx, h, m);
            return true;
        }
        case Nav::Back: {
            CancelFn cb = cancel_;
            void *ctx = ctx_;
            pop();
            if (cb) cb(ctx);
            return true;
        }
        default: break;
    }
    if ((e.flags & KF_DOWN) && e.ch >= '0' && e.ch <= '9' && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
        int f = focus_, d = e.ch - '0', mx = max_[f];
        utoa2(val_[f], old_[f], 2);
        bool complete;
        if (typed_ == 0) {
            val_[f] = d;
            typed_ = 1;
            complete = d * 10 > mx;
        } else {
            int v = val_[f] * 10 + d;
            val_[f] = v > mx ? mx : v;
            complete = true;
        }
        roll_dir_[f] = 1;
        roll_[f].snap(0);
        roll_[f].start(1, 150, Ease::OutCubic);
        anim_ = true;
        if (complete) {
            typed_ = 0;
            if (f == 0) focus_to(1);
        }
        invalidate();
        return true;
    }
    return false;
}

void TimePickerScreen::update(uint32_t dt)
{
    bool m = roll_[0].step(dt);
    m |= roll_[1].step(dt);
    m |= focus_t_.step(dt);
    if (m || anim_) invalidate();
    anim_ = m;
}

void TimePickerScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &f = *th.f_clock;
    int dw = Canvas::textWidth(f, "00");
    int fw = dw + 22, fh = f.line_height + (bd ? 14 : 18), cg = 18;
    int tyo = bd ? 0 : -2;
    int total = 2 * fw + cg;
    int x0 = a.x + (a.w - total) / 2;
    int fy = a.y + 17;
    float fx[2] = {(float)x0, (float)(x0 + fw + cg)};

    idle_plate(c, x0, fy, fw, fh);
    idle_plate(c, (int)fx[1], fy, fw, fh);
    float ft = clampf(focus_t_.value, -0.3f, 1.3f);
    float hx = fx[0] + (fx[1] - fx[0]) * ft;
    accent_plate(c, hx, (float)fy, (float)fw, (float)fh, 1);

    // colon
    {
        int cw = Canvas::textWidth(f, ":");
        c.text(f, x0 + fw + cg / 2, fy + (fh - f.line_height) / 2 - 2 + tyo, ":", th.text_dim, Align::Center);
        (void)cw;
    }
    for (int i = 0; i < 2; i++) {
        float amt = 1.0f - clampf(fabsf(ft - i), 0, 1);
        Color col = bd ? mixf(th.text, th.on_accent, amt) : th.text;
        if (!bd) col = mixf(th.text_dim, th.text, amt);
        char cur[3];
        utoa2(val_[i], cur, 2);
        Rect clip = {(int16_t)(fx[i] + 2), (int16_t)(fy + 2), (int16_t)(fw - 4), (int16_t)(fh - 4)};
        draw_roll(c, f, (int)fx[i] + fw / 2, fy + (fh - f.line_height) / 2 + tyo, clip, cur, old_[i], roll_[i].value, roll_dir_[i], col, th.surface);
    }
    // arrows over / under the focused field
    float ax = hx + fw * 0.5f;
    Color ac = bd ? th.accent2 : th.accent;
    draw_chevron(c, ax, (float)fy - 7.0f, 4.5f, ac, 2, bd ? 2.2f : 1.7f);
    draw_chevron(c, ax, (float)fy + fh + 6.0f, 4.5f, ac, 3, bd ? 2.2f : 1.7f);
    // captions
    c.text(*th.f_small, x0 + fw / 2, fy + fh + 12, bd ? "HOURS" : "hours", th.text_dim, Align::Center);
    c.text(*th.f_small, (int)fx[1] + fw / 2, fy + fh + 12, bd ? "MINUTES" : "minutes", th.text_dim, Align::Center);

    static const KeyHint hints[] = {{"ENTER", "set"}, {"ESC", "cancel"}, {"0-9", "type"}};
    draw_key_hints(c, a, a.y + a.h - 18, hints, 3);
}

// ==========================================================================================
// DaysPickerScreen
// ==========================================================================================
DaysPickerScreen::DaysPickerScreen(const char *title, uint8_t mask, DoneFn done, CancelFn cancel, void *ctx)
    : mask_(mask & 0x7F), done_(done), cancel_(cancel), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    for (int i = 0; i < 7; i++) on_[i] = (mask_ >> i) & 1 ? 1.0f : 0.0f;
    focus_t_.snap(0);
}

void DaysPickerScreen::flip(int d)
{
    mask_ ^= (uint8_t)(1u << d);
    anim_ = true;
    invalidate();
}

bool DaysPickerScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    const Theme &th = theme();
    auto focus_to = [&](int f) {
        f = (f + 7) % 7;
        // wrap in the short direction so the glide never sweeps across the whole row
        float to = (float)f;
        if (focus_ == 6 && f == 0) to = 7.0f;
        if (focus_ == 0 && f == 6) to = -1.0f;
        focus_ = f;
        focus_t_.start(to, (uint16_t)(th.anim_ms * 3 / 4), th.ease_pop);
        anim_ = true;
        invalidate();
    };
    switch (nv) {
        case Nav::Left: focus_to(focus_ - 1); return true;
        case Nav::Right: case Nav::Tab: focus_to(focus_ + 1); return true;
        case Nav::Up: case Nav::Down: flip(focus_); return true;
        case Nav::Ok: {
            DoneFn d = done_;
            void *ctx = ctx_;
            uint8_t m = mask_;
            pop();
            if (d) d(ctx, m);
            return true;
        }
        case Nav::Back: {
            CancelFn cb = cancel_;
            void *ctx = ctx_;
            pop();
            if (cb) cb(ctx);
            return true;
        }
        default: break;
    }
    if ((e.flags & KF_DOWN) && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
        if (e.ch == ' ') { flip(focus_); return true; }
        if (e.ch >= '1' && e.ch <= '7') { flip(e.ch - '1'); return true; }
    }
    return false;
}

void DaysPickerScreen::update(uint32_t dt)
{
    bool m = focus_t_.step(dt);
    for (int i = 0; i < 7; i++) {
        float t = (mask_ >> i) & 1 ? 1.0f : 0.0f;
        if (on_[i] != t) {
            float d = dt / 120.0f;
            on_[i] = on_[i] < t ? (on_[i] + d > t ? t : on_[i] + d) : (on_[i] - d < t ? t : on_[i] - d);
            m = true;
        }
    }
    if (m || anim_) invalidate();
    anim_ = m;
}

void DaysPickerScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    static const char *const L[7] = {"M", "T", "W", "T", "F", "S", "S"};
    static const char *const N[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    const int cw = 26, ch = 38, gap = 4;
    const int total = 7 * cw + 6 * gap;
    const int x0 = a.x + (a.w - total) / 2, y0 = a.y + 20;
    float ft = focus_t_.value;
    float fxp = x0 + ft * (cw + gap);

    for (int i = 0; i < 7; i++) {
        float on = on_[i];
        int x = x0 + i * (cw + gap);
        float near = 1.0f - clampf(fabsf(ft - i), 0, 1);
        int y = y0 - (bd ? 0 : iround(3 * near));
        Color txt;
        if (bd) {
            chamfer(c, (float)x, (float)y, (float)cw, (float)ch, 6, mixf(th.surface, th.accent, on));
            if (on < 0.5f) chamfer_outline(c, x + 0.5f, y + 0.5f, cw - 1.0f, ch - 1.0f, 6, th.line, 1.0f);
            txt = mixf(th.text_dim, th.on_accent, on);
        } else {
            c.fillRoundRect(x, y + 2, cw, ch, 8, mixf(th.bg, th.line, 0.5f), u8(255 * (0.5f + 0.5f * near)));
            c.fillRoundRect(x, y, cw, ch, 8, mixf(th.surface, th.accent, on));
            c.roundRect(x, y, cw, ch, 8, mixf(th.line, th.accent, on), 1);
            txt = mixf(th.text_dim, th.on_accent, on);
            if (on < 0.5f) txt = mixf(th.text_dim, th.text, near);
        }
        c.text(*th.f_bold, x + cw / 2, y + 5, L[i], txt, Align::Center);
        // state mark
        float my = (float)y + ch - 10;
        if (bd) {
            c.fillRect(x + cw / 2 - 5, (int)my, 10, 3, mixf(th.line, th.on_accent, on));
        } else if (on > 0.5f) {
            c.fillCircle(x + cw * 0.5f, my + 1.5f, 2.2f, th.on_accent);
        } else {
            c.ring(x + cw * 0.5f, my + 1.5f, 2.4f, 1.2f, th.line);
        }
    }
    // focus frame
    if (bd) {
        chamfer_outline(c, fxp - 2.5f, (float)y0 - 2.5f, cw + 5.0f, ch + 5.0f, 7, th.accent2, 2.0f);
    } else {
        c.roundRect(iround(fxp) - 3, y0 - 6, cw + 6, ch + 10, 10, th.accent, 2);
    }

    // summary
    char sum[48];
    if (mask_ == 0) copy(sum, sizeof sum, "Never");
    else if (mask_ == 0x7F) copy(sum, sizeof sum, "Every day");
    else if (mask_ == 0x1F) copy(sum, sizeof sum, "Weekdays");
    else if (mask_ == 0x60) copy(sum, sizeof sum, "Weekend");
    else {
        int n = 0;
        for (int i = 0; i < 7; i++)
            if ((mask_ >> i) & 1) {
                if (n) sum[n++] = ' ';
                memcpy(sum + n, N[i], 3);
                n += 3;
            }
        sum[n] = 0;
    }
    char up[48];
    if (bd) { upper(up, sizeof up, sum); }
    else copy(up, sizeof up, sum);
    c.textClip(*th.f_body, a.x + 14, y0 + ch + 10, a.w - 28, up, bd ? th.accent2 : th.text, Align::Center);

    static const KeyHint hints[] = {{"SPACE", "toggle"}, {"ENTER", "ok"}, {"ESC", "cancel"}};
    draw_key_hints(c, a, a.y + a.h - 18, hints, 3);
}

// ==========================================================================================
// NumberPickerScreen
// ==========================================================================================
NumberPickerScreen::NumberPickerScreen(const char *title, int value, int mn, int mx, int step, const char *suffix,
                                       DoneFn done, CancelFn cancel, void *ctx)
    : val_(value), min_(mn), max_(mx < mn ? mn : mx), step_(step < 1 ? 1 : step), done_(done), cancel_(cancel), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    copy(suffix_, sizeof suffix_, suffix);
    val_ = clampi(val_, min_, max_);
    old_[0] = 0;
    roll_.snap(1);
    bar_.snap(max_ > min_ ? (float)(val_ - min_) / (max_ - min_) : 0.0f);
}

void NumberPickerScreen::change(int delta)
{
    int nv = clampi(val_ + delta, min_, max_);
    if (nv == val_) return;
    itoa_(val_, old_);
    roll_dir_ = delta > 0 ? 1 : -1;
    val_ = nv;
    roll_.snap(0);
    roll_.start(1, 140, Ease::OutCubic);
    bar_.start(max_ > min_ ? (float)(val_ - min_) / (max_ - min_) : 0.0f, 140, Ease::OutCubic);
    anim_ = true;
    invalidate();
}

bool NumberPickerScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    switch (nv) {
        case Nav::Up: change(step_); return true;
        case Nav::Down: change(-step_); return true;
        case Nav::Right: change(step_ * 10); return true;
        case Nav::Left: change(-step_ * 10); return true;
        case Nav::Ok: {
            DoneFn d = done_;
            void *ctx = ctx_;
            int v = val_;
            pop();
            if (d) d(ctx, v);
            return true;
        }
        case Nav::Back: {
            CancelFn cb = cancel_;
            void *ctx = ctx_;
            pop();
            if (cb) cb(ctx);
            return true;
        }
        default: return false;
    }
}

void NumberPickerScreen::update(uint32_t dt)
{
    bool m = roll_.step(dt);
    m |= bar_.step(dt);
    if (m || anim_) invalidate();
    anim_ = m;
}

void NumberPickerScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &f = min_ >= 0 ? *th.f_clock : *th.f_title;
    const Font &fs = *th.f_title;
    char cur[14];
    itoa_(val_, cur);
    // widest value decides the plate width so it does not jitter
    char wide[14], wide2[14];
    itoa_(max_, wide);
    itoa_(min_, wide2);
    int nw = Canvas::textWidth(f, wide);
    int n2 = Canvas::textWidth(f, wide2);
    if (n2 > nw) nw = n2;
    int sw = suffix_[0] ? Canvas::textWidth(fs, suffix_) + 6 : 0;
    int pw = nw + 30, ph = f.line_height + (bd ? 14 : 18);
    int total = pw + (sw ? sw + 4 : 0);
    if (total > a.w - 16) { pw = a.w - 16 - (sw ? sw + 4 : 0); total = a.w - 16; }
    int x = a.x + (a.w - total) / 2, y = a.y + 17;
    accent_plate(c, (float)x, (float)y, (float)pw, (float)ph, 1);
    Color col = bd ? th.on_accent : th.text;
    Rect clip = {(int16_t)(x + 2), (int16_t)(y + 2), (int16_t)(pw - 4), (int16_t)(ph - 4)};
    draw_roll(c, f, x + pw / 2, y + (ph - f.line_height) / 2 + (bd ? 0 : -2), clip, cur, old_, roll_.value, roll_dir_, col, th.surface);
    if (sw) c.text(fs, x + pw + 5, y + ph - fs.line_height - (bd ? 6 : 8), suffix_, th.text_dim);

    Color ac = bd ? th.accent2 : th.accent;
    draw_chevron(c, x + pw * 0.5f, (float)y - 7.0f, 4.5f, ac, 2, bd ? 2.2f : 1.7f);
    draw_chevron(c, x + pw * 0.5f, (float)y + ph + 6.0f, 4.5f, ac, 3, bd ? 2.2f : 1.7f);

    // range bar
    int bw = 160, bx = a.x + (a.w - bw) / 2, by = y + ph + 17;
    draw_progress_bar(c, {(int16_t)bx, (int16_t)by, (int16_t)bw, 6}, bar_.value);
    char lo[14], hi[14];
    itoa_(min_, lo);
    itoa_(max_, hi);
    c.text(*th.f_small, bx, by + 9, lo, th.text_dim);
    c.text(*th.f_small, bx + bw, by + 9, hi, th.text_dim, Align::Right);

    static const KeyHint hints[] = {{"ENTER", "ok"}, {"ESC", "cancel"}, {"<>", "x10"}};
    draw_key_hints(c, a, a.y + a.h - 18, hints, 3);
}

}  // namespace jx::ui
