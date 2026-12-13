// JANUS graphics: anti-aliased shapes, polygons and dithered gradients.
//
// All round shapes (circle, ring, arc, line, round rect, outlines) are the Minkowski sum of a "core"
// (a point, a segment or a rectangle) with a disc of radius r. The signed distance to such a shape is cheap,
// and the interval of pixels it covers on a scanline is analytic. So each row is split into
//   [ edge pixels ][ solid span ][ edge pixels ]   (and a hole span for outlines)
// where only the edge pixels evaluate the distance function (floats) and spans are filled directly.
#include "jx_gfx_priv.h"

namespace jx {
using namespace detail;

namespace {

constexpr float kPi = 3.14159265358979f;

// floorf/ceilf are libm calls on Xtensa; these are exact for |x| < 2^31.
inline int ifloor(float x) { int i = (int)x; return i - (x < (float)i); }
inline int iceil(float x) { int i = (int)x; return i + (x > (float)i); }

struct Core {
    bool isRect;  // false: segment (x0,y0)-(x1,y1) (a point when equal); true: rect [x0,x1]x[y0,y1]
    float x0, y0, x1, y1;
    float r;
    float ux, uy, len;  // segment direction (unit) and length
};

Core makeSegment(float x0, float y0, float x1, float y1, float r) {
    Core c;
    c.isRect = false;
    c.x0 = x0;
    c.y0 = y0;
    c.x1 = x1;
    c.y1 = y1;
    c.r = r;
    float dx = x1 - x0, dy = y1 - y0;
    c.len = sqrtf(dx * dx + dy * dy);
    if (c.len > 1e-5f) {
        c.ux = dx / c.len;
        c.uy = dy / c.len;
    } else {
        c.ux = 1.f;
        c.uy = 0.f;
        c.len = 0.f;
    }
    return c;
}

Core makeRectCore(float x0, float y0, float x1, float y1, float r) {
    Core c;
    c.isRect = true;
    c.x0 = x0;
    c.y0 = y0;
    c.x1 = x1;
    c.y1 = y1;
    c.r = r;
    c.ux = 1.f;
    c.uy = 0.f;
    c.len = 0.f;
    return c;
}

inline bool clipLinear(float A, float B, float lo, float hi, float &tl, float &th) {
    // constraint lo <= A*t + B <= hi
    if (fabsf(A) < 1e-6f) return B >= lo && B <= hi;
    float t1 = (lo - B) / A, t2 = (hi - B) / A;
    if (t1 > t2) {
        float t = t1;
        t1 = t2;
        t2 = t;
    }
    if (t1 > tl) tl = t1;
    if (t2 < th) th = t2;
    return true;
}

// x interval of {p : dist(p, core) <= rr} on the scanline y = yc. Returns false when empty.
bool coreInterval(const Core &c, float yc, float rr, float &lo, float &hi) {
    if (c.isRect) {
        if (rr >= 0.f) {
            float dy = yc < c.y0 ? c.y0 - yc : (yc > c.y1 ? yc - c.y1 : 0.f);
            if (dy > rr) return false;
            float h = sqrtf(rr * rr - dy * dy);
            lo = c.x0 - h;
            hi = c.x1 + h;
            return true;
        }
        float s = -rr;  // eroded rectangle
        if (yc < c.y0 + s || yc > c.y1 - s || c.x0 + s > c.x1 - s) return false;
        lo = c.x0 + s;
        hi = c.x1 - s;
        return true;
    }
    if (rr < 0.f) return false;
    bool any = false;
    float l = 0.f, h = 0.f;
    auto merge = [&](float a, float b) {
        if (!any) {
            l = a;
            h = b;
            any = true;
        } else {
            if (a < l) l = a;
            if (b > h) h = b;
        }
    };
    float dy0 = yc - c.y0, d0 = rr * rr - dy0 * dy0;
    if (d0 >= 0.f) {
        float s = sqrtf(d0);
        merge(c.x0 - s, c.x0 + s);
    }
    if (c.len > 0.f) {
        float dy1 = yc - c.y1, d1 = rr * rr - dy1 * dy1;
        if (d1 >= 0.f) {
            float s = sqrtf(d1);
            merge(c.x1 - s, c.x1 + s);
        }
        float tl = -1e30f, th = 1e30f;
        float ry = yc - c.y0;
        if (clipLinear(c.ux, ry * c.uy, 0.f, c.len, tl, th) && clipLinear(-c.uy, ry * c.ux, -rr, rr, tl, th) &&
            tl <= th)
            merge(c.x0 + tl, c.x0 + th);
    }
    if (!any) return false;
    lo = l;
    hi = h;
    return true;
}

inline float coreSd(const Core &c, float px, float py) {
    if (c.isRect) {
        float cx = (c.x0 + c.x1) * 0.5f, cy = (c.y0 + c.y1) * 0.5f;
        float hx = (c.x1 - c.x0) * 0.5f, hy = (c.y1 - c.y0) * 0.5f;
        float qx = fabsf(px - cx) - hx, qy = fabsf(py - cy) - hy;
        float ox = qx > 0.f ? qx : 0.f, oy = qy > 0.f ? qy : 0.f;
        float inside = qx > qy ? qx : qy;
        if (inside > 0.f) inside = 0.f;
        return sqrtf(ox * ox + oy * oy) + inside - c.r;
    }
    float pax = px - c.x0, pay = py - c.y0;
    float t = 0.f;  // projection on the segment in pixels (ux, uy is a unit vector: no division)
    if (c.len > 0.f) {
        t = pax * c.ux + pay * c.uy;
        t = t < 0.f ? 0.f : (t > c.len ? c.len : t);
    }
    float dx = pax - c.ux * t, dy = pay - c.uy * t;
    return sqrtf(dx * dx + dy * dy) - c.r;
}

inline float coverage(const Core &c, float px, float py) { return fclamp01(0.5f - coreSd(c, px, py)); }

struct NoMod {
    static constexpr bool has = false;
    float operator()(float, float, float cov) const { return cov; }
};

struct PixSeg {
    int a, b;
    bool solid;
};

// Draw (A minus B) with colour col. B may be null. Mod post-processes coverage (arcs).
template <class Mod>
void scan(Canvas &cv, const Core &A, const Core *B, Color col, uint8_t alpha, const Mod &mod) {
    if (alpha == 0) return;
    uint16_t *fb = cv.data();
    const int W = cv.width();
    const Rect cl = cv.clip();
    if (cl.empty()) return;
    float ytop, ybot;
    if (A.isRect) {
        ytop = A.y0 - A.r;
        ybot = A.y1 + A.r;
    } else {
        ytop = (A.y0 < A.y1 ? A.y0 : A.y1) - A.r;
        ybot = (A.y0 > A.y1 ? A.y0 : A.y1) + A.r;
    }
    int ya = imax(cl.y, ifloor(ytop - 0.5f));
    int yb = imin(cl.y + cl.h - 1, iceil(ybot + 0.5f));
    const int cx0 = cl.x, cx1 = cl.x + cl.w - 1;
    const uint32_t fgx = expand565(col);
    const uint16_t sc = bswap16(col);
    const uint32_t solidA32 = a32of(alpha);
    int dminx = 1 << 20, dmaxx = -1, dminy = 1 << 20, dmaxy = -1;

    for (int y = ya; y <= yb; ++y) {
        const float yc = (float)y + 0.5f;
        float lo, hi;
        if (!coreInterval(A, yc, A.r + 0.5f, lo, hi)) continue;
        int e0 = imax(iceil(lo - 0.5f), cx0), e1 = imin(ifloor(hi - 0.5f), cx1);
        if (e0 > e1) continue;
        PixSeg segs[3];
        int ns = 0;
        int as0 = 1, as1 = 0;
        if (coreInterval(A, yc, A.r - 0.5f, lo, hi)) {
            as0 = iceil(lo - 0.5f);
            as1 = ifloor(hi - 0.5f);
        }
        int be0 = 1, be1 = 0, bs0 = 1, bs1 = 0;
        if (B) {
            if (coreInterval(*B, yc, B->r + 0.5f, lo, hi)) {
                be0 = iceil(lo - 0.5f);
                be1 = ifloor(hi - 0.5f);
            }
            if (coreInterval(*B, yc, B->r - 0.5f, lo, hi)) {
                bs0 = iceil(lo - 0.5f);
                bs1 = ifloor(hi - 0.5f);
            }
        }
        if (B && be0 <= be1) {
            if (as0 <= as1) {
                int l1 = imin(as1, be0 - 1);
                if (as0 <= l1) segs[ns++] = PixSeg{as0, l1, true};
            }
            if (bs0 <= bs1) segs[ns++] = PixSeg{bs0, bs1, false};
            if (as0 <= as1) {
                int r0 = imax(as0, be1 + 1);
                if (r0 <= as1) segs[ns++] = PixSeg{r0, as1, true};
            }
        } else if (as0 <= as1) {
            segs[ns++] = PixSeg{as0, as1, true};
        }
        uint16_t *row = fb + y * W;

        auto putCov = [&](int px, float cov) {
            int a = (int)(cov * (float)alpha + 0.5f);
            if (a <= 0) return;
            if (a >= 255)
                row[px] = sc;
            else
                row[px] = blendS(fgx, row[px], a32of((uint32_t)a));
        };
        auto edge = [&](int xa, int xb) {
            for (int px = xa; px <= xb; ++px) {
                float fx = (float)px + 0.5f;
                float cov = coverage(A, fx, yc);
                if (B) cov -= coverage(*B, fx, yc);
                if (cov <= 0.f) continue;
                if (Mod::has) cov = mod(fx, yc, cov);
                putCov(px, cov);
            }
        };

        int x = e0;
        for (int i = 0; i < ns; ++i) {
            int sa = imax(segs[i].a, x), sb = imin(segs[i].b, e1);
            if (sa > sb) continue;
            if (sa > x) edge(x, sa - 1);
            if (segs[i].solid) {
                if (Mod::has) {
                    for (int px = sa; px <= sb; ++px) putCov(px, mod((float)px + 0.5f, yc, 1.f));
                } else if (alpha == 255) {
                    fillPixels(row + sa, sb - sa + 1, sc);
                } else {
                    for (int px = sa; px <= sb; ++px) row[px] = blendS(fgx, row[px], solidA32);
                }
            }
            x = sb + 1;
        }
        if (x <= e1) edge(x, e1);
        if (e0 < dminx) dminx = e0;
        if (e1 > dmaxx) dmaxx = e1;
        if (y < dminy) dminy = y;
        if (y > dmaxy) dmaxy = y;
    }
    if (dmaxx >= dminx) cv.markDirty(makeRect(dminx, dminy, dmaxx - dminx + 1, dmaxy - dminy + 1));
}

// Arc coverage modifier: angular wedge + optional round end caps.
struct ArcMod {
    static constexpr bool has = true;
    float cx, cy;
    float d0x, d0y, d1x, d1y;  // unit directions of start and end (0 = up, clockwise)
    bool wide;                 // sweep > 180
    bool caps;
    float capR;                // cap radius (half thickness)
    float c0x, c0y, c1x, c1y;  // cap centres

