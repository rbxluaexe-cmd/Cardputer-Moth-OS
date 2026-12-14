// JANUS icon set. Every glyph lives on a 24-unit grid (centre 0,0, content within about +-11) and is drawn
// with Canvas primitives through a small "Pen" that handles scale, rotation, pixel snapping and the two styles.
#include "jx_icons.h"
#include <math.h>

namespace jx::ui {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kD2R = kPi / 180.0f;

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float smooth01(float x) { x = clampf(x, 0, 1); return x * x * (3 - 2 * x); }
static inline uint8_t u8(float v) { return (uint8_t)clampf(v, 0, 255); }

static void pol(float deg, float r, float &x, float &y)
{
    x = r * sinf(deg * kD2R);
    y = -r * cosf(deg * kD2R);
}

struct Pen {
    Canvas &c;
    float cx, cy, k;
    float cl = 1, sl = 0, pvx = 0, pvy = 0, rl = 0;  // local (animation) rotation about a pivot, degrees in rl
    float cg = 1, sg = 0, rg = 0;                    // global rotation about the centre
    bool rotated = false;
    Color col, cut;
    bool solid;
    float sw;  // base stroke width in px

    Pen(Canvas &cv, float x, float y, float size, Color color, Color cutc, bool is_solid, float rot_deg)
        : c(cv), cx(x), cy(y), k(size / 24.0f), col(color), cut(cutc), solid(is_solid)
    {
        sw = solid ? size * 0.10f : (0.9f + size * 0.025f);
        // Whole-pixel strokes: a 1.4 px or 2.5 px line always lands half on a pixel and looks soft on this screen.
        sw = sw < 1.0f ? 1.0f : roundf(sw);
        if (solid && sw < 2.0f && size >= 12.0f) sw = 2.0f;  // a 1 px solid glyph reads as the line style
        rg = rot_deg;
        cg = cosf(rot_deg * kD2R);
        sg = sinf(rot_deg * kD2R);
        rotated = fabsf(rot_deg) > 0.01f;
    }
    void setRot(float deg, float px = 0, float py = 0)
    {
        rl = deg;
        cl = cosf(deg * kD2R);
        sl = sinf(deg * kD2R);
        pvx = px;
        pvy = py;
        rotated = fabsf(deg) > 0.01f || fabsf(rg) > 0.01f;
    }
    float rotDeg() const { return rl + rg; }
    bool snapOK() const { return !rotated; }
    // Stroke width in px for a multiplier: whole pixels when the icon is upright, so edges are crisp.
    float px(float wm) const
    {
        float w = sw * wm;
        if (rotated) return w;
        w = roundf(w);
        return w < 1.0f ? 1.0f : w;
    }
    // Centre coordinate of an axis-aligned stroke of width w px: odd widths on a pixel centre, even on an edge.
    static float snapC(float v, float w) { return ((int)w & 1) ? floorf(v) + 0.5f : roundf(v); }

    void P(float x, float y, float &ox, float &oy) const
    {
        float dx = x - pvx, dy = y - pvy;
        float lx = pvx + dx * cl - dy * sl, ly = pvy + dx * sl + dy * cl;
        ox = cx + (lx * cg - ly * sg) * k;
        oy = cy + (lx * sg + ly * cg) * k;
    }
    Color in() const { return solid ? cut : col; }  // colour for inner details
    Color faint(float a) const { return mix(col, cut, u8(a * 255)); }

    // ---- strokes ----
    void lnC(float x0, float y0, float x1, float y1, float wm, Color cc)
    {
        float a, b, d, e;
        P(x0, y0, a, b);
        P(x1, y1, d, e);
        float w = px(wm);
        if (snapOK()) {
            if (x0 == x1) a = d = snapC(a, w);
            if (y0 == y1) b = e = snapC(b, w);
        }
        c.line(a, b, d, e, cc, w);
    }
    void ln(float x0, float y0, float x1, float y1, float wm = 1.f) { lnC(x0, y0, x1, y1, wm, col); }
    void discC(float x, float y, float r, Color cc, uint8_t a = 255)
    {
        float a0, b0;
        P(x, y, a0, b0);
        c.fillCircle(a0, b0, r * k, cc, a);
    }
    void disc(float x, float y, float r) { discC(x, y, r, col); }
    void circ(float x, float y, float r, float wm = 1.f)
    {
        float a, b;
        P(x, y, a, b);
        float s = px(wm);
        c.ring(a, b, r * k + s * 0.5f, s, col);
    }
    void arcS(float x, float y, float r, float a0, float a1, float wm, bool cap, Color cc)
    {
        float a, b;
        P(x, y, a, b);
        float s = px(wm);
        c.arc(a, b, r * k + s * 0.5f, s, a0 + rotDeg(), a1 + rotDeg(), cc, cap);
    }
    void arc(float x, float y, float r, float a0, float a1, float wm = 1.f) { arcS(x, y, r, a0, a1, wm, true, col); }

    // ---- polygons (grid coords, up to 48 points) ----
    void fillP(const float *p, int n, Color cc, uint8_t alpha = 255)
    {
        float buf[96];
        if (n > 48) n = 48;
        for (int i = 0; i < n; i++) P(p[2 * i], p[2 * i + 1], buf[2 * i], buf[2 * i + 1]);
        c.fillPolygon(buf, n, cc, alpha);
    }
    void strokeP(const float *p, int n, bool closed, float wm, Color cc)
    {
        int segs = closed ? n : n - 1;
        for (int i = 0; i < segs; i++) {
            int j = (i + 1) % n;
            lnC(p[2 * i], p[2 * i + 1], p[2 * j], p[2 * j + 1], wm, cc);
        }
    }
    void strokeP(const float *p, int n, bool closed = false, float wm = 1.f) { strokeP(p, n, closed, wm, col); }
    // solid -> filled silhouette, line -> outline
    void shapeP(const float *p, int n, float wm = 1.f)
    {
        if (solid) fillP(p, n, col);
        else strokeP(p, n, true, wm, col);
    }
    // polyline drawn only up to fraction f (0..1) of its length
    void strokePartial(const float *p, int n, float f, float wm = 1.f)
    {
        float total = 0;
        for (int i = 0; i + 1 < n; i++) total += hypotf(p[2 * i + 2] - p[2 * i], p[2 * i + 3] - p[2 * i + 1]);
        float left = total * clampf(f, 0, 1);
        for (int i = 0; i + 1 < n && left > 0.01f; i++) {
            float x0 = p[2 * i], y0 = p[2 * i + 1], x1 = p[2 * i + 2], y1 = p[2 * i + 3];
            float l = hypotf(x1 - x0, y1 - y0);
            if (l > left) {
                x1 = x0 + (x1 - x0) * left / l;
                y1 = y0 + (y1 - y0) * left / l;
                l = left;
            }
            ln(x0, y0, x1, y1, wm);
            left -= l;
        }
    }

