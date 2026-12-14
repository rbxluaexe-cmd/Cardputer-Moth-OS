// JANUS graphics: canvas core, primitives, images and text. AA shapes live in jx_shapes.cpp.
#include "jx_gfx_priv.h"

namespace jx {
using namespace detail;

// ---------------------------------------------------------------------------------------------
// Colour / Rect / UTF-8
// ---------------------------------------------------------------------------------------------
Color mix(Color a, Color b, uint8_t t) { return blendN(expand565(b), a, a32of(t)); }

Rect Rect::unite(const Rect &o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    int x0 = imin(x, o.x), y0 = imin(y, o.y);
    int x1 = imax(x + w, o.x + o.w), y1 = imax(y + h, o.y + o.h);
    return makeRect(x0, y0, x1 - x0, y1 - y0);
}

Rect Rect::intersect(const Rect &o) const {
    int x0 = imax(x, o.x), y0 = imax(y, o.y);
    int x1 = imin(x + w, o.x + o.w), y1 = imin(y + h, o.y + o.h);
    if (x1 <= x0 || y1 <= y0) return makeRect(0, 0, 0, 0);
    return makeRect(x0, y0, x1 - x0, y1 - y0);
}

uint32_t utf8_next(const char **s, const char *end) {
    const unsigned char *p = (const unsigned char *)*s;
    const unsigned char *e = (const unsigned char *)end;
    if (e ? p >= e : *p == 0) return 0;
    uint32_t c = *p++;
    uint32_t cp;
    int extra;
    if (c < 0x80) {
        *s = (const char *)p;
        return c;
    } else if ((c & 0xE0) == 0xC0) {
        cp = c & 0x1F;
        extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
        cp = c & 0x0F;
        extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
        cp = c & 0x07;
        extra = 3;
    } else {
        *s = (const char *)p;
        return 0xFFFD;
    }
    for (int i = 0; i < extra; ++i) {
        if ((e ? p >= e : *p == 0) || (*p & 0xC0) != 0x80) {
            *s = (const char *)p;  // truncated sequence: consume what we had
            return 0xFFFD;
        }
        cp = (cp << 6) | (*p++ & 0x3F);
    }
    *s = (const char *)p;
    if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
        return 0xFFFD;
    return cp;
}

// ---------------------------------------------------------------------------------------------
// Canvas basics
// ---------------------------------------------------------------------------------------------
Canvas::Canvas(uint16_t *swapped_fb, int w, int h) : fb_(swapped_fb), w_(w), h_(h) {
    clip_ = makeRect(0, 0, w, h);
    dirty_ = makeRect(0, 0, 0, 0);
}

void Canvas::setClip(Rect r) { clip_ = r.intersect(makeRect(0, 0, w_, h_)); }
void Canvas::resetClip() {
    clip_ = makeRect(0, 0, w_, h_);
    clipDepth_ = 0;
}
void Canvas::pushClip(Rect r) {
    if (clipDepth_ < 8) clipStack_[clipDepth_++] = clip_;
    clip_ = clip_.intersect(r);
}
void Canvas::popClip() {
    if (clipDepth_ > 0) clip_ = clipStack_[--clipDepth_];
}

void Canvas::markDirty(Rect r) {
    r = r.intersect(makeRect(0, 0, w_, h_));
    if (r.empty()) return;
    dirty_ = dirty_.unite(r);
}
void Canvas::markAllDirty() { dirty_ = makeRect(0, 0, w_, h_); }
Rect Canvas::takeDirty() {
    Rect d = dirty_;
    dirty_ = makeRect(0, 0, 0, 0);
    return d;
}

Color Canvas::get(int x, int y) const {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return 0;
    return bswap16(fb_[y * w_ + x]);
}

// ---------------------------------------------------------------------------------------------
// Primitives
// ---------------------------------------------------------------------------------------------
void Canvas::clear(Color c) { fillRect(clip_.x, clip_.y, clip_.w, clip_.h, c); }

void Canvas::pixel(int x, int y, Color c) {
    if (!clip_.contains(x, y)) return;
    fb_[y * w_ + x] = bswap16(c);
    markDirty(makeRect(x, y, 1, 1));
}

void Canvas::blendPixel(int x, int y, Color c, uint8_t alpha) {
    if (!clip_.contains(x, y)) return;
    uint16_t *p = fb_ + y * w_ + x;
    *p = blendS(expand565(c), *p, a32of(alpha));
    markDirty(makeRect(x, y, 1, 1));
}

void Canvas::fillRect(int x, int y, int w, int h, Color c) {
    Rect r = makeRect(0, 0, 0, 0);
    {
        int x0 = imax(x, clip_.x), y0 = imax(y, clip_.y);
        int x1 = imin(x + w, clip_.x + clip_.w), y1 = imin(y + h, clip_.y + clip_.h);
        if (x1 <= x0 || y1 <= y0) return;
        r = makeRect(x0, y0, x1 - x0, y1 - y0);
    }
    uint16_t sc = bswap16(c);
    uint16_t *row = fb_ + r.y * w_ + r.x;
    for (int j = 0; j < r.h; ++j, row += w_) fillPixels(row, r.w, sc);
    markDirty(r);
}

void Canvas::fillRectAlpha(int x, int y, int w, int h, Color c, uint8_t alpha) {
    if (alpha == 255) {
        fillRect(x, y, w, h, c);
        return;
    }
    if (alpha == 0) return;
    int x0 = imax(x, clip_.x), y0 = imax(y, clip_.y);
    int x1 = imin(x + w, clip_.x + clip_.w), y1 = imin(y + h, clip_.y + clip_.h);
    if (x1 <= x0 || y1 <= y0) return;
    uint32_t fgx = expand565(c), a = a32of(alpha);
    for (int j = y0; j < y1; ++j) {
        uint16_t *p = fb_ + j * w_ + x0;
        for (int i = x0; i < x1; ++i, ++p) *p = blendS(fgx, *p, a);
    }
    markDirty(makeRect(x0, y0, x1 - x0, y1 - y0));
}

void Canvas::hline(int x, int y, int w, Color c) { fillRect(x, y, w, 1, c); }
void Canvas::vline(int x, int y, int h, Color c) { fillRect(x, y, 1, h, c); }

void Canvas::rect(int x, int y, int w, int h, Color c, int t) {
    if (w <= 0 || h <= 0 || t <= 0) return;
    if (t * 2 >= w || t * 2 >= h) {
        fillRect(x, y, w, h, c);
        return;
    }
    fillRect(x, y, w, t, c);
    fillRect(x, y + h - t, w, t, c);
    fillRect(x, y + t, t, h - 2 * t, c);
    fillRect(x + w - t, y + t, t, h - 2 * t, c);
}

void Canvas::darken(Rect r, uint8_t amount) {
    r = r.intersect(clip_);
    if (r.empty() || amount == 0) return;
    uint32_t a = a32of(amount);
    for (int j = r.y; j < r.y + r.h; ++j) {
        uint16_t *p = fb_ + j * w_ + r.x;
        for (int i = 0; i < r.w; ++i, ++p) *p = blendS(0, *p, a);
    }
    markDirty(r);
}

// ---------------------------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------------------------
void Canvas::blit565(const uint16_t *src, int x, int y, int w, int h) {
    int x0 = imax(x, clip_.x), y0 = imax(y, clip_.y);
    int x1 = imin(x + w, clip_.x + clip_.w), y1 = imin(y + h, clip_.y + clip_.h);
    if (x1 <= x0 || y1 <= y0) return;
    for (int j = y0; j < y1; ++j) {
        const uint16_t *s = src + (j - y) * w + (x0 - x);
        uint16_t *d = fb_ + j * w_ + x0;
        for (int i = x0; i < x1; ++i) *d++ = bswap16(*s++);
    }
    markDirty(makeRect(x0, y0, x1 - x0, y1 - y0));
}

void Canvas::blit565Swapped(const uint16_t *src, int x, int y, int w, int h) {
    int x0 = imax(x, clip_.x), y0 = imax(y, clip_.y);
    int x1 = imin(x + w, clip_.x + clip_.w), y1 = imin(y + h, clip_.y + clip_.h);
    if (x1 <= x0 || y1 <= y0) return;
    for (int j = y0; j < y1; ++j)
        memcpy(fb_ + j * w_ + x0, src + (j - y) * w + (x0 - x), (size_t)(x1 - x0) * 2);
    markDirty(makeRect(x0, y0, x1 - x0, y1 - y0));
}

void Canvas::readRect(Rect r, uint16_t *out) const {
    for (int j = 0; j < r.h; ++j)
        for (int i = 0; i < r.w; ++i) out[j * r.w + i] = get(r.x + i, r.y + j);
}

namespace detail {
void blitA4(uint16_t *fb, int fbw, const Rect &cl, const uint8_t *src, int sw, int sh, int x, int y, uint32_t fgx,
            uint16_t fgS, const uint8_t *lut) {
    int x0 = imax(x, cl.x), y0 = imax(y, cl.y);
    int x1 = imin(x + sw, cl.x + cl.w), y1 = imin(y + sh, cl.y + cl.h);
    if (x1 <= x0 || y1 <= y0) return;
    int stride = (sw + 1) >> 1;
    for (int yy = y0; yy < y1; ++yy) {
        const uint8_t *row = src + (yy - y) * stride;
        uint16_t *d = fb + yy * fbw + x;
        auto emit = [&](int px, uint32_t a) {
            if (!a) return;
            uint32_t a32 = lut[a];
            if (!a32) return;
            uint16_t *p = d + px;
            if (a32 >= 32)
                *p = fgS;
            else
                *p = blendS(fgx, *p, a32);
        };
        int px = x0 - x, pend = x1 - x;
        if (px & 1) {
            emit(px, row[px >> 1] & 15u);
            ++px;
        }
        for (; px + 1 < pend; px += 2) {
            uint32_t b = row[px >> 1];
            if (!b) continue;
            emit(px, b >> 4);
            emit(px + 1, b & 15u);
        }
        if (px < pend) emit(px, row[px >> 1] >> 4);
    }
}

static void buildLut(uint8_t lut[16], uint8_t alpha) {
    for (int i = 0; i < 16; ++i) lut[i] = (uint8_t)((i * (int)alpha * 32 + (15 * 255) / 2) / (15 * 255));
}
}  // namespace detail

void Canvas::icon(const Icon &ic, int x, int y, Color c, uint8_t alpha) {
    if (!ic.a4 || alpha == 0) return;
    uint8_t lut[16];
    buildLut(lut, alpha);
    blitA4(fb_, w_, clip_, ic.a4, ic.w, ic.h, x, y, expand565(c), bswap16(c), lut);
    markDirty(makeRect(x, y, ic.w, ic.h).intersect(clip_));
}

void Canvas::iconScaled(const Icon &ic, int cx, int cy, int scale256, Color c, uint8_t alpha) {
    if (!ic.a4 || alpha == 0 || scale256 <= 0) return;
    if (scale256 == 256) {
        icon(ic, cx - ic.w / 2, cy - ic.h / 2, c, alpha);
        return;
    }
    const float sc = (float)scale256 / 256.0f;
    const float halfW = ic.w * sc * 0.5f, halfH = ic.h * sc * 0.5f;
    const float left = (float)cx - halfW, top = (float)cy - halfH;
    int x0 = (int)floorf(left) - 1, x1 = (int)ceilf((float)cx + halfW) + 1;
    int y0 = (int)floorf(top) - 1, y1 = (int)ceilf((float)cy + halfH) + 1;
    Rect area = makeRect(x0, y0, x1 - x0, y1 - y0).intersect(clip_);
    if (area.empty()) return;
    // Source coordinate of a destination pixel centre: u = (X - left)/sc - 0.5, in 16.16 fixed point.
    const int32_t step = (int32_t)(65536.0f / sc);
    const int32_t uBase = (int32_t)(((float)area.x + 0.5f - left) / sc * 65536.0f - 32768.0f);
    const int32_t vBase = (int32_t)(((float)area.y + 0.5f - top) / sc * 65536.0f - 32768.0f);
    const uint32_t fgx = expand565(c);
    const uint16_t fgS = bswap16(c);
    const int stride = (ic.w + 1) >> 1;
    auto fetch = [&](int ix, int iy) -> int {
        if (ix < 0 || iy < 0 || ix >= ic.w || iy >= ic.h) return 0;
        uint8_t b = ic.a4[iy * stride + (ix >> 1)];
        return (ix & 1) ? (b & 15) : (b >> 4);
    };
    for (int j = 0; j < area.h; ++j) {
        int32_t v = vBase + j * step;
        int iy = v >> 16, fy = (v >> 8) & 255;
        uint16_t *d = fb_ + (area.y + j) * w_ + area.x;
        for (int i = 0; i < area.w; ++i, ++d) {
            int32_t u = uBase + i * step;
            int ix = u >> 16, fx = (u >> 8) & 255;
            int a00 = fetch(ix, iy), a10 = fetch(ix + 1, iy), a01 = fetch(ix, iy + 1), a11 = fetch(ix + 1, iy + 1);
            int top2 = a00 * (256 - fx) + a10 * fx;  // 0..15*256
            int bot2 = a01 * (256 - fx) + a11 * fx;
            int a15 = (top2 * (256 - fy) + bot2 * fy) >> 8;  // 0..15*256
            if (a15 <= 0) continue;
            // 0..3840 -> 0..255 * alpha -> 0..32
            uint32_t a255 = (uint32_t)(a15 * 17) >> 8;
            a255 = (a255 * alpha + 127) / 255;
            uint32_t a32 = a32of(a255);
            if (!a32) continue;
            if (a32 >= 32)
                *d = fgS;
            else
                *d = blendS(fgx, *d, a32);
        }
    }
    markDirty(area);
}

// ---------------------------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------------------------
static const Glyph *findGlyphExact(const Font &f, uint32_t cp) {
    int lo = 0, hi = (int)f.range_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        const GlyphRange &r = f.ranges[mid];
        if (cp < r.first)
            hi = mid - 1;
        else if (cp >= r.first + r.count)
            lo = mid + 1;
        else
            return &f.glyphs[r.glyph_index + (cp - r.first)];
    }
    return nullptr;
}

