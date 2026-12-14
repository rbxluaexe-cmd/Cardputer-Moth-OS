// Charging screen picture (platform-free). See jx_charge.h.
#include "jx_charge.h"
#include <math.h>
#include <stdio.h>

namespace jx::shell {

namespace {
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
Color mixf(Color a, Color b, float t) { return mix(a, b, (uint8_t)clampf(t * 255.0f + 0.5f, 0, 255)); }

// Lightning bolt centred on (cx, cy), h px tall.
void bolt(Canvas &c, float cx, float cy, float h, Color col, uint8_t alpha = 255)
{
    const float s = h / 32.0f;
    // drawn on a 20 x 32 grid, centre (10, 16)
    static const float P[] = {12, 0, 1, 18, 9, 18, 7, 32, 19, 13, 11, 13, 14, 0};
    float xy[14];
    for (int i = 0; i < 7; i++) {
        xy[2 * i] = cx + (P[2 * i] - 10) * s;
        xy[2 * i + 1] = cy + (P[2 * i + 1] - 16) * s;
    }
    c.fillPolygon(xy, 7, col, alpha);
}
}  // namespace

void draw_charge_screen(Canvas &c, Rect a, const ui::Theme &th, int pct, bool charging, bool usb, uint32_t t_ms, bool anim)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    const bool full = usb && !charging;
    const float t = anim ? (t_ms % 100000) / 1000.0f : 0.0f;
    c.fillRect(a.x, a.y, a.w, a.h, th.bg);

    // ---- battery outline ----
    const int bw = 116, bh = 54, bx = a.x + (a.w - bw) / 2 - 4, by = a.y + 18, r = 9;
    const Color edge = mixf(th.text_dim, th.text, 0.35f);
    c.fillRoundRect(bx + bw + 3, by + bh / 2 - 10, 7, 20, 3, edge);  // terminal
    c.fillRoundRect(bx, by, bw, bh, r, edge);
    c.fillRoundRect(bx + 3, by + 3, bw - 6, bh - 6, r - 2, th.bg);

    // ---- level ----
    Color lvl = pct <= 15 ? th.danger : pct <= 30 ? th.warn : th.ok;
    const int ix = bx + 7, iy = by + 7, iw = bw - 14, ih = bh - 14;
    int fw = (iw * pct + 50) / 100;
    if (pct > 0 && fw < 6) fw = 6;
    if (fw > 0) {
        c.pushClip(Rect{(int16_t)ix, (int16_t)iy, (int16_t)fw, (int16_t)ih});
        c.fillRoundRect(ix, iy, iw, ih, r - 4, mixf(lvl, th.bg, 0.25f));
        c.fillRoundRect(ix, iy, iw, ih / 2, r - 4, mixf(lvl, th.text, 0.12f));  // a lighter top half
        c.fillRect(ix, iy + ih / 2 - 1, fw, 2, mixf(lvl, th.bg, 0.10f));
        if (charging && anim) {  // a shine sweeps across the fill every 1.8 s
            float ph = fmodf(t, 1.8f) / 1.8f;
            int sx = ix - 24 + (int)((fw + 48) * ph);
            for (int k = 0; k < 24; k++) {
                float d = fabsf(k - 12.0f) / 12.0f;
                c.fillRectAlpha(sx + k, iy, 1, ih, th.text, (uint8_t)(70 * (1 - d) * (1 - d)));
            }
        }
        c.popClip();
    }

    // ---- bolt (charging: glows; charged: steady) ----
    const float cx = ix + iw / 2.0f, cy = iy + ih / 2.0f;
    if (usb) {
        float g = charging && anim ? 0.5f + 0.5f * sinf(t * 3.4f) : 1.0f;  // 0..1 glow
        for (int k = 3; k >= 1; k--)  // soft halo
            bolt(c, cx, cy, 30.0f + k * 3.0f, th.accent2, (uint8_t)(g * 60));
        bolt(c, cx, cy + 0.5f, 31.0f, th.bg);  // outline against the fill
        bolt(c, cx, cy, 27.0f, full ? th.text : mixf(th.accent, th.accent2, 0.35f + 0.5f * g));
    }

    // ---- text ----
    char p[8];
    snprintf(p, sizeof p, "%d%%", pct);
    const Font &big = *th.f_title;
    c.text(big, a.x + a.w / 2, by + bh + 8, p, th.text, Align::Center);
    const char *state = full ? "Charged" : charging ? "Charging" : usb ? "On USB" : "On battery";
    c.text(*th.f_body, a.x + a.w / 2, by + bh + 10 + big.line_height, state, full ? th.ok : charging ? th.accent2 : th.text_dim,
           Align::Center);
    c.text(*th.f_small, a.x + a.w - 6, a.y + a.h - th.f_small->line_height - 3, "any key", mixf(th.text_dim, th.bg, 0.35f),
           Align::Right);
}

}  // namespace jx::shell
