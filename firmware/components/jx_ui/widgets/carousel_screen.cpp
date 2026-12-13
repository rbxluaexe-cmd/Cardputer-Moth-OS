// CarouselScreen: the home screen. SCHOOL = calm row of soft cards; STUDIO = tilted cartridges.
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

CarouselScreen::CarouselScreen(int capacity)
{
    cap_ = clampi(capacity, 1, 32);
    items_ = new Item[cap_];
    pos_.snap(0);
    press_.snap(0);
}
CarouselScreen::~CarouselScreen() { delete[] items_; }

int CarouselScreen::add(const char *label, const char *subtitle, IconId icon)
{
    if (n_ >= cap_) return -1;
    copy(items_[n_].label, sizeof items_[n_].label, label);
    copy(items_[n_].sub, sizeof items_[n_].sub, subtitle);
    items_[n_].icon = icon;
    invalidate();
    return n_++;
}
void CarouselScreen::set_subtitle(int i, const char *s)
{
    if (i < 0 || i >= n_) return;
    copy(items_[i].sub, sizeof items_[i].sub, s);
    invalidate();
}
int CarouselScreen::selected() const
{
    if (n_ == 0) return 0;
    int m = cur_ % n_;
    return m < 0 ? m + n_ : m;
}
void CarouselScreen::select(int index, bool animate)
{
    if (n_ == 0) return;
    int d = index - selected();
    if (d > n_ / 2) d -= n_;
    if (d < -n_ / 2) d += n_;
    cur_ += d;
    if (animate) pos_.start((float)cur_, theme().anim_ms, theme().ease_pop);
    else pos_.snap((float)cur_);
    sel_t_ = 0;
    invalidate();
}

void CarouselScreen::go(int delta)
{
    if (n_ < 2) return;
    const Theme &th = theme();
    cur_ += delta;
    pos_.start((float)cur_, th.anim_ms, th.ease_pop);
    sel_t_ = 0;
    invalidate();
}

bool CarouselScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    switch (nv) {
        case Nav::Left:
        case Nav::Up: go(-1); return true;
        case Nav::Right:
        case Nav::Down: go(1); return true;
        case Nav::Ok:
            if (n_ == 0) return true;
            press_.snap(1);
            press_.start(0, 220, Ease::OutCubic);
            invalidate();
            if (on_open_) on_open_(ctx_, selected());
            return true;
        default: break;
    }
    if ((e.flags & KF_DOWN) && e.ch >= '1' && e.ch <= '9' && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
        int idx = e.ch - '1';
        if (idx < n_ && idx != selected()) {
            const Theme &th = theme();
            select(idx, false);
            pos_.start((float)cur_, th.anim_ms, th.ease_pop);  // start() uses the current value as `from`
        }
        return true;
    }
    return false;
}

void CarouselScreen::update(uint32_t dt)
{
    pos_.step(dt);
    press_.step(dt);
    t_ += dt / 1000.0f;
    sel_t_ += dt / 1000.0f;
}

void CarouselScreen::draw(Canvas &c, Rect a)
{
    if (n_ == 0) return;
    if (bold(theme())) studio(c, a);
    else school(c, a);
}

namespace {
struct Vis {
    float d;
    int i;
};
// collect items within |d| < lim, sorted by |d| descending (far first, selected last)
int collect(Vis *out, int n, float pos, float lim)
{
    int k = 0;
    for (int i = 0; i < n && k < 8; i++) {
        float d = (float)i - pos;
        d -= n * floorf(d / n + 0.5f);  // wrap to [-n/2, n/2)
        if (fabsf(d) < lim) out[k++] = {d, i};
    }
    for (int a = 1; a < k; a++) {
        Vis v = out[a];
        int b = a - 1;
        while (b >= 0 && fabsf(out[b].d) < fabsf(v.d)) { out[b + 1] = out[b]; b--; }
        out[b + 1] = v;
    }
    return k;
}
}  // namespace

