// Small theme-aware drawing helpers: switch, progress bar, spinner, key caps, chevron.
#include "widget_util.h"
#include "jx_assets.h"

namespace jx::ui {
using namespace wu;

void draw_chevron(Canvas &c, float cx, float cy, float s, Color col, int dir, float width)
{
    float a = s * 0.55f;
    switch (dir) {
        case 0:
            c.line(cx - a, cy - s, cx + a, cy, col, width);
            c.line(cx + a, cy, cx - a, cy + s, col, width);
            break;
        case 1:
            c.line(cx + a, cy - s, cx - a, cy, col, width);
            c.line(cx - a, cy, cx + a, cy + s, col, width);
            break;
        case 2:
            c.line(cx - s, cy + a, cx, cy - a, col, width);
            c.line(cx, cy - a, cx + s, cy + a, col, width);
            break;
        default:
            c.line(cx - s, cy - a, cx, cy + a, col, width);
            c.line(cx, cy + a, cx + s, cy - a, col, width);
            break;
    }
}

void draw_switch(Canvas &c, int x, int y, bool on, float anim, bool on_accent)
{
    const Theme &th = theme();
    float a = anim < 0 ? (on ? 1.0f : 0.0f) : clampf(anim, 0, 1);
    const int W = kSwitchW, H = kSwitchH;
    if (bold(th)) {
        // STUDIO: square-ish slab, knob slides, lime when on
        Color track, knob, edge;
        if (on_accent) {
            track = th.on_accent;
            knob = mixf(mixf(th.accent, th.on_accent, 0.35f), th.accent2, a);
            edge = th.on_accent;
        } else {
            track = mixf(th.surface2, th.accent2, a);
            knob = mixf(th.text_dim, th.on_accent, a);
            edge = mixf(th.line, th.accent2, a);
        }
        c.fillRoundRect(x, y, W, H, 3, track);
        if (!on_accent) c.roundRect(x, y, W, H, 3, edge, 1);
        int kx = x + 2 + iround((W - 4 - 10) * a);
        c.fillRoundRect(kx, y + 2, 10, H - 4, 2, knob);
    } else {
        // SCHOOL: soft pill with a round white knob
        Color track = mixf(th.line, th.accent, a);
        c.fillRoundRect(x, y, W, H, H / 2, track);
        float kx = x + 7.0f + (W - 14.0f) * a;
        c.fillCircle(kx, y + H * 0.5f + 0.5f, 5.0f, mixf(th.text_dim, th.bg2, 0.9f), 70);  // soft shadow
        c.fillCircle(kx, y + H * 0.5f, 5.0f, th.surface);
    }
}

void draw_progress_bar(Canvas &c, Rect r, float v)
{
    const Theme &th = theme();
    v = clampf(v, 0, 1);
    if (bold(th)) {
        c.fillRect(r.x, r.y, r.w, r.h, th.surface2);
        int w = iround((r.w - 2) * v);
        if (w > 0) {
            c.fillRect(r.x + 1, r.y + 1, w, r.h - 2, th.accent);
            if (w > 4) c.fillRect(r.x + 1 + w - 3, r.y + 1, 3, r.h - 2, th.accent2);
        }
    } else {
        int rad = r.h / 2;
        c.fillRoundRect(r.x, r.y, r.w, r.h, rad, th.line);
        int w = iround(r.w * v);
        if (w > 0) c.fillRoundRect(r.x, r.y, w < r.h ? r.h : w, r.h, rad, th.accent);
    }
}

void draw_spinner(Canvas &c, float cx, float cy, float r, float t)
{
    const Theme &th = theme();
    if (bold(th)) {
        int head = (int)(t * 12.0f) % 8;
        for (int i = 0; i < 8; i++) {
            float a = i * 45.0f * kPi / 180.0f;
            int age = (head - i + 8) % 8;
            float f = 1.0f - age / 8.0f;
            Color col = mixf(th.surface2, age == 0 ? th.accent2 : th.accent, f);
            c.line(cx + sinf(a) * r * 0.55f, cy - cosf(a) * r * 0.55f, cx + sinf(a) * r, cy - cosf(a) * r, col, 2.4f);
        }
    } else {
        float th_w = 1.8f;
        c.ring(cx, cy, r, th_w, th.line);
        float a0 = fmodf(t * 260.0f, 360.0f);
        c.arc(cx, cy, r, th_w, a0, a0 + 110.0f, th.accent, true);
    }
}

// ---- key caps ----
static bool is_arrow_token(const char *k)
{
    if (!k || !*k) return false;
    for (; *k; k++)
        if (*k != '^' && *k != 'v' && *k != '<' && *k != '>') return false;
    return true;
}
static int cap_w(const char *key, const Font &f)
{
    int w = Canvas::textWidth(f, key) + 8;
    return w < 14 ? 14 : w;
}
static void draw_cap(Canvas &c, int x, int y, int w, const char *key, char arrow)
{
    const Theme &th = theme();
    const Font &f = *th.f_status;
    const int h = 13;
    Color ink;
    if (bold(th)) {
        c.fillRoundRect(x, y, w, h, 2, th.surface2);
        c.roundRect(x, y, w, h, 2, th.accent2, 1);
        ink = th.accent2;
    } else {
        c.fillRoundRect(x, y + 1, w, h, 3, th.line);  // key depth
        c.fillRoundRect(x, y, w, h, 3, th.surface);
        c.roundRect(x, y, w, h, 3, th.line, 1);
        ink = th.text;
    }
    if (arrow) {
        float cx = x + w * 0.5f, cy = y + h * 0.5f;
        float s = 2.6f;
        switch (arrow) {
            case '^': c.fillTriangle(cx - s, cy + s * 0.6f, cx + s, cy + s * 0.6f, cx, cy - s * 0.9f, ink); break;
            case 'v': c.fillTriangle(cx - s, cy - s * 0.6f, cx + s, cy - s * 0.6f, cx, cy + s * 0.9f, ink); break;
            case '<': c.fillTriangle(cx + s * 0.6f, cy - s, cx + s * 0.6f, cy + s, cx - s * 0.9f, cy, ink); break;
            default: c.fillTriangle(cx - s * 0.6f, cy - s, cx - s * 0.6f, cy + s, cx + s * 0.9f, cy, ink); break;
        }
    } else {
        c.text(f, x + w / 2, y + (h - f.line_height) / 2 + 0, key, ink, Align::Center);
    }
}

int key_hint_width(const char *key, const char *label)
{
    const Theme &th = theme();
    int w;
    if (is_arrow_token(key)) w = (int)strlen(key) * 14 + ((int)strlen(key) - 1) * 2;
    else w = cap_w(key, *th.f_status);
    if (label && *label) w += 4 + Canvas::textWidth(*th.f_small, label);
    return w;
}

// max_w < 0: no limit. Otherwise a label that does not fit fades out at max_w (only when one hint alone is too wide).
static int key_hint_at(Canvas &c, int x, int y, const char *key, const char *label, int max_w)
{
    const Theme &th = theme();
    int x0 = x;
    if (is_arrow_token(key)) {
        for (const char *k = key; *k; k++) {
            draw_cap(c, x, y, 14, nullptr, *k);
            x += 16;
        }
        x -= 2;
    } else {
        int w = cap_w(key, *th.f_status);
        draw_cap(c, x, y, w, key, 0);
        x += w;
    }
    if (label && *label) {
        const Font &f = *th.f_small;
        x += 4;
        int ly = y + (13 - f.line_height) / 2;
        if (max_w >= 0) x += c.textClip(f, x, ly, x0 + max_w - x, label, th.text_dim);
        else x += c.text(f, x, ly, label, th.text_dim);
    }
    return x - x0;
}

int draw_key_hint(Canvas &c, int x, int y, const char *key, const char *label)
{
    return key_hint_at(c, x, y, key, label, -1);
}

int draw_key_hints(Canvas &c, Rect area, int y, const KeyHint *h, int n)
{
    // Hints come most important first. A row that is too wide first tightens its gaps, then drops whole hints
    // from the end: a hint is never cut and never ends in "...".
    const int avail = area.w - 6;
    auto row_w = [&](int k, int gap) {
        int t = 0;
        for (int i = 0; i < k; i++) t += key_hint_width(h[i].key, h[i].label) + (i ? gap : 0);
        return t;
    };
    int gap = 9;
    int total = row_w(n, gap);
    if (total > avail) {
        gap = 5;
        while (n > 1 && (total = row_w(n, gap)) > avail) n--;
        total = row_w(n, gap);
    }
    if (n <= 0) return 0;
    if (total > avail) {  // a single hint wider than the area: its label fades at the edge
        int x = area.x + 3;
        return key_hint_at(c, x, y, h[0].key, h[0].label, avail);
    }
    int x = area.x + (area.w - total) / 2;
    for (int i = 0; i < n; i++) x += draw_key_hint(c, x, y, h[i].key, h[i].label) + gap;
    return total;
}

int draw_text_lines(Canvas &c, const Font &f, Rect box, const char *text, Color col, Align a, int loops)
{
    if (!text || box.w <= 0) return 0;
    const int lh = f.line_height;
    const int cap = box.h / lh;
    const int n = Canvas::textBoxMeasure(f, box.w, text);
    if (n >= 1 && n <= (cap < 1 ? 1 : cap)) {
        int y = box.y + (box.h - n * lh) / 2;
        if (n == 1) c.textClip(f, box.x, y, box.w, text, col, a);
        else c.textBox(f, {box.x, (int16_t)y, box.w, (int16_t)(n * lh)}, text, col, a);
        return n;
    }
    draw_marquee(c, f, box.x, box.y + (box.h - lh) / 2, box.w, text, col, a, 255, loops);
    return 1;
}

int draw_hint_line(Canvas &c, const Font &f, int x, int y, int w, const char *text, Color col, Align a)
{
    if (!text) return 0;
    static const char kSep[] = "  \xC2\xB7  ";  // "  ·  "
    size_t n = strlen(text);
    // drop the last part while the line is too wide and there is a part to drop
    while (Canvas::textWidthN(f, text, n) > w) {
        const char *cut = nullptr;
        for (const char *p = strstr(text, kSep); p && (size_t)(p - text) < n; p = strstr(p + 1, kSep)) cut = p;
        if (!cut) break;
        n = (size_t)(cut - text);
    }
    char buf[96];
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, text, n);
    buf[n] = 0;
    return c.textClip(f, x, y, w, buf, col, a);  // a single part still too wide fades at the edge
}

}  // namespace jx::ui