    // ---- rounded rectangles ----
    void rrPoly(float x, float y, float w, float h, float r, Color cc, bool fill, float wm)
    {
        float pts[48 * 2];
        int n = 0;
        if (r > w / 2) r = w / 2;
        if (r > h / 2) r = h / 2;
        const float cxs[4] = {x + w - r, x + w - r, x + r, x + r};
        const float cys[4] = {y + r, y + h - r, y + h - r, y + r};
        const float a0[4] = {0, 90, 180, 270};
        for (int q = 0; q < 4; q++) {
            int steps = r > 1.2f ? 4 : 1;
            for (int s = 0; s <= steps; s++) {
                float a = (a0[q] + 90.f * s / steps) * kD2R;
                pts[n * 2] = cxs[q] + r * sinf(a);
                pts[n * 2 + 1] = cys[q] - r * cosf(a);
                n++;
            }
        }
        if (fill) fillP(pts, n, cc);
        else strokeP(pts, n, true, wm, cc);
    }
    void rrF(float x, float y, float w, float h, float r, Color cc)
    {
        if (rotated) { rrPoly(x, y, w, h, r, cc, true, 1); return; }
        float a, b, d, e;
        P(x, y, a, b);
        P(x + w, y + h, d, e);
        int x0 = (int)lroundf(a), y0 = (int)lroundf(b), x1 = (int)lroundf(d), y1 = (int)lroundf(e);
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        c.fillRoundRect(x0, y0, x1 - x0, y1 - y0, (int)lroundf(r * k), cc);
    }
    void rrL(float x, float y, float w, float h, float r, float wm, Color cc)
    {
        if (rotated) { rrPoly(x, y, w, h, r, cc, false, wm); return; }
        float x0, y0, x1, y1;
        P(x, y, x0, y0);
        P(x + w, y + h, x1, y1);
        float s = px(wm), rr = r * k;
        x0 = snapC(x0, s);
        y0 = snapC(y0, s);
        x1 = snapC(x1, s);
        y1 = snapC(y1, s);
        if (rr < 1.0f) {
            c.line(x0, y0, x1, y0, cc, s);
            c.line(x1, y0, x1, y1, cc, s);
            c.line(x1, y1, x0, y1, cc, s);
            c.line(x0, y1, x0, y0, cc, s);
            return;
        }
        c.line(x0 + rr, y0, x1 - rr, y0, cc, s);
        c.line(x0 + rr, y1, x1 - rr, y1, cc, s);
        c.line(x0, y0 + rr, x0, y1 - rr, cc, s);
        c.line(x1, y0 + rr, x1, y1 - rr, cc, s);
        float ro = rr + s * 0.5f;
        c.arc(x0 + rr, y0 + rr, ro, s, 270, 360, cc, false);
        c.arc(x1 - rr, y0 + rr, ro, s, 0, 90, cc, false);
        c.arc(x1 - rr, y1 - rr, ro, s, 90, 180, cc, false);
        c.arc(x0 + rr, y1 - rr, ro, s, 180, 270, cc, false);
    }
    // body shape: filled (solid) or outlined (line)
    void rrS(float x, float y, float w, float h, float r, float wm = 1.f)
    {
        if (solid) rrF(x, y, w, h, r, col);
        else rrL(x, y, w, h, r, wm, col);
    }
    // cut-out: only meaningful in solid style (filled with the colour behind); line style outlines it
    void rrCut(float x, float y, float w, float h, float r, float wm = 0.9f)
    {
        if (solid) rrF(x, y, w, h, r, cut);
        else rrL(x, y, w, h, r, wm, col);
    }
};

// ---------------------------------------------------------------------------------------------
// individual glyphs
// ---------------------------------------------------------------------------------------------
static void g_notes(Pen &p, float t)
{
    Color in = p.in();
    if (p.solid) {
        // clipboard: filled sheet, clip on top, cut-out text lines
        p.rrF(-7.5f, -8.0f, 15, 18.5f, 2.5f, p.col);
        p.rrF(-4.8f, -11.4f, 9.6f, 6.0f, 2.2f, p.cut);
        p.rrF(-3.4f, -10.6f, 6.8f, 4.0f, 1.4f, p.col);
    } else {
        p.rrL(-7, -9, 14, 19, 2.5f, 1.0f, p.col);
        p.ln(-3, -11.5f, -3, -7, 1.0f);
        p.ln(3, -11.5f, 3, -7, 1.0f);
    }
    float y0 = p.solid ? -1.6f : -3.0f, dy = p.solid ? 3.6f : 4.0f;
    p.lnC(-3.6f, y0, 3.6f, y0, 0.8f, in);
    p.lnC(-3.6f, y0 + dy, 3.6f, y0 + dy, 0.8f, in);
    float f = 1.0f;
    if (t > 0) f = clampf(fmodf(t, 3.0f) / 1.6f, 0, 1);
    if (f > 0.04f) p.lnC(-3.6f, y0 + 2 * dy, -3.6f + 7.2f * smooth01(f) * 0.7f, y0 + 2 * dy, 0.8f, in);
}

static void g_calculator(Pen &p, float t)
{
    p.rrS(-7, -10, 14, 20, 2.5f);
    p.rrCut(-4.5f, -7.5f, 9, 4, 1.0f);
    Color in = p.in();
    int act = t > 0 ? (int)(t * 2.5f) % 9 : -1;
    for (int r = 0; r < 3; r++)
        for (int q = 0; q < 3; q++) {
            float rad = (r * 3 + q == act) ? 1.55f : 1.0f;
            p.discC(-3.2f + q * 3.2f, 0.3f + r * 3.7f, rad, in);
        }
}

static void g_timer(Pen &p, float t)
{
    // hourglass, flips every 4 s
    float ph = t > 0 ? fmodf(t, 4.0f) : 0.0f;
    float f = t > 0 ? clampf(ph / 3.2f, 0, 1) : 0.45f;  // sand progress
    if (t > 0 && ph > 3.4f) p.setRot(180.0f * smooth01((ph - 3.4f) / 0.6f));
    auto hw = [](float y) { return 0.9f + fabsf(y) / 8.5f * 4.7f - 1.15f; };
    const float glass[] = {-5.6f, -8.5f, 5.6f, -8.5f, 0.9f, 0, 5.6f, 8.5f, -5.6f, 8.5f, -0.9f, 0};
    p.shapeP(glass, 6);
    p.ln(-7.5f, -10.2f, 7.5f, -10.2f, 1.15f);
    p.ln(-7.5f, 10.2f, 7.5f, 10.2f, 1.15f);
    float ys = -7.3f + 6.6f * f;  // top sand surface
    float py = 7.5f - 5.2f * f;   // bottom pile apex
    if (p.solid) {
        float emptyTop[] = {-hw(-7.3f), -7.3f, hw(-7.3f), -7.3f, hw(ys), ys, -hw(ys), ys};
        if (f > 0.01f) p.fillP(emptyTop, 4, p.cut);
        float emptyBot[] = {-hw(7.5f), 7.5f, hw(7.5f), 7.5f, 0.05f, 1.3f, -0.05f, 1.3f};
        p.fillP(emptyBot, 4, p.cut);
    } else if (f < 0.97f) {
        float sand[] = {-hw(ys), ys, hw(ys), ys, 0, -0.7f};
        p.fillP(sand, 3, p.col);
    }
    if (f > 0.02f && f < 0.98f) p.lnC(0, -0.5f, 0, py, 0.6f, p.col);
    float pile[] = {-hw(7.5f) + 0.2f, 7.5f, hw(7.5f) - 0.2f, 7.5f, 0.0f, py};
    if (f > 0.03f) p.fillP(pile, 3, p.col);
}

static void g_timetable(Pen &p, float t)
{
    p.rrS(-9, -7.5f, 18, 17, 2.5f);
    p.ln(-4.5f, -10.5f, -4.5f, -6.2f, 1.0f);
    p.ln(4.5f, -10.5f, 4.5f, -6.2f, 1.0f);
    Color in = p.in();
    p.lnC(-9, -2.5f, 9, -2.5f, 0.8f, in);
    int act = t > 0 ? (int)(t * 1.5f) % 6 : 4;
    for (int r = 0; r < 2; r++)
        for (int q = 0; q < 3; q++) {
            float x = -5.5f + q * 4.2f, y = 0.4f + r * 4.4f;
            bool on = (r * 3 + q) == act;
            if (on) p.rrF(x - 1.5f, y - 1.5f, 3.6f, 3.6f, 0.8f, p.solid ? p.cut : p.col);
            else p.rrF(x - 1.2f, y - 1.2f, 2.8f, 2.8f, 0.5f, p.solid ? p.faint(0.35f) : p.faint(0.35f));
        }
}

static void g_reminder(Pen &p, float t)
{
    // speech bubble with "!"
    float bob = t > 0 ? -0.9f * fmaxf(0, sinf(t * 3.0f)) * (fmodf(t, 3.0f) < 1.1f ? 1.0f : 0.0f) : 0.0f;
    p.rrS(-9, -9.5f, 18, 14, 3.0f);
    float tail[] = {-4.5f, 4.5f, -4.5f, 10.0f, 1.5f, 4.5f};
    if (p.solid) {
        p.fillP(tail, 3, p.col);
    } else {
        p.lnC(-4.5f, 4.5f, -4.5f, 10.0f, 1, p.col);
        p.lnC(-4.5f, 10.0f, 1.5f, 4.5f, 1, p.col);
        p.lnC(-3.6f, 4.5f, 0.8f, 4.5f, 1.4f, p.cut);
    }
    Color in = p.in();
    p.lnC(0, -6.0f + bob, 0, -2.0f + bob, 1.15f, in);
    p.discC(0, 0.8f + bob, 1.15f, in);
}

static void hand(Pen &p, float deg, float len, float wm, Color cc)
{
    float x, y;
    pol(deg, len, x, y);
    p.lnC(0, 0, x, y, wm, cc);
}

static void g_clock(Pen &p, float t)
{
    if (p.solid) p.discC(0, 0, 10.6f, p.col);
    else p.circ(0, 0, 9.6f);
    Color in = p.in();
    if (!p.solid)
        for (int i = 0; i < 4; i++) {
            float x0, y0, x1, y1;
            pol(i * 90.f, 7.2f, x0, y0);
            pol(i * 90.f, 5.6f, x1, y1);
            p.ln(x0, y0, x1, y1, 0.8f);
        }
    float mh = 60.0f + t * 18.0f, hh = 320.0f + t * 1.5f;
    hand(p, mh, 7.0f, 0.85f, in);
    hand(p, hh, 4.6f, 1.05f, in);
    p.discC(0, 0, 1.1f, in);
}

static void g_alarm(Pen &p, float t)
{
    // bell, wiggles for 0.7 s every 3 s
    float wig = 0;
    if (t > 0) {
        float ph = fmodf(t, 3.0f);
        if (ph < 0.8f) wig = sinf(ph * 26.0f) * 12.0f * (1.0f - ph / 0.8f);
    }
    p.setRot(wig, 0, -9.5f);
    float pts[24];
    int n = 0;
    for (int i = 0; i <= 6; i++) {
        float a = (180 + i * 30) * kD2R;
        pts[n * 2] = 6.0f * cosf(a);
        pts[n * 2 + 1] = -2.5f + 6.0f * sinf(a);
        n++;
    }
    const float tail[] = {7.0f, 2.5f, 9.4f, 5.8f, -9.4f, 5.8f, -7.0f, 2.5f};
    for (int i = 0; i < 4; i++) { pts[n * 2] = tail[2 * i]; pts[n * 2 + 1] = tail[2 * i + 1]; n++; }
    p.shapeP(pts, n);
    p.discC(0, -9.2f, 1.2f, p.col);
    p.discC(0, 8.8f, 1.9f, p.col);
}

static void g_settings(Pen &p, float t)
{
    p.setRot(t * 20.0f);
    if (p.solid) {
        float pts[64];
        int n = 0;
        for (int i = 0; i < 8; i++) {
            float a = i * 45.0f;
            const float da[4] = {-15.0f, -9.0f, 9.0f, 15.0f};
            const float rr[4] = {7.6f, 10.4f, 10.4f, 7.6f};
            for (int q = 0; q < 4; q++) {
                float x, y;
                pol(a + da[q], rr[q], x, y);
                pts[n * 2] = x;
                pts[n * 2 + 1] = y;
                n++;
            }
        }
        p.fillP(pts, 32, p.col);
        p.discC(0, 0, 3.4f, p.cut);
    } else {
        p.circ(0, 0, 6.0f);
        p.circ(0, 0, 2.3f, 0.9f);
        for (int i = 0; i < 8; i++) {
            float q[8];
            const float dd[4] = {-14.0f, -8.0f, 8.0f, 14.0f};
            const float rr[4] = {6.2f, 10.2f, 10.2f, 6.2f};
            for (int j = 0; j < 4; j++) pol(i * 45.0f + dd[j], rr[j], q[2 * j], q[2 * j + 1]);
            p.fillP(q, 4, p.col);
        }
    }
}

static void g_wifi(Pen &p, float t)
{
    const float r[3] = {4.6f, 9.0f, 13.4f};
    float wm = p.solid ? 1.15f : 1.0f;
    for (int i = 0; i < 3; i++) {
        float a = 1.0f;
        if (t > 0) {
            float b = 0.5f + 0.5f * cosf(2.0f * kPi * (t * 0.7f - i * 0.16f));
            a = 0.30f + 0.70f * b;
        }
        p.arcS(0, 7.6f, r[i], -43, 43, wm, true, a >= 0.99f ? p.col : mix(p.cut, p.col, u8(a * 255)));
    }
    p.discC(0, 7.6f, p.solid ? 2.1f : 1.5f, p.col);
}

static void g_bluetooth(Pen &p, float t)
{
    const float rune[] = {-5.2f, -5.0f, 5.2f, 4.8f, 0, 10, 0, -10, 5.2f, -4.8f, -5.2f, 5.0f};
    float wm = p.solid ? 1.1f : 1.0f;
    p.strokeP(rune, 6, false, wm);
    if (t > 0) {  // two "radio" ticks blink alternately on the sides
        bool a = fmodf(t, 1.4f) < 0.7f;
        Color c0 = a ? p.col : p.faint(0.45f), c1 = a ? p.faint(0.45f) : p.col;
        p.lnC(-9.0f, -1.5f, -9.0f, 1.5f, 0.9f, c0);
        p.lnC(9.0f, -1.5f, 9.0f, 1.5f, 0.9f, c1);
    }
}

static void g_infrared(Pen &p, float t)
{
    p.rrS(-4.5f, -2.0f, 9, 13, 2.5f);
    Color in = p.in();
    p.discC(0, 2.2f, 1.3f, in);
    p.discC(0, 6.6f, 1.0f, in);
    for (int i = 0; i < 2; i++) {
        float a = t > 0 ? 0.3f + 0.7f * fmaxf(0.0f, cosf(2.0f * kPi * (t * 0.9f - i * 0.18f))) : 1.0f;
        p.arcS(0, -3.8f, 4.4f + i * 4.2f, -48, 48, 1.0f, true, a >= 0.99f ? p.col : mix(p.cut, p.col, u8(a * 255)));
    }
}

static void g_sensor(Pen &p, float t)
{
    float need = -35.0f + 16.0f + (t > 0 ? 38.0f * sinf(t * 1.4f) : 28.0f);
    if (p.solid) {
        p.discC(0, 0.5f, 10.4f, p.col);
        Color in = p.cut;
        for (int i = 0; i < 5; i++) {
            float x, y;
            pol(-80.0f + i * 40.0f, 7.4f, x, y);
            p.discC(x, y + 0.5f, 0.85f, in);
        }
        float x, y;
        pol(need, 6.2f, x, y);
        p.lnC(0, 1.8f, x, y + 1.8f, 1.0f, in);
        p.discC(0, 1.8f, 1.7f, in);
    } else {
        p.arc(0, 0.5f, 9.6f, -125, 125);
        for (int i = 0; i < 3; i++) {
            float x0, y0, x1, y1;
            pol(-70.0f + i * 70.0f, 6.9f, x0, y0);
            pol(-70.0f + i * 70.0f, 5.2f, x1, y1);
            p.ln(x0, y0 + 0.5f, x1, y1 + 0.5f, 0.7f);
        }
        float x, y;
        pol(need, 6.4f, x, y);
        p.ln(0, 1.8f, x, y + 1.8f, 1.0f);
        p.discC(0, 1.8f, 1.6f, p.col);
    }
}

static void g_gpio(Pen &p, float t)
{
    int act = t > 0 ? (int)(t * 4.0f) % 8 : -1;
    auto pc = [&](int i) { return (act < 0 || act == i) ? p.col : p.faint(0.45f); };
    p.rrS(-6, -6, 12, 12, 1.8f);
    const float pp[2] = {-2.8f, 2.8f};
    for (int i = 0; i < 2; i++) {
        p.lnC(-6, pp[i], -10, pp[i], 1.0f, pc(i * 4));
        p.lnC(6, pp[i], 10, pp[i], 1.0f, pc(i * 4 + 1));
        p.lnC(pp[i], -6, pp[i], -10, 1.0f, pc(i * 4 + 2));
        p.lnC(pp[i], 6, pp[i], 10, 1.0f, pc(i * 4 + 3));
    }
    p.discC(0, 0, 1.9f, p.in());
}

static void g_media(Pen &p, float t)
{
    if (p.solid) p.discC(0, 0, 10.6f, p.col);
    else p.circ(0, 0, 9.8f);
    float nudge = t > 0 ? 0.5f * sinf(t * 3.0f) : 0.0f;
    float tri[] = {-3.0f + nudge, -5.4f, -3.0f + nudge, 5.4f, 5.6f + nudge, 0};
    if (p.solid) p.fillP(tri, 3, p.cut);
    else p.fillP(tri, 3, p.col);
}

static void g_music(Pen &p, float t)
{
    float b1 = t > 0 ? 0.7f * sinf(t * 5.0f) : 0.0f, b2 = t > 0 ? 0.7f * sinf(t * 5.0f + 1.6f) : 0.0f;
    p.ln(-3.4f, 6.2f + b1, -3.4f, -7.0f, 1.0f);
    p.ln(6.6f, 4.0f + b2, 6.6f, -9.0f, 1.0f);
    p.ln(-3.4f, -6.6f, 6.6f, -8.6f, 2.0f);
    p.discC(-5.8f, 7.0f + b1, 2.8f, p.col);
    p.discC(4.2f, 4.8f + b2, 2.8f, p.col);
}

static void g_video(Pen &p, float t)
{
    p.rrS(-10, -6, 13.5f, 12, 2.5f);
    float lens[] = {5.0f, -2.2f, 10.5f, -5.6f, 10.5f, 5.6f, 5.0f, 2.2f};
    p.shapeP(lens, 4);
    bool on = t <= 0 || fmodf(t, 1.2f) < 0.8f;
    if (on) p.discC(-6.2f, -2.4f, 1.3f, p.in());
}

static void g_games(Pen &p, float t)
{
    p.rrS(-10.5f, -6, 21, 12, 6.0f);
    Color in = p.in();
    p.lnC(-6.2f, 0, -2.2f, 0, 1.1f, in);
    p.lnC(-4.2f, -2.0f, -4.2f, 2.0f, 1.1f, in);
    int act = t > 0 ? (int)(t * 2.5f) & 1 : 0;
    p.discC(3.4f, -1.5f, act ? 1.7f : 1.25f, in);
    p.discC(6.4f, 1.5f, act ? 1.25f : 1.7f, in);
}

static void g_code(Pen &p, float t)
{
    const float l[] = {-4.2f, -6.0f, -10, 0, -4.2f, 6.0f};
    const float r[] = {4.2f, -6.0f, 10, 0, 4.2f, 6.0f};
    float s = t > 0 ? 0.8f * sinf(t * 2.5f) : 0.0f;
    p.strokeP(l, 3, false, 1.1f);
    p.strokeP(r, 3, false, 1.1f);
    p.ln(2.4f + s, -8.4f, -2.4f + s, 8.4f, 1.1f);
}

static void g_cube(Pen &p, float t)
{
    float ay = (45.0f + t * 30.0f) * kD2R, ax = 35.264f * kD2R;
    float ca = cosf(ay), sa = sinf(ay), cx = cosf(ax), sx = sinf(ax);
    const float s = 5.7f;
    const float light[3] = {-0.35f, 0.82f, 0.45f};
    for (int axis = 0; axis < 3; axis++)
        for (int sign = -1; sign <= 1; sign += 2) {
            float q[4][3];
            static const int uv[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (int i = 0; i < 4; i++) {
                float v[3];
                v[axis] = (float)sign;
                v[(axis + 1) % 3] = (float)uv[i][0];
                v[(axis + 2) % 3] = (float)uv[i][1];
                float x = v[0] * ca + v[2] * sa, z = -v[0] * sa + v[2] * ca, y = v[1];
                float y2 = y * cx - z * sx, z2 = y * sx + z * cx;
                q[i][0] = x;
                q[i][1] = y2;
                q[i][2] = z2;
            }
            float nrm[3] = {0, 0, 0};
            nrm[axis] = (float)sign;
            float nx = nrm[0] * ca + nrm[2] * sa, nz = -nrm[0] * sa + nrm[2] * ca, ny = nrm[1];
            float ny2 = ny * cx - nz * sx, nz2 = ny * sx + nz * cx;
            if (nz2 <= 0.02f) continue;
            float pts[8];
            for (int i = 0; i < 4; i++) {
                pts[i * 2] = q[i][0] * s;
                pts[i * 2 + 1] = -q[i][1] * s;
            }
            if (p.solid) {
                float d = nx * light[0] + ny2 * light[1] + nz2 * light[2];
                float amt = clampf((0.95f - d) * 190.0f, 0, 150);
                p.fillP(pts, 4, mix(p.col, p.cut, u8(amt)));
            } else {
                p.strokeP(pts, 4, true, 1.0f, p.col);
            }
        }
}

static void g_scratch(Pen &p, float t)
{
    (void)t;
    // puzzle piece: square body with a knob on top and one on the right, a socket on the left
    const float x0 = -9.0f, x1 = 4.5f, y0 = -4.0f, y1 = 9.5f, kr = 2.7f, hwk = 1.4f;
    const float dk = sqrtf(kr * kr - hwk * hwk);
    const float tkx = -2.25f, tky = y0 - dk, rkx = x1 + dk, rky = 2.75f;
    if (p.solid) {
        p.rrF(x0, y0, x1 - x0, y1 - y0, 2.0f, p.col);
        p.discC(tkx, tky, kr, p.col);
        p.discC(rkx, rky, kr, p.col);
        p.discC(x0, rky, 2.2f, p.cut);
    } else {
        const float r = 2.0f;
        p.ln(x0 + r, y0, tkx - hwk, y0);
        p.ln(tkx + hwk, y0, x1 - r, y0);
        p.ln(x1, y0 + r, x1, rky - hwk);
        p.ln(x1, rky + hwk, x1, y1 - r);
        p.ln(x1 - r, y1, x0 + r, y1);
        p.ln(x0, y1 - r, x0, rky + 2.2f);
        p.ln(x0, rky - 2.2f, x0, y0 + r);
        float ang = atan2f(hwk, dk) / kD2R;  // half angle of the opening
        p.arc(tkx, tky, kr, -(180.0f - ang), 180.0f - ang);
        p.arc(rkx, rky, kr, -90.0f + ang, 270.0f - ang);
        p.arc(x0, rky, 2.2f, 0.0f, 180.0f);
        p.arc(x0 + r, y0 + r, r, 270, 360);
        p.arc(x1 - r, y0 + r, r, 0, 90);
        p.arc(x1 - r, y1 - r, r, 90, 180);
        p.arc(x0 + r, y1 - r, r, 180, 270);
    }
}

static void g_microbit(Pen &p, float t)
{
    p.rrS(-11, -9, 22, 18, 3.0f);
    static const char *kHeart[5] = {".#.#.", "#####", "#####", ".###.", "..#.."};
    float beat = t > 0 ? fmaxf(0.0f, sinf(t * 6.0f)) : 0.0f;
    for (int r = 0; r < 5; r++)
        for (int q = 0; q < 5; q++) {
            float x = (q - 2) * 2.7f, y = (r - 2) * 2.7f - 0.4f;
            bool on = kHeart[r][q] == '#';
            if (on) p.discC(x, y, 1.0f + 0.3f * beat, p.in());
            else p.discC(x, y, 0.55f, p.solid ? p.faint(0.35f) : p.faint(0.45f));
        }
    p.discC(-8.1f, 0.6f, 1.15f, p.in());
    p.discC(8.1f, 0.6f, 1.15f, p.in());
}

static void g_files(Pen &p, float t)
{
    float open = t > 0 ? 0.6f * sinf(t * 2.0f) : 0.0f;
    const float f[] = {-10.5f, -7.5f, -4.5f, -7.5f, -2.0f, -5.0f, 10.5f, -5.0f, 10.5f, 8.5f, -10.5f, 8.5f};
    p.shapeP(f, 6);
    if (p.solid) p.lnC(-9.5f, -1.2f - open, 9.5f, -1.2f - open, 0.7f, p.cut);
    else p.ln(-10.5f, -1.4f - open, 10.5f, -1.4f - open, 0.85f);
}

static void g_usb(Pen &p, float t)
{
    p.ln(0, 8.0f, 0, -8.0f, 1.0f);
    float head[] = {0, -11.5f, -2.5f, -7.4f, 2.5f, -7.4f};
    p.fillP(head, 3, p.col);
    p.discC(0, 8.4f, 2.2f, p.col);
    const float lb[] = {0, 2.5f, -5.0f, -0.8f, -5.0f, -4.0f};
    const float rb[] = {0, -0.5f, 5.0f, -3.8f, 5.0f, -6.0f};
    p.strokeP(lb, 3, false, 1.0f);
    p.strokeP(rb, 3, false, 1.0f);
    float sq[] = {-6.6f, -4.0f, -3.4f, -4.0f, -3.4f, -7.2f, -6.6f, -7.2f};
    p.fillP(sq, 4, p.col);
    float pulse = t > 0 ? 0.35f * (0.5f + 0.5f * sinf(t * 4.0f)) : 0.0f;
    p.discC(5.0f, -7.4f, 2.0f + pulse, p.col);
}

static void g_battery(Pen &p, float t)
{
    p.rrS(-11, -5.5f, 19, 11, 2.5f);
    float nub[] = {8.6f, -2.2f, 11, -2.2f, 11, 2.2f, 8.6f, 2.2f};
    p.fillP(nub, 4, p.col);
    int lit = t > 0 ? (int)fmodf(t * 1.4f, 4.0f) : 3;
    Color in = p.in();
    for (int i = 0; i < 3; i++)
        if (i < lit) {
            float x = -8.2f + i * 4.7f;
            float b[] = {x, -2.8f, x + 3.4f, -2.8f, x + 3.4f, 2.8f, x, 2.8f};
            p.fillP(b, 4, in);
        }
}

static void g_moon(Pen &p, float t)
{
    const float R = 9.4f, r = 7.5f, ix = 4.6f, iy = -3.8f;
    float d = sqrtf(ix * ix + iy * iy);
    float a = (R * R - r * r + d * d) / (2 * d), h = sqrtf(R * R - a * a);
    float ux = ix / d, uy = iy / d, vx = -uy, vy = ux;
    float p1x = a * ux + h * vx, p1y = a * uy + h * vy, p2x = a * ux - h * vx, p2y = a * uy - h * vy;
    float o1 = atan2f(p1y, p1x) / kD2R, o2 = atan2f(p2y, p2x) / kD2R;
    if (o2 < o1) o2 += 360.0f;
    float i2 = atan2f(p2y - iy, p2x - ix) / kD2R, i1 = atan2f(p1y - iy, p1x - ix) / kD2R;
    if (i2 < i1) i2 += 360.0f;
    // outer arc (math deg, y down, clockwise) from p1 to p2 the long way; inner arc from p2 back to p1
    float outA0 = o1, outA1 = o2 + (o2 < o1 ? 360 : 0);
    // we want the arc that goes away from the inner circle: from p1 increasing to p2 passing the far side
    if (outA1 - outA0 < 180.0f) outA1 = outA0 + (360.0f - (outA1 - outA0));
    if (p.solid) {
        float pts[48];
        int n = 0;
        for (int i = 0; i <= 9; i++) {
            float aa = (outA0 + (outA1 - outA0) * i / 9.0f) * kD2R;
            pts[n * 2] = R * cosf(aa);
            pts[n * 2 + 1] = R * sinf(aa);
            n++;
        }
        float in0 = i2, in1 = i1;
        if (in1 > in0) in0 += 360.0f;
        // inner arc: from p2 decreasing angle through the side facing the outer centre to p1
        for (int i = 0; i <= 9; i++) {
            float aa = (in0 + (in1 - in0) * i / 9.0f) * kD2R;
            pts[n * 2] = ix + r * cosf(aa);
            pts[n * 2 + 1] = iy + r * sinf(aa);
            n++;
        }
        p.fillP(pts, n, p.col);
    } else {
        p.arc(0, 0, R, outA0 + 90.0f, outA1 + 90.0f);
        float in0 = i1, in1 = i2;
        if (in1 < in0) in1 += 360.0f;
        float sweep = in1 - in0;
        if (sweep > 180.0f) { in0 = i2; in1 = i1; if (in1 < in0) in1 += 360.0f; }
        p.arc(ix, iy, r, in0 + 90.0f, in1 + 90.0f);
    }
    // twinkling stars
    float tw = t > 0 ? 0.5f + 0.5f * sinf(t * 2.6f) : 1.0f;
    float sz = 0.9f + 2.2f * tw;
    float cxs = 7.0f, cys = -6.0f;
    float star[16];
    for (int i = 0; i < 8; i++) {
        float rr = (i & 1) ? sz * 0.32f : sz;
        float aa = i * 45.0f * kD2R;
        star[i * 2] = cxs + rr * sinf(aa);
        star[i * 2 + 1] = cys - rr * cosf(aa);
    }
    p.fillP(star, 8, p.col);
    float tw2 = t > 0 ? 0.5f + 0.5f * sinf(t * 2.6f + 2.4f) : 1.0f;
    p.discC(9.2f, 4.2f, 0.55f + 0.5f * tw2, p.col);
}

static void g_power(Pen &p, float t)
{
    (void)t;
    p.arc(0, 1.0f, 8.6f, 40, 320, p.solid ? 1.15f : 1.0f);
    p.ln(0, -10.5f, 0, -1.8f, p.solid ? 1.15f : 1.0f);
}

static void g_sleep(Pen &p, float t)
{
    const float big[] = {-7.5f, -3.0f, 1.5f, -3.0f, -7.5f, 8.0f, 1.5f, 8.0f};
    p.strokeP(big, 4, false, 1.1f);
    float f = t > 0 ? fmodf(t * 0.5f, 1.0f) : 0.3f;
    float dx = f * 2.0f, dy = -f * 3.0f;
    float al = t > 0 ? clampf(sinf(f * kPi) * 1.6f, 0, 1) : 1.0f;
    const float sm[] = {4.0f + dx, -10.0f + dy, 9.0f + dx, -10.0f + dy, 4.0f + dx, -4.5f + dy, 9.0f + dx, -4.5f + dy};
    p.strokeP(sm, 4, false, 0.95f, mix(p.cut, p.col, u8(al * 255)));
}

static void g_swap(Pen &p, float t)
{
    float s = t > 0 ? 0.9f * sinf(t * 3.0f) : 0.0f;
    p.ln(-9.0f, -4.2f, 8.5f + s, -4.2f, 1.0f);
    const float h1[] = {4.2f + s, -8.8f, 9.0f + s, -4.2f, 4.2f + s, 0.4f};
    p.strokeP(h1, 3, false, 1.0f);
    p.ln(9.0f, 4.8f, -8.5f - s, 4.8f, 1.0f);
    const float h2[] = {-4.2f - s, 0.2f, -9.0f - s, 4.8f, -4.2f - s, 9.4f};
    p.strokeP(h2, 3, false, 1.0f);
}

static void g_info(Pen &p, float t)
{
    (void)t;
    if (p.solid) p.discC(0, 0, 10.6f, p.col);
    else p.circ(0, 0, 9.8f);
    Color in = p.in();
    p.discC(0, -4.3f, 1.25f, in);
    p.lnC(0, -0.8f, 0, 5.6f, 1.15f, in);
}

static void g_back(Pen &p, float t)
{
    float n = t > 0 ? -1.0f * (0.5f + 0.5f * sinf(t * 4.0f)) : 0.0f;
    float w = p.solid ? 1.15f : 1.0f;
    p.ln(-9.0f + n, 0, 9.5f, 0, w);
    const float h[] = {-3.2f + n, -6.0f, -9.2f + n, 0, -3.2f + n, 6.0f};
    p.strokeP(h, 3, false, w);
}

static void g_check(Pen &p, float t)
{
    const float c[] = {-8.0f, 0.6f, -3.0f, 5.8f, 8.2f, -5.8f};
    float f = 1.0f;
    if (t > 0) f = clampf(fmodf(t, 2.6f) / 0.45f, 0, 1);
    p.strokePartial(c, 3, smooth01(f), p.solid ? 1.2f : 1.15f);
}

static void g_cross(Pen &p, float t)
{
    (void)t;
    float w = p.solid ? 1.2f : 1.1f;
    p.ln(-6.5f, -6.5f, 6.5f, 6.5f, w);
    p.ln(6.5f, -6.5f, -6.5f, 6.5f, w);
}

static void g_plus(Pen &p, float t)
{
    if (t > 0) {
        float ph = fmodf(t, 3.0f);
        if (ph > 2.5f) p.setRot(90.0f * smooth01((ph - 2.5f) / 0.5f));
    }
    float w = p.solid ? 1.2f : 1.1f;
    p.ln(-8.0f, 0, 8.0f, 0, w);
    p.ln(0, -8.0f, 0, 8.0f, w);
}

static void g_trash(Pen &p, float t)
{
    float lift = 0;
    if (t > 0) {
        float ph = fmodf(t, 3.0f);
        if (ph < 0.6f) lift = 1.8f * sinf(ph / 0.6f * kPi);
    }
    const float body[] = {-6.4f, -3.4f, -5.4f, 9.6f, 5.4f, 9.6f, 6.4f, -3.4f};
    p.shapeP(body, 4);
    float w = p.solid ? 1.2f : 1.05f;
    p.ln(-8.6f, -5.6f - lift, 8.6f, -5.6f - lift, w);
    const float hd[] = {-3.0f, -5.8f - lift, -3.0f, -8.6f - lift, 3.0f, -8.6f - lift, 3.0f, -5.8f - lift};
    p.strokeP(hd, 4, false, 1.0f);
    Color in = p.in();
    p.lnC(-2.2f, 0, -2.0f, 6.2f, 0.85f, in);
    p.lnC(2.2f, 0, 2.0f, 6.2f, 0.85f, in);
}

static void g_edit(Pen &p, float t)
{
    float wob = t > 0 ? 3.0f * sinf(t * 5.0f) * (0.5f + 0.5f * sinf(t * 1.1f)) : 0.0f;
    float f = t > 0 ? clampf(0.45f + 0.55f * sinf(t * 1.1f), 0.1f, 1.0f) : 1.0f;  // underline being written
    p.ln(-10.0f, 10.4f, -10.0f + 14.0f * f, 10.4f, 0.9f);
    p.setRot(40.0f + wob);
    const float body[] = {-2.9f, -10.0f, 2.9f, -10.0f, 2.9f, 3.6f, 0, 9.4f, -2.9f, 3.6f};
    p.shapeP(body, 5);
    Color in = p.in();
    p.lnC(-2.9f, -6.0f, 2.9f, -6.0f, 0.85f, in);
    p.lnC(-2.9f, 3.6f, 2.9f, 3.6f, p.solid ? 0.7f : 0.85f, in);
}

static void g_sdcard(Pen &p, float t)
{
    const float s[] = {-7.0f, -10.0f, 3.0f, -10.0f, 7.0f, -6.0f, 7.0f, 10.0f, -7.0f, 10.0f};
    p.shapeP(s, 5);
    Color in = p.in();
    int act = t > 0 ? (int)(t * 3.0f) % 4 : -1;
    for (int i = 0; i < 4; i++) {
        float x = -4.2f + i * 2.5f;
        Color cc = (act >= 0 && act != i) ? (p.solid ? mix(p.cut, p.col, 120) : p.faint(0.4f)) : in;
        if (p.solid) cc = (act >= 0 && act != i) ? mix(p.col, p.cut, 130) : p.cut;
        p.lnC(x, -8.0f, x, -3.4f, 0.8f, cc);
    }
    if (!p.solid) p.rrL(-3.5f, 1.5f, 7.0f, 5.0f, 1.0f, 0.8f, p.col);
    else p.rrF(-3.5f, 1.5f, 7.0f, 5.0f, 1.0f, p.cut);
}

static void g_sun(Pen &p, float t)
{
    p.setRot(t * 12.0f);
    if (p.solid) p.discC(0, 0, 5.6f, p.col);
    else p.circ(0, 0, 4.6f);
    for (int i = 0; i < 8; i++) {
        float x0, y0, x1, y1;
        pol(i * 45.0f, 7.8f, x0, y0);
        pol(i * 45.0f, (i & 1) ? 9.6f : 10.8f, x1, y1);
        p.ln(x0, y0, x1, y1, 1.0f);
    }
}

static void g_school(Pen &p, float t)
{
    // open book
    float lift = t > 0 ? 0.8f * (0.5f + 0.5f * sinf(t * 2.0f)) : 0.0f;
    const float l[] = {-0.9f, -5.6f, -5.2f, -8.4f, -10.8f, -6.2f, -10.8f, 7.4f, -5.2f, 5.2f, -0.9f, 8.4f};
    const float r[] = {0.9f, -5.6f, 5.2f, -8.4f - lift, 10.8f, -6.2f, 10.8f, 7.4f, 5.2f, 5.2f, 0.9f, 8.4f};
    p.shapeP(l, 6);
    p.shapeP(r, 6);
    Color in = p.in();
    p.lnC(-8.4f, -2.2f, -3.2f, -3.8f, 0.7f, in);
    p.lnC(-8.4f, 0.8f, -3.2f, -0.8f, 0.7f, in);
    p.lnC(3.2f, -3.8f - lift * 0.5f, 8.4f, -2.2f - lift * 0.5f, 0.7f, in);
    p.lnC(3.2f, -0.8f, 8.4f, 0.8f, 0.7f, in);
}

static void g_studio(Pen &p, float t)
{
    const float bolt[] = {3.6f, -11.0f, -6.0f, 2.2f, -0.8f, 2.2f, -3.6f, 11.0f, 6.4f, -3.2f, 0.8f, -3.2f};
    p.shapeP(bolt, 6, 1.0f);
    float tw = t > 0 ? 0.5f + 0.5f * sinf(t * 4.0f) : 1.0f;
    float sz = 1.2f + 2.4f * tw, cxs = -7.6f, cys = -7.0f;
    float star[16];
    for (int i = 0; i < 8; i++) {
        float rr = (i & 1) ? sz * 0.3f : sz;
        float aa = i * 45.0f * kD2R;
        star[i * 2] = cxs + rr * sinf(aa);
        star[i * 2 + 1] = cys - rr * cosf(aa);
    }
    p.fillP(star, 8, p.col);
}

static const char *const kNames[] = {
    "none", "notes", "calculator", "timer", "timetable", "reminder", "clock", "alarm", "settings",
    "wifi", "bluetooth", "infrared", "sensor", "gpio", "media", "music", "video", "games",
    "code", "cube3d", "scratch", "microbit", "files", "usb", "battery", "moon", "power", "sleep",
    "swap", "info", "back", "check", "cross", "plus", "trash", "edit", "sdcard", "sun", "school", "studio"};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == (size_t)IconId::Count, "icon name table out of sync");

}  // namespace