// ------------------------------------------------------------------------------------------
// SCHOOL
// ------------------------------------------------------------------------------------------
void CarouselScreen::school(Canvas &c, Rect a)
{
    const Theme &th = theme();
    static const float ax[] = {0, 1, 2, 3}, sz[] = {56, 40, 30, 24}, ox[] = {0, 62, 100, 128}, fd[] = {0, 0.40f, 0.72f, 0.92f};
    const float cyc = a.y + 32.0f;
    const float pos = pos_.value;
    Vis v[8];
    int k = collect(v, n_, pos, 2.9f);
    for (int q = 0; q < k; q++) {
        float d = v[q].d, ad = fabsf(d);
        float s = curve(ax, sz, 4, ad), fade = curve(ax, fd, 4, ad);
        if (ad < 0.5f) s -= 3.0f * press_.value;  // gentle "press in"
        float cx = 120.0f + (d < 0 ? -1.0f : 1.0f) * curve(ax, ox, 4, ad);
        int x = iround(cx - s * 0.5f), y = iround(cyc - s * 0.5f), w = iround(s);
        int rad = 3 + w / 12;
        Color fill = mixf(th.surface, th.bg, fade), edge = mixf(th.line, th.bg, fade);
        if (ad < 1.6f) {
            // soft shadow line under the card, strongest for the selected one
            float sa = clampf(1.0f - ad, 0, 1);
            if (sa > 0.02f) c.fillRoundRect(x + 2, y + 3, w - 4, w - 1, rad, th.line, u8(150 * sa));
        }
        c.fillRoundRect(x, y, w, w, rad, fill);
        c.roundRect(x, y, w, w, rad, edge, 1);
        if (ad < 2.6f) {
            float t = ad < 0.5f ? sel_t_ : 0.0f;
            Color ink = mixf(th.text, th.bg, fade * 0.8f);
            icon(c, items_[v[q].i].icon, cx, cyc, w * 0.58f, ink, th.icons, t, fill);
        }
    }

    // label + subtitle, cross-faded between the two nearest items
    float f0 = floorf(pos);
    float fr = pos - f0;
    for (int pass = 0; pass < 2; pass++) {
        int idx = (int)f0 + pass;
        idx %= n_;
        if (idx < 0) idx += n_;
        float al = pass == 0 ? 1.0f - clampf(fr * 1.8f, 0, 1) : clampf((fr - 0.45f) * 1.8f, 0, 1);
        if (al < 0.02f) continue;
        const Item &it = items_[idx];
        uint8_t a8 = u8(255 * al);
        int ly = a.y + 64;
        int w = Canvas::textWidth(*th.f_title, it.label);
        if (w > 220) w = 220;
        // textFit has no alpha: draw plain text when it fits, else ellipsise at full alpha
        if (w < 220) c.text(*th.f_title, 120, ly, it.label, th.text, Align::Center, a8);
        else c.textFit(*th.f_title, 10, ly, 220, it.label, mixf(th.bg, th.text, al), Align::Center);
        if (it.sub[0]) {
            if (Canvas::textWidth(*th.f_small, it.sub) <= 220) c.text(*th.f_small, 120, ly + 25, it.sub, th.text_dim, Align::Center, a8);
            else c.textFit(*th.f_small, 10, ly + 25, 220, it.sub, mixf(th.bg, th.text_dim, al), Align::Center);
        }
    }

    // page dots with a sliding sage pill
    const int sp = 9;
    float x0 = 120.0f - (n_ - 1) * sp * 0.5f;
    int dy = a.y + 111;
    for (int i = 0; i < n_; i++) c.fillCircle(x0 + i * sp, (float)dy, 1.6f, mixf(th.line, th.text_dim, 0.25f));
    float pm = fmodf(pos, (float)n_);
    if (pm < 0) pm += n_;
    c.pushClip({(int16_t)(x0 - 6), (int16_t)(dy - 4), (int16_t)((n_ - 1) * sp + 12), 8});
    for (int w = 0; w < 2; w++) {
        float px = x0 + (pm - w * n_) * sp;
        c.fillRoundRect(iround(px - 5), dy - 2, 10, 4, 2, th.accent);
    }
    c.popClip();
}