    float operator()(float px, float py, float cov) const {
        float rx = px - cx, ry = py - cy;
        float s0 = d0x * ry - d0y * rx;      // > 0: clockwise of start
        float s1 = -(d1x * ry - d1y * rx);   // > 0: counter-clockwise of end
        float w0 = fclamp01(0.5f + s0), w1 = fclamp01(0.5f + s1);
        float wedge = wide ? (w0 > w1 ? w0 : w1) : w0 * w1;
        if (wedge >= 1.f) return cov;
        float out = cov * wedge;
        if (caps) {
            float a = px - c0x, b = py - c0y;
            float cap = fclamp01(0.5f - (sqrtf(a * a + b * b) - capR));
            a = px - c1x;
            b = py - c1y;
            float cap1 = fclamp01(0.5f - (sqrtf(a * a + b * b) - capR));
            if (cap1 > cap) cap = cap1;
            if (cap > cov) cap = cov;
            if (cap > out) out = cap;
        }
        return out;
    }
};

}  // namespace

// ---------------------------------------------------------------------------------------------
// Public shape API
// ---------------------------------------------------------------------------------------------
void Canvas::line(float x0, float y0, float x1, float y1, Color c, float width) {
    if (width <= 0.f) return;
    Core A = makeSegment(x0, y0, x1, y1, width * 0.5f);
    scan(*this, A, nullptr, c, 255, NoMod());
}

void Canvas::fillCircle(float cx, float cy, float r, Color c, uint8_t alpha) {
    if (r <= 0.f) return;
    Core A = makeSegment(cx, cy, cx, cy, r);
    scan(*this, A, nullptr, c, alpha, NoMod());
}

void Canvas::ring(float cx, float cy, float r, float t, Color c) {
    if (r <= 0.f || t <= 0.f) return;
    Core A = makeSegment(cx, cy, cx, cy, r);
    if (t >= r) {
        scan(*this, A, nullptr, c, 255, NoMod());
        return;
    }
    Core B = makeSegment(cx, cy, cx, cy, r - t);
    scan(*this, A, &B, c, 255, NoMod());
}

void Canvas::arc(float cx, float cy, float r, float t, float deg0, float deg1, Color c, bool round_caps) {
    if (r <= 0.f || t <= 0.f) return;
    float sweep = deg1 - deg0;
    if (sweep >= 360.f) {
        ring(cx, cy, r, t, c);
        return;
    }
    if (sweep <= 0.f) return;
    if (t > r) t = r;
    const float a0 = deg0 * (kPi / 180.f), a1 = deg1 * (kPi / 180.f);
    ArcMod m;
    m.cx = cx;
    m.cy = cy;
    m.d0x = sinf(a0);
    m.d0y = -cosf(a0);
    m.d1x = sinf(a1);
    m.d1y = -cosf(a1);
    m.wide = sweep > 180.f;
    m.caps = round_caps;
    m.capR = t * 0.5f;
    float rc = r - t * 0.5f;
    m.c0x = cx + rc * m.d0x;
    m.c0y = cy + rc * m.d0y;
    m.c1x = cx + rc * m.d1x;
    m.c1y = cy + rc * m.d1y;
    Core A = makeSegment(cx, cy, cx, cy, r);
    if (t >= r) {
        scan(*this, A, nullptr, c, 255, m);
        return;
    }
    Core B = makeSegment(cx, cy, cx, cy, r - t);
    scan(*this, A, &B, c, 255, m);
}

void Canvas::fillRoundRect(int x, int y, int w, int h, int r, Color c, uint8_t alpha) {
    if (w <= 0 || h <= 0 || alpha == 0) return;
    int rmax = imin(w, h) / 2;
    if (r > rmax) r = rmax;
    if (r <= 0) {
        fillRectAlpha(x, y, w, h, c, alpha);
        return;
    }
    Core A = makeRectCore((float)(x + r), (float)(y + r), (float)(x + w - r), (float)(y + h - r), (float)r);
    scan(*this, A, nullptr, c, alpha, NoMod());
}

void Canvas::roundRect(int x, int y, int w, int h, int r, Color c, int t) {
    if (w <= 0 || h <= 0 || t <= 0) return;
    if (t * 2 >= imin(w, h)) {
        fillRoundRect(x, y, w, h, r, c, 255);
        return;
    }
    int rmax = imin(w, h) / 2;
    if (r > rmax) r = rmax;
    if (r < 0) r = 0;
    Core A = makeRectCore((float)(x + r), (float)(y + r), (float)(x + w - r), (float)(y + h - r), (float)r);
    int iw = w - 2 * t, ih = h - 2 * t;
    int ri = r - t;
    if (ri < 0) ri = 0;
    int rimax = imin(iw, ih) / 2;
    if (ri > rimax) ri = rimax;
    Core B = makeRectCore((float)(x + t + ri), (float)(y + t + ri), (float)(x + t + iw - ri),
                          (float)(y + t + ih - ri), (float)ri);
    scan(*this, A, &B, c, 255, NoMod());
}

// ---------------------------------------------------------------------------------------------
// Polygon: exact analytic area coverage (signed-area accumulation, as in fast font rasterisers).
// Each edge adds its signed area into one row buffer; a running sum gives each pixel's coverage.
// Cost per row ~ (edges crossing it x pixels they touch) + width: no sub-scanlines.
// Coverage is |winding area| clamped to 1 (non-zero rule for simple and same-direction shapes).
// ---------------------------------------------------------------------------------------------
namespace {
constexpr int kMaxPoly = 64;
constexpr int kAccMax = 256;  // >= canvas width (240)

// Add the area of the edge piece from (x, ...) to (xn, ...) spanning `d` (signed height) on one row.
// x, xn are in buffer coordinates; buffer has n + 2 cells.
inline void accumulate(float *a, int n, float x, float xn, float d) {
    if (x < 0.f && xn < 0.f) { a[0] += d; return; }  // all left of the clip: fully counts in the sum
    const float fn = (float)n;
    if (x >= fn && xn >= fn) return;                  // all right of the clip: invisible
    if (x < 0.f) x = 0.f; else if (x > fn) x = fn;
    if (xn < 0.f) xn = 0.f; else if (xn > fn) xn = fn;
    float x0 = x < xn ? x : xn, x1 = x < xn ? xn : x;
    int x0i = (int)x0;               // x0 >= 0: truncation is floor
    float x0floor = (float)x0i;
    int x1i = (int)x1;
    if ((float)x1i < x1) ++x1i;      // ceil
    if (x1i <= x0i + 1) {
        float xmf = 0.5f * (x + xn) - x0floor;
        a[x0i] += d - d * xmf;
        a[x0i + 1] += d * xmf;
        return;
    }
    float s = 1.0f / (x1 - x0);
    float x0f = x0 - x0floor;
    float a0 = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
    float x1f = x1 - (float)x1i + 1.0f;
    float am = 0.5f * s * x1f * x1f;
    a[x0i] += d * a0;
    if (x1i == x0i + 2) {
        a[x0i + 1] += d * (1.0f - a0 - am);
    } else {
        float a1 = s * (1.5f - x0f);
        a[x0i + 1] += d * (a1 - a0);
        float ds = d * s;
        for (int xi = x0i + 2; xi < x1i - 1; ++xi) a[xi] += ds;
        float a2 = a1 + (float)(x1i - x0i - 3) * s;
        a[x1i - 1] += d * (1.0f - a2 - am);
    }
    a[x1i] += d * am;
}
}  // namespace

void Canvas::fillPolygon(const float *xy, int n, Color c, uint8_t alpha) {
    if (n < 3 || alpha == 0 || !xy) return;
    if (n > kMaxPoly) n = kMaxPoly;
    // edges oriented top -> bottom, with direction sign; horizontal edges contribute nothing
    float ex0[kMaxPoly], ey0[kMaxPoly], ey1[kMaxPoly], dxdy[kMaxPoly], dir[kMaxPoly];
    int ne = 0;
    float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
    for (int i = 0; i < n; ++i) {
        int j = (i + 1 == n) ? 0 : i + 1;
        float xa = xy[2 * i], ya = xy[2 * i + 1], xb = xy[2 * j], yb = xy[2 * j + 1];
        if (xa < minx) minx = xa;
        if (xa > maxx) maxx = xa;
        if (ya < miny) miny = ya;
        if (ya > maxy) maxy = ya;
        if (ya == yb) continue;
        if (ya < yb) { ex0[ne] = xa; ey0[ne] = ya; ey1[ne] = yb; dir[ne] = 1.f; dxdy[ne] = (xb - xa) / (yb - ya); }
        else         { ex0[ne] = xb; ey0[ne] = yb; ey1[ne] = ya; dir[ne] = -1.f; dxdy[ne] = (xa - xb) / (ya - yb); }
        ++ne;
    }
    if (!ne) return;
    int bx0 = imax(ifloor(minx), clip_.x), bx1 = imin(iceil(maxx), clip_.x + clip_.w);
    int by0 = imax(ifloor(miny), clip_.y), by1 = imin(iceil(maxy), clip_.y + clip_.h);
    if (bx1 <= bx0 || by1 <= by0) return;
    if (bx1 - bx0 > kAccMax) bx1 = bx0 + kAccMax;
    const int bw = bx1 - bx0;
    const float fbx0 = (float)bx0;
    const uint32_t fgx = expand565(c);
    const uint16_t sc = bswap16(c);
    const float scale = 255.0f * (float)alpha / 255.0f;
    float a[kAccMax + 2];
    for (int y = by0; y < by1; ++y) {
        const float yt0 = (float)y, yb0 = yt0 + 1.0f;
        bool any = false;
        for (int e = 0; e < ne; ++e) {
            if (ey0[e] >= yb0 || ey1[e] <= yt0) continue;
            if (!any) { memset(a, 0, (size_t)(bw + 2) * sizeof(float)); any = true; }
            float yt = ey0[e] > yt0 ? ey0[e] : yt0;
            float yb = ey1[e] < yb0 ? ey1[e] : yb0;
            float x = ex0[e] + (yt - ey0[e]) * dxdy[e] - fbx0;
            float xn = x + dxdy[e] * (yb - yt);
            accumulate(a, bw, x, xn, (yb - yt) * dir[e]);
        }
        if (!any) continue;
        uint16_t *row = fb_ + y * w_ + bx0;
        float acc = 0.f;
        for (int i = 0; i < bw; ++i) {
            acc += a[i];
            float cv = acc < 0.f ? -acc : acc;
            if (cv < 0.002f) continue;
            if (cv > 1.0f) cv = 1.0f;
            int av = (int)(cv * scale + 0.5f);
            if (av >= 255) row[i] = sc;
            else if (av > 0) row[i] = blendS(fgx, row[i], a32of((uint32_t)av));
        }
    }
    markDirty(makeRect(bx0, by0, bw, by1 - by0));
}

void Canvas::fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
    float p[6] = {x0, y0, x1, y1, x2, y2};
    fillPolygon(p, 3, c, 255);
}