static inline const Glyph *findGlyph(const Font &f, uint32_t cp) {
    const Glyph *g = findGlyphExact(f, cp);
    return g ? g : findGlyphExact(f, '?');
}

int Canvas::textWidthN(const Font &f, const char *s, size_t n) {
    if (!s) return 0;
    const char *end = s + n;
    int w = 0;
    while (s < end) {
        uint32_t cp = utf8_next(&s, end);
        if (!cp) break;
        const Glyph *g = findGlyph(f, cp);
        if (g) w += g->advance;
    }
    return w;
}

int Canvas::textWidth(const Font &f, const char *s) {
    if (!s) return 0;
    int w = 0;
    for (;;) {
        uint32_t cp = utf8_next(&s, nullptr);
        if (!cp) break;
        const Glyph *g = findGlyph(f, cp);
        if (g) w += g->advance;
    }
    return w;
}

// Draw [s, s+n) with the pen at x; y is the line top. Returns advance. No dirty marking here.
static int drawRun(uint16_t *fb, int fbw, const Rect &cl, const Font &f, int x, int y, const char *s, size_t n,
                   Color c, uint8_t alpha) {
    uint8_t lut[16];
    buildLut(lut, alpha);
    const uint32_t fgx = expand565(c);
    const uint16_t fgS = bswap16(c);
    const int base = y + f.ascent;
    const bool rowVisible = !(y >= cl.y + cl.h || y + f.line_height <= cl.y);
    const char *end = s + n;
    int pen = x;
    while (s < end) {
        uint32_t cp = utf8_next(&s, end);
        if (!cp) break;
        const Glyph *g = findGlyph(f, cp);
        if (!g) continue;
        if (rowVisible && g->w && pen < cl.x + cl.w && pen + g->ox + g->w > cl.x)
            blitA4(fb, fbw, cl, f.bitmap + g->bitmap, g->w, g->h, pen + g->ox, base + g->oy, fgx, fgS, lut);
        pen += g->advance;
    }
    return pen - x;
}