// ------------------------------------------------------------------------------------------
// STUDIO
// ------------------------------------------------------------------------------------------
void CarouselScreen::studio(Canvas &c, Rect a)
{
    const Theme &th = theme();
    static const float ax[] = {0, 1, 2, 3}, sz[] = {60, 44, 34, 28}, ox[] = {0, 68, 104, 132}, fd[] = {0, 0.45f, 0.75f, 0.9f};
    const float cyc = a.y + 36.0f;
    const float pos = pos_.value;
    Vis v[8];
    int k = collect(v, n_, pos, 2.9f);
    for (int q = 0; q < k; q++) {
        float d = v[q].d, ad = fabsf(d);
        float s = curve(ax, sz, 4, ad), fade = curve(ax, fd, 4, ad);
        float sel = clampf(1.0f - ad, 0, 1);
        s += 5.0f * press_.value * sel;  // pop on open
        float tilt = clampf(d, -1.8f, 1.8f) * 9.0f;
        float cx = 120.0f + (d < 0 ? -1.0f : 1.0f) * curve(ax, ox, 4, ad);
        float cy = cyc + ad * 4.0f;
        float hw = s * 0.5f, hh = s * 0.5f + (ad < 1.0f ? (1.0f - ad) * 2.0f : 0.0f);
        float rad = tilt * kPi / 180.0f, cs = cosf(rad), sn = sinf(rad);
        float cut = 5.0f + 4.0f * sel;
        // chamfered cartridge outline in local coordinates
        const float lp[12] = {-hw, -hh, hw - cut, -hh, hw, -hh + cut, hw, hh, -hw + cut, hh, -hw, hh - cut};
        float wp[12];
        for (int i = 0; i < 6; i++) {
            wp[2 * i] = cx + lp[2 * i] * cs - lp[2 * i + 1] * sn;
            wp[2 * i + 1] = cy + lp[2 * i] * sn + lp[2 * i + 1] * cs;
        }
        Color body = mixf(th.surface2, th.bg, fade), edge = sel > 0.5f ? mixf(th.line, th.accent, (sel - 0.5f) * 2.0f) : mixf(th.line, th.bg, fade * 0.7f);
        // drop slab (offset) for depth
        float sh[12];
        for (int i = 0; i < 12; i += 2) { sh[i] = wp[i] + 2.0f; sh[i + 1] = wp[i + 1] + 2.5f; }
        if (sel > 0.02f) c.fillPolygon(sh, 6, mixf(th.bg, th.line, 0.55f), u8(200 * sel));
        c.fillPolygon(wp, 6, body);
        float lw = 1.0f + 1.2f * sel;
        for (int i = 0; i < 6; i++) {
            int j = (i + 1) % 6;
            c.line(wp[2 * i], wp[2 * i + 1], wp[2 * j], wp[2 * j + 1], edge, lw);
        }
        if (ad < 1.6f) {
            float t = ad < 0.5f ? sel_t_ : 0.0f;
            Color ink = ad < 0.5f ? th.accent : mixf(th.text_dim, th.bg, fade);
            icon(c, items_[v[q].i].icon, cx, cy - 1.0f * sel, s * 0.58f, ink, th.icons, t, body, tilt);
        }
        if (sel > 0.35f) {
            // cartridge contacts along the bottom edge + index tag
            Color cc = mixf(body, th.accent, clampf(sel * 1.2f - 0.1f, 0, 1));
            for (int i = 0; i < 5; i++) {
                float lx = -hw * 0.5f + i * hw * 0.25f, ly0 = hh - 6.0f, ly1 = hh - 2.5f;
                c.line(cx + lx * cs - ly0 * sn, cy + lx * sn + ly0 * cs, cx + lx * cs - ly1 * sn, cy + lx * sn + ly1 * cs, cc, 1.4f);
            }
            char tag[4] = {(char)('0' + ((v[q].i + 1) / 10) % 10), (char)('0' + (v[q].i + 1) % 10), 0, 0};
            if (sel > 0.7f) c.text(*th.f_mono, iround(cx - hw + 5), iround(cy - hh + 2), tag, mixf(body, th.accent2, (sel - 0.7f) / 0.3f));
        }
    }

    // bold uppercase label with an elastic underline
    float f0 = floorf(pos), fr = pos - f0;
    float lag = (float)cur_ - pos;  // cards still to travel (sign = direction)
    for (int pass = 0; pass < 2; pass++) {
        int idx = (int)f0 + pass;
        idx %= n_;
        if (idx < 0) idx += n_;
        float al = pass == 0 ? 1.0f - clampf(fr * 2.2f, 0, 1) : clampf((fr - 0.4f) * 2.2f, 0, 1);
        if (al < 0.02f) continue;
        const Item &it = items_[idx];
        char up[26];
        upper(up, sizeof up, it.label);
        int ly = a.y + 68;
        c.textFit(*th.f_title, 10, ly, 220, up, mixf(th.bg, th.text, al), Align::Center);
        if (it.sub[0]) c.textFit(*th.f_small, 10, ly + 33, 220, it.sub, mixf(th.bg, th.text_dim, al), Align::Center);
    }
    {
        int idx = selected();
        char up[26];
        upper(up, sizeof up, items_[idx].label);
        int tw = Canvas::textWidth(*th.f_title, up);
        if (tw > 220) tw = 220;
        float l = 120.0f - tw * 0.5f - fmaxf(0.0f, -lag) * 40.0f;
        float r = 120.0f + tw * 0.5f + fmaxf(0.0f, lag) * 40.0f;
        if (l < 6) l = 6;
        if (r > 234) r = 234;
        int uy = a.y + 92;
        c.fillRect(iround(l), uy, iround(r) - iround(l), 3, th.accent);
        c.fillRect(iround(r) - 3, uy, 3, 3, th.accent2);
    }

    // segment bar
    int seg_w = n_ > 1 ? clampi(190 / n_ - 3, 6, 22) : 22;
    int total = n_ * seg_w + (n_ - 1) * 3;
    int sx = 120 - total / 2, sy = a.y + 115;
    for (int i = 0; i < n_; i++) c.fillRect(sx + i * (seg_w + 3), sy, seg_w, 2, th.line);
    float pm = fmodf(pos, (float)n_);
    if (pm < 0) pm += n_;
    c.pushClip({(int16_t)sx, (int16_t)(sy - 1), (int16_t)total, 4});
    for (int w = 0; w < 2; w++) {
        float px = sx + (pm - w * n_) * (seg_w + 3);
        c.fillRect(iround(px), sy - 1, seg_w, 4, th.accent);
    }
    c.popClip();
}

}  // namespace jx::ui