// ---------------------------------------------------------------------------------------------
// Dithered gradients
// ---------------------------------------------------------------------------------------------
namespace {

const uint8_t kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

struct Chan8 {
    int r, g, b;
};
inline Chan8 split8(Color c) {
    int r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
    return Chan8{(r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2)};
}
// v16: 8.8 fixed channel value 0..65280; returns level 0..maxLevel with ordered dither
inline int quant(int v16, int maxLevel, int bayer) {
    int q = v16 * maxLevel;
    int thr = ((bayer * 2 + 1) * 65280) / 32;
    return (q + thr) / 65280;
}
inline uint16_t packSwapped(int r5, int g6, int b5) { return bswap16((uint16_t)((r5 << 11) | (g6 << 5) | b5)); }

inline void ditherPixel(const Chan8 &a, const Chan8 &b, int t16, int bayer, uint16_t &out) {
    int r = (a.r << 8) + (((b.r - a.r) * t16) >> 8);
    int g = (a.g << 8) + (((b.g - a.g) * t16) >> 8);
    int bl = (a.b << 8) + (((b.b - a.b) * t16) >> 8);
    out = packSwapped(quant(r, 31, bayer), quant(g, 63, bayer), quant(bl, 31, bayer));
}

inline void fillPattern(uint16_t *p, int n, int phase, const uint16_t pat[4]) {
    if (n <= 0) return;
    if (((uintptr_t)p & 2u) != 0) {
        *p++ = pat[phase & 3];
        ++phase;
        --n;
    }
    uint32_t w0 = (uint32_t)pat[phase & 3] | ((uint32_t)pat[(phase + 1) & 3] << 16);
    uint32_t w1 = (uint32_t)pat[(phase + 2) & 3] | ((uint32_t)pat[(phase + 3) & 3] << 16);
    u32a *q = (u32a *)p;
    while (n >= 4) {
        q[0] = w0;
        q[1] = w1;
        q += 2;
        n -= 4;
    }
    if (n >= 2) {
        *q++ = w0;
        n -= 2;
    }
    if (n) *(uint16_t *)q = pat[phase & 3];
}

}  // namespace

