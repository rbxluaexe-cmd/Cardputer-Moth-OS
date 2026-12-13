// STUDIO Media: drawing helpers.
#include "media_ui.h"
#include <math.h>
#include "jx_widgets.h"

namespace studio::mplayer {
using namespace jx;
using namespace jx::ui;

void draw_eq(Canvas &c, int x, int y, int w, int h, uint32_t t_ms, bool live, Color col)
{
    const int bars = 4, gap = 2;
    int bw = (w - gap * (bars - 1)) / bars;
    if (bw < 1) bw = 1;
    static const float speed[bars] = {0.0061f, 0.0083f, 0.0047f, 0.0099f};
    static const float phase[bars] = {0.0f, 1.9f, 3.6f, 5.1f};
    for (int i = 0; i < bars; i++) {
        float f = 0.18f;
        if (live) {
            float a = sinf((float)t_ms * speed[i] + phase[i]);
            float b = sinf((float)t_ms * speed[i] * 2.3f + phase[i] * 1.7f);
            f = 0.22f + 0.78f * (0.5f + 0.35f * a + 0.15f * b);
        }
        if (f > 1) f = 1;
        int bh = (int)(h * f + 0.5f);
        if (bh < 2) bh = 2;
        c.fillRect(x + i * (bw + gap), y + h - bh, bw, bh, col);
    }
}

void draw_play_glyph(Canvas &c, float cx, float cy, float s, Color col)
{
    c.fillTriangle(cx - s * 0.55f, cy - s, cx - s * 0.55f, cy + s, cx + s * 0.95f, cy, col);
}

void draw_pause_glyph(Canvas &c, float cx, float cy, float s, Color col)
{
    int w = (int)(s * 0.65f + 0.5f);
    if (w < 2) w = 2;
    int h = (int)(s * 2 + 0.5f);
    c.fillRect((int)(cx - s * 0.75f), (int)(cy - s), w, h, col);
    c.fillRect((int)(cx + s * 0.75f) - w + 1, (int)(cy - s), w, h, col);
}

void draw_shuffle_icon(Canvas &c, float cx, float cy, Color col)
{
    c.line(cx - 7, cy - 3.5f, cx + 2, cy + 3.5f, col, 1.7f);
    c.line(cx - 7, cy + 3.5f, cx + 2, cy - 3.5f, col, 1.7f);
    c.fillTriangle(cx + 7.5f, cy - 3.5f, cx + 2.5f, cy - 6.5f, cx + 2.5f, cy - 0.5f, col);
    c.fillTriangle(cx + 7.5f, cy + 3.5f, cx + 2.5f, cy + 0.5f, cx + 2.5f, cy + 6.5f, col);
}

void draw_repeat_icon(Canvas &c, float cx, float cy, Color col, bool one)
{
    // classic loop: a rounded rectangle with a gap top-right and bottom-left, an arrow head in each gap
    const int x = (int)cx - 7, y = (int)cy - 5, w = 14, h = 10;
    c.roundRect(x, y, w, h, 3, col, 2);
    const Color bg = theme().bg;
    c.fillRect(x + 9, y - 1, 3, 4, bg);
    c.fillRect(x + 2, y + h - 3, 3, 4, bg);
    c.fillTriangle((float)x + 12.5f, (float)y + 1.0f, (float)x + 8.5f, (float)y - 2.5f, (float)x + 8.5f, (float)y + 4.5f, col);
    c.fillTriangle((float)x + 1.5f, (float)y + h - 1.0f, (float)x + 5.5f, (float)y + h - 4.5f, (float)x + 5.5f, (float)y + h + 2.5f, col);
    if (one) c.text(*theme().f_status, (int)cx + 9, (int)cy - 7, "1", col);  // small "1" badge right of the loop
}

}  // namespace studio::mplayer