const char *icon_name(IconId id) { return (size_t)id < (size_t)IconId::Count ? kNames[(size_t)id] : "?"; }

void icon(Canvas &c, IconId id, float cx, float cy, float size, Color col, IconStyle style, float t, int cut, float rot_deg)
{
    if (id == IconId::None || size < 3.0f) return;
    Color cutc = cut < 0 ? theme().bg : (Color)cut;
    Pen p(c, cx, cy, size, col, cutc, style == IconStyle::Solid, rot_deg);
    switch (id) {
        case IconId::Notes: g_notes(p, t); break;
        case IconId::Calculator: g_calculator(p, t); break;
        case IconId::Timer: g_timer(p, t); break;
        case IconId::Timetable: g_timetable(p, t); break;
        case IconId::Reminder: g_reminder(p, t); break;
        case IconId::Clock: g_clock(p, t); break;
        case IconId::Alarm: g_alarm(p, t); break;
        case IconId::Settings: g_settings(p, t); break;
        case IconId::Wifi: g_wifi(p, t); break;
        case IconId::Bluetooth: g_bluetooth(p, t); break;
        case IconId::Infrared: g_infrared(p, t); break;
        case IconId::Sensor: g_sensor(p, t); break;
        case IconId::Gpio: g_gpio(p, t); break;
        case IconId::Media: g_media(p, t); break;
        case IconId::Music: g_music(p, t); break;
        case IconId::Video: g_video(p, t); break;
        case IconId::Games: g_games(p, t); break;
        case IconId::Code: g_code(p, t); break;
        case IconId::Cube3d: g_cube(p, t); break;
        case IconId::Scratch: g_scratch(p, t); break;
        case IconId::Microbit: g_microbit(p, t); break;
        case IconId::Files: g_files(p, t); break;
        case IconId::Usb: g_usb(p, t); break;
        case IconId::Battery: g_battery(p, t); break;
        case IconId::Moon: g_moon(p, t); break;
        case IconId::Power: g_power(p, t); break;
        case IconId::Sleep: g_sleep(p, t); break;
        case IconId::Swap: g_swap(p, t); break;
        case IconId::Info: g_info(p, t); break;
        case IconId::Back: g_back(p, t); break;
        case IconId::Check: g_check(p, t); break;
        case IconId::Cross: g_cross(p, t); break;
        case IconId::Plus: g_plus(p, t); break;
        case IconId::Trash: g_trash(p, t); break;
        case IconId::Edit: g_edit(p, t); break;
        case IconId::Sdcard: g_sdcard(p, t); break;
        case IconId::Sun: g_sun(p, t); break;
        case IconId::School: g_school(p, t); break;
        case IconId::Studio: g_studio(p, t); break;
        default: break;
    }
}

}  // namespace jx::ui
