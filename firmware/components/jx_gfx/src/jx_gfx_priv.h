// Internal helpers shared by the jx_gfx translation units. Not part of the public API.
#pragma once
#include "jx_gfx.h"
#include <string.h>
#include <math.h>

namespace jx {
namespace detail {

#if defined(__GNUC__)
typedef uint32_t __attribute__((may_alias)) u32a;
#define JX_INLINE static inline __attribute__((always_inline))
#else
typedef uint32_t u32a;
#define JX_INLINE static inline
#endif

constexpr uint32_t kMask565 = 0x07E0F81Fu;

JX_INLINE uint16_t bswap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

// RGB565 -> "spread" layout (blue 0-4, red 11-15, green 21-26) so one multiply blends all channels.
JX_INLINE uint32_t expand565(uint32_t c) { return (c | (c << 16)) & kMask565; }
JX_INLINE uint16_t compact565(uint32_t x) {
    x &= kMask565;
    return (uint16_t)(x | (x >> 16));
}
// 0..255 -> 0..32, rounded (255 -> 32 exactly, 0 -> 0)
JX_INLINE uint32_t a32of(uint32_t a255) { return (a255 * 8224u + 32768u) >> 16; }

// fgx = expand565(fg). dst native. a32 in 0..32. Returns native.
JX_INLINE uint16_t blendN(uint32_t fgx, uint16_t dst, uint32_t a32) {
    uint32_t bg = expand565(dst);
    uint32_t r = (((fgx - bg) * a32 + 0x02008010u) >> 5) + bg;  // +0.5 per field: round to nearest
    return compact565(r);
}
// Same, but dst and result are byte-swapped framebuffer pixels.
JX_INLINE uint16_t blendS(uint32_t fgx, uint16_t dstSwapped, uint32_t a32) {
    return bswap16(blendN(fgx, bswap16(dstSwapped), a32));
}

// Fill n pixels with swapped colour sc, using 32-bit stores where aligned.
JX_INLINE void fillPixels(uint16_t *p, int n, uint16_t sc) {
    if (n <= 0) return;
    if (((uintptr_t)p & 2u) != 0) {
        *p++ = sc;
        --n;
    }
    uint32_t w = ((uint32_t)sc << 16) | sc;
    u32a *q = (u32a *)p;
    int pairs = n >> 1;
    while (pairs >= 4) {
        q[0] = w;
        q[1] = w;
        q[2] = w;
        q[3] = w;
        q += 4;
        pairs -= 4;
    }
    while (pairs-- > 0) *q++ = w;
    if (n & 1) *(uint16_t *)q = sc;
}

JX_INLINE int imin(int a, int b) { return a < b ? a : b; }
JX_INLINE int imax(int a, int b) { return a > b ? a : b; }
JX_INLINE float fclamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

JX_INLINE Rect makeRect(int x, int y, int w, int h) {
    Rect r;
    r.x = (int16_t)x;
    r.y = (int16_t)y;
    r.w = (int16_t)w;
    r.h = (int16_t)h;
    return r;
}

// Blit a 4bpp alpha bitmap (rows padded to bytes) clipped to cl. lut maps 4-bit alpha -> 0..32.
void blitA4(uint16_t *fb, int fbw, const Rect &cl, const uint8_t *src, int sw, int sh, int x, int y, uint32_t fgx,
            uint16_t fgSwapped, const uint8_t *lut);

}  // namespace detail
}  // namespace jx