int Canvas::textN(const Font &f, int x, int y, const char *s, size_t n, Color c, uint8_t alpha) {
    if (!s || alpha == 0) return s ? textWidthN(f, s, n) : 0;
    int adv = drawRun(fb_, w_, clip_, f, x, y, s, n, c, alpha);
    // glyphs may overhang the advance box slightly (italic-like overshoot); pad 2px each side
    markDirty(makeRect(x - 2, y, adv + 4, f.line_height).intersect(clip_));
    return adv;
}

int Canvas::text(const Font &f, int x, int y, const char *s, Color c, Align a, uint8_t alpha) {
    if (!s) return 0;
    size_t n = strlen(s);
    int w = textWidthN(f, s, n);
    if (a == Align::Center)
        x -= w / 2;
    else if (a == Align::Right)
        x -= w;
    textN(f, x, y, s, n, c, alpha);
    return w;
}

// Draw s[0..n) in the box [x, x+max_w): aligned if it fits, else from the left edge shifted by `scroll`, clipped,
// with each cut edge fading out over a few px (2 px slices of falling alpha). Never adds "...".
static int clipDraw(Canvas &cv, const Font &f, int x, int y, int max_w, const char *s, size_t n, Color c, Align a,
                    int scroll, uint8_t alpha) {
    int total = Canvas::textWidthN(f, s, n);
    const int ch = f.line_height + 4, cy = y - 2;
    if (total <= max_w) {
        int px = x;
        if (a == Align::Center) px = x + (max_w - total) / 2;
        else if (a == Align::Right) px = x + max_w - total;
        cv.pushClip(makeRect(x, cy, max_w, ch));
        cv.textN(f, px, y, s, n, c, alpha);
        cv.popClip();
        return total;
    }
    if (scroll < 0) scroll = 0;
    if (scroll > total - max_w) scroll = total - max_w;
    int fade = max_w / 4;
    if (fade > 14) fade = 14;
    fade &= ~1;
    const bool fadeL = scroll > 0 && fade > 0;
    const bool fadeR = scroll < total - max_w && fade > 0;
    const int px = x - scroll;
    const int bx0 = x + (fadeL ? fade : 0), bx1 = x + max_w - (fadeR ? fade : 0);
    if (bx1 > bx0) {
        cv.pushClip(makeRect(bx0, cy, bx1 - bx0, ch));
        cv.textN(f, px, y, s, n, c, alpha);
        cv.popClip();
    }
    for (int i = 0; i < fade; i += 2) {
        // slice i (0 = nearest the solid part) gets alpha falling towards the cut edge
        uint8_t al = (uint8_t)(alpha * (fade - i) / (fade + 2));
        if (fadeR) {
            cv.pushClip(makeRect(x + max_w - fade + i, cy, 2, ch));
            cv.textN(f, px, y, s, n, c, al);
            cv.popClip();
        }
        if (fadeL) {
            cv.pushClip(makeRect(x + fade - i - 2, cy, 2, ch));
            cv.textN(f, px, y, s, n, c, al);
            cv.popClip();
        }
    }
    return max_w;
}

