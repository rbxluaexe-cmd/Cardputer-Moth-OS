// Private helpers shared by the widget implementations (not part of the public API).
#pragma once
#include <math.h>
#include <string.h>
#include "jx_widgets.h"

namespace jx::ui::wu {

constexpr float kPi = 3.14159265f;
inline bool bold(const Theme &t) { return t.icons == IconStyle::Solid; }  // STUDIO personality
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline uint8_t u8(float v) { return (uint8_t)clampf(v + 0.5f, 0, 255); }
inline int iround(float v) { return (int)lroundf(v); }
inline Color mixf(Color a, Color b, float t) { return mix(a, b, u8(t * 255.0f)); }
inline void copy(char *d, size_t n, const char *s)
{
    if (!n) return;
    size_t i = 0;
    if (s)
        for (; i < n - 1 && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
// piecewise-linear interpolation through (x[i], y[i]); clamps outside
inline float curve(const float *xs, const float *ys, int n, float x)
{
    if (x <= xs[0]) return ys[0];
    for (int i = 1; i < n; i++)
        if (x <= xs[i]) return ys[i - 1] + (ys[i] - ys[i - 1]) * (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
    return ys[n - 1];
}
// rectangle with the top-right and bottom-left corners cut diagonally by `cut` px (STUDIO's signature shape)
inline void chamfer(Canvas &c, float x, float y, float w, float h, float cut, Color col, uint8_t alpha = 255)
{
    const float p[] = {x, y, x + w - cut, y, x + w, y + cut, x + w, y + h, x + cut, y + h, x, y + h - cut};
    c.fillPolygon(p, 6, col, alpha);
}
inline void chamfer_outline(Canvas &c, float x, float y, float w, float h, float cut, Color col, float lw)
{
    const float p[] = {x, y, x + w - cut, y, x + w, y + cut, x + w, y + h, x + cut, y + h, x, y + h - cut};
    for (int i = 0; i < 6; i++) {
        int j = (i + 1) % 6;
        c.line(p[2 * i], p[2 * i + 1], p[2 * j], p[2 * j + 1], col, lw);
    }
}
inline int upper(char *dst, size_t n, const char *s)
{
    size_t i = 0;
    for (; s && s[i] && i < n - 1; i++) dst[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
    dst[i] = 0;
    return (int)i;
}
// pixel-snapped glide of a float tween value
inline int snap(float v) { return iround(v); }

}  // namespace jx::ui::wu
