// The Moth logo, vector-drawn with jx_gfx (no ESP-IDF dependency: the simulator renders it too).
#include "jx_splash.h"

namespace jx::shell {

// ================================================================ the logo
// Outline traced from brand/moth-clean.jpg (the project's own artwork), in that image's pixel space (left half;
// the right half is mirrored around x = 965). Centre of the drawing: (965, 967); wingspan 1214.
namespace {
constexpr float kCx = 965, kCy = 967, kSpan = 1214;

const float kFore[] = {358, 682, 437, 657, 585, 692, 880, 866, 872, 935, 548, 995, 440, 855, 360, 750};
const float kHind[] = {600, 1010, 880, 950, 895, 985, 822, 1185, 755, 1208, 640, 1165, 572, 1090, 578, 1035};
const float kThorax[] = {900, 860, 1030, 860, 1058, 905, 1040, 1000, 1000, 1025, 930, 1025, 890, 1000, 872, 905};
const float kAbdomen[] = {898, 1040, 1032, 1040, 1035, 1100, 1015, 1220, 965, 1282, 915, 1220, 895, 1100};
// Vein polylines (3 points each), left side
const float kVeins[][6] = {
    {362, 748, 598, 722, 875, 880}, {441, 853, 640, 838, 874, 905}, {500, 925, 700, 905, 872, 925},
    {585, 692, 640, 790, 870, 880}, {578, 1035, 740, 1000, 885, 970}, {640, 1165, 780, 1060, 888, 975},
    {755, 1208, 790, 1080, 890, 980},
};
const float kAntenna[] = {942, 778, 915, 745, 835, 700, 800, 655};

struct Xf {
    float cx, cy, s, open;
    float x(float px, bool wing) const { return cx + (px - kCx) * s * (wing ? open : 1.0f); }
    float y(float py) const { return cy + (py - kCy) * s; }
};

void poly(Canvas &c, const Xf &t, const float *pts, int n, bool mirror, bool wing, Color col)
{
    float xy[20];
    for (int i = 0; i < n; i++) {
        float px = mirror ? 2 * kCx - pts[2 * i] : pts[2 * i];
        xy[2 * i] = t.x(px, wing);
        xy[2 * i + 1] = t.y(pts[2 * i + 1]);
    }
    c.fillPolygon(xy, n, col);
}

void seg(Canvas &c, const Xf &t, float x0, float y0, float x1, float y1, bool mirror, bool wing, Color col, float w)
{
    if (mirror) { x0 = 2 * kCx - x0; x1 = 2 * kCx - x1; }
    c.line(t.x(x0, wing), t.y(y0), t.x(x1, wing), t.y(y1), col, w);
}
}  // namespace

void draw_moth_logo(Canvas &c, float cx, float cy, float width_px, float open, Color wing, Color vein, Color accent)
{
    if (open < 0) open = 0;
    if (open > 1) open = 1;
    Xf t = {cx, cy, width_px / kSpan, 0.22f + 0.78f * open};
    float vw = width_px / 160.0f;  // vein width
    if (vw < 0.8f) vw = 0.8f;
    Color body = mix(wing, vein, 60);
    for (int m = 0; m < 2; m++) {
        bool mir = m == 1;
        poly(c, t, kHind, 8, mir, true, wing);
        poly(c, t, kFore, 8, mir, true, mix(wing, 0xFFFF, 14));
        for (const auto &v : kVeins) {
            seg(c, t, v[0], v[1], v[2], v[3], mir, true, vein, vw);
            seg(c, t, v[2], v[3], v[4], v[5], mir, true, vein, vw);
        }
        // accent marks: a "circuit" trace with a node on the fore wing, a dash, and a node + dash on the hind wing
        if (open > 0.6f) {
            float r = width_px / 120.0f;
            if (r < 1.0f) r = 1.0f;
            float aw = vw * 1.3f;
            float dx = mir ? 2 * kCx - 493 : 493;
            c.fillCircle(t.x(dx, true), t.y(782), r, accent);
            seg(c, t, 540, 780, 575, 778, mir, true, accent, aw);
            seg(c, t, 575, 778, 625, 815, mir, true, accent, aw);
            seg(c, t, 515, 890, 560, 880, mir, true, accent, aw);
            dx = mir ? 2 * kCx - 757 : 757;
            c.fillCircle(t.x(dx, true), t.y(1148), r, accent);
            seg(c, t, 718, 1130, 738, 1107, mir, true, accent, aw);
        }
        // antenna
        for (int i = 0; i < 3; i++)
            seg(c, t, kAntenna[2 * i], kAntenna[2 * i + 1], kAntenna[2 * i + 2], kAntenna[2 * i + 3], mir, false, wing,
                vw * 1.4f);
    }
    // body
    poly(c, t, kAbdomen, 7, false, false, body);
    poly(c, t, kThorax, 8, false, false, mix(body, 0xFFFF, 10));
    c.fillCircle(t.x(965, false), t.y(805), 48 * t.s, mix(body, 0xFFFF, 6));
    static const float kSegY[3] = {1090, 1140, 1190}, kSegHalf[3] = {62, 56, 44};
    for (int i = 0; i < 3; i++) {
        float y = kSegY[i], half = kSegHalf[i];
        c.line(t.x(965 - half, false), t.y(y), t.x(965 + half, false), t.y(y), vein, vw);
    }
    seg(c, t, 925, 900, 925, 940, false, false, accent, vw * 1.3f);
    seg(c, t, 1005, 900, 1005, 940, false, false, accent, vw * 1.3f);
}

void draw_logo_screen(Canvas &c, const ui::Theme &th, float open, const char *now, const char *version, int steps,
                      int expected)
{
    const int W = c.width(), H = c.height();
    c.fillRect(0, 0, W, H, th.bg);
    float k = open < 0 ? 0 : open > 1 ? 1 : open;
    k = 1 - (1 - k) * (1 - k) * (1 - k);  // ease out
    draw_moth_logo(c, W / 2.0f, 46, 132, k, mix(th.surface2, th.text, 30), th.bg, th.accent);
    c.text(*th.f_title, W / 2, 84, "Moth OS", th.text, Align::Center);
    c.textClip(*th.f_small, 8, 112, 150, now, th.text_dim);
    c.textClip(*th.f_small, 160, 112, W - 168, version, th.text_dim, Align::Right);
    int w = expected > 0 ? (W - 16) * steps / expected : 0;
    c.fillRect(8, 129, W - 16, 2, th.surface2);
    c.fillRect(8, 129, w, 2, th.accent);
}

void draw_log_screen(Canvas &c, const ui::Theme &th, const BootLine *lines, int n)
{
    const int W = c.width(), H = c.height();
    c.fillRect(0, 0, W, H, hex(0x000000));
    const Font &f = *th.f_mono;
    int lh = f.line_height ? f.line_height : 11;
    int fit = (H - 2) / lh;
    int first = n > fit ? n - fit : 0;
    int y = 1;
    for (int i = first; i < n; i++, y += lh) {
        const BootLine &l = lines[i];
        int x = 2;
        if (l.kind == BootLine::Step) {
            if (l.ok) {
                x += c.text(f, x, y, "[ ", th.text_dim);
                x += c.text(f, x, y, "OK", th.ok);
                x += c.text(f, x, y, " ] ", th.text_dim);
            } else x += c.text(f, x, y, "[ .. ] ", th.text_dim);
            c.textClip(f, x, y, W - x - 2, l.text, hex(0xE8E8E8));
        } else {
            Color col = l.kind == BootLine::Err ? th.danger : l.kind == BootLine::Warn ? th.warn : hex(0x8A8F8D);
            c.textClip(f, x, y, W - x - 2, l.text, col);
        }
    }
}

}  // namespace jx::shell