void Canvas::gradientV(int x, int y, int w, int h, Color top, Color bottom) {
    if (w <= 0 || h <= 0) return;
    int x0 = imax(x, clip_.x), x1 = imin(x + w, clip_.x + clip_.w);
    int y0 = imax(y, clip_.y), y1 = imin(y + h, clip_.y + clip_.h);
    if (x1 <= x0 || y1 <= y0) return;
    Chan8 a = split8(top), b = split8(bottom);
    for (int j = y0; j < y1; ++j) {
        int t16 = h > 1 ? ((j - y) * 65536) / (h - 1) : 0;
        uint16_t pat[4];
        for (int k = 0; k < 4; ++k) ditherPixel(a, b, t16, kBayer4[j & 3][k], pat[k]);
        fillPattern(fb_ + j * w_ + x0, x1 - x0, x0 & 3, pat);
    }
    markDirty(makeRect(x0, y0, x1 - x0, y1 - y0));
}

void Canvas::gradientH(int x, int y, int w, int h, Color left, Color right) {
    if (w <= 0 || h <= 0) return;
    int x0 = imax(x, clip_.x), x1 = imin(x + w, clip_.x + clip_.w);
    int y0 = imax(y, clip_.y), y1 = imin(y + h, clip_.y + clip_.h);
    if (x1 <= x0 || y1 <= y0) return;
    Chan8 a = split8(left), b = split8(right);
    constexpr int kChunk = 256;
    uint16_t cp[4][kChunk];
    for (int cx = x0; cx < x1; cx += kChunk) {
        int n = imin(kChunk, x1 - cx);
        for (int i = 0; i < n; ++i) {
            int t16 = w > 1 ? ((cx + i - x) * 65536) / (w - 1) : 0;
            for (int ph = 0; ph < 4; ++ph) ditherPixel(a, b, t16, kBayer4[ph][(cx + i) & 3], cp[ph][i]);
        }
        for (int j = y0; j < y1; ++j) memcpy(fb_ + j * w_ + cx, cp[j & 3], (size_t)n * 2);
    }
    markDirty(makeRect(x0, y0, x1 - x0, y1 - y0));
}

}  // namespace jx