int Canvas::textClip(const Font &f, int x, int y, int max_w, const char *s, Color c, Align a, int scroll,
                     uint8_t alpha) {
    if (!s || max_w <= 0) return 0;
    return clipDraw(*this, f, x, y, max_w, s, strlen(s), c, a, scroll, alpha);
}

// One wrapped line starting at p, at most w px wide: [p, *lineEnd) is drawn, *next starts the next line.
static int breakLine(const Font &f, int w_max, const char *p, const char **lineEnd, const char **next) {
    const char *q = p;
    int w = 0;
    const char *breakPos = nullptr;  // start of the last run of spaces (candidate break)
    int breakW = 0;
    bool prevSpace = true;  // leading spaces are never break candidates
    *lineEnd = *next = nullptr;
    while (true) {
        const char *before = q;
        uint32_t cp = utf8_next(&q, nullptr);
        if (cp == 0) {
            *lineEnd = before;
            *next = before;
            break;
        }
        if (cp == '\n') {
            *lineEnd = before;
            *next = q;
            break;
        }
        const Glyph *g = findGlyph(f, cp);
        int adv = g ? g->advance : 0;
        bool isSpace = (cp == ' ');
        if (w + adv > w_max && !isSpace && before != p) {
            if (breakPos) {
                *lineEnd = breakPos;
                *next = breakPos;
                while (**next == ' ') ++*next;
                w = breakW;
            } else {
                *lineEnd = before;  // hard break inside a long word
                *next = before;
            }
            break;
        }
        if (isSpace && !prevSpace) {
            breakPos = before;
            breakW = w;
        }
        prevSpace = isSpace;
        w += adv;
    }
    // trim trailing spaces
    while (*lineEnd > p && (*lineEnd)[-1] == ' ') --*lineEnd;
    return Canvas::textWidthN(f, p, (size_t)(*lineEnd - p));
}

int Canvas::textBoxMeasure(const Font &f, int w, const char *s, int *widest) {
    if (widest) *widest = 0;
    if (!s || w <= 0) return 0;
    const char *p = s;
    int lines = 0;
    while (*p) {
        const char *le, *nx;
        int lw = breakLine(f, w, p, &le, &nx);
        if (widest && lw > *widest) *widest = lw;
        ++lines;
        p = nx;
    }
    return lines;
}

int Canvas::textBox(const Font &f, Rect box, const char *s, Color c, Align a, int line_gap, uint8_t alpha) {
    if (!s || box.empty()) return 0;
    const int lh = f.line_height + line_gap;
    const int maxLines = (box.h + line_gap) / lh;
    if (maxLines < 1) return 0;
    const char *p = s;
    int y = box.y, lines = 0;
    while (*p && lines < maxLines) {
        const char *lineEnd, *next;
        int lw = breakLine(f, box.w, p, &lineEnd, &next);
        size_t len = (size_t)(lineEnd - p);
        // ---- more text after this line? ----
        const char *r = next;
        while (*r == ' ' || *r == '\n') ++r;
        bool more = *r != 0;
        if (lines == maxLines - 1 && more) {
            // last allowed line: the rest of the paragraph fades out at the right edge
            const char *pe = p;
            while (*pe && *pe != '\n') ++pe;
            clipDraw(*this, f, box.x, y, box.w, p, (size_t)(pe - p), c, a, 0, alpha);
            ++lines;
            break;
        }
        int px = box.x;
        if (a == Align::Center)
            px = box.x + (box.w - lw) / 2;
        else if (a == Align::Right)
            px = box.x + box.w - lw;
        pushClip(box);
        textN(f, px, y, p, len, c, alpha);
        popClip();
        y += lh;
        ++lines;
        p = next;
        if (!*p) break;
    }
    return lines;
}

}  // namespace jx
