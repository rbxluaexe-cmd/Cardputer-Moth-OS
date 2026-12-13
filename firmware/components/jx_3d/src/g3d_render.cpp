// jx_3d renderer.
//
// One geometry pass per frame: every visible object's vertices go to view space (z forward), are projected to
// 1/16-pixel fixed point with a 16-bit depth (d = near/z, which is affine in screen space), lit triangles are
// stored once (10 B each) with the range of depth bands they touch. Then each band (band_h rows) clears its
// small depth buffer and rasterizes the triangles that touch it.
//
// Rasterizer: scanline spans, vertices snapped to 1/16 px, edges walked top->bottom in 16.16 with an exact
// integer step (x(row) = x_top + floor(k*slope/16)), so an edge shared by two triangles gives the same x on
// every row in both. Coverage = pixel centre rule, top-left: a row is covered when ytop <= yc < ybottom, a pixel
// when xleft <= xc < xright. Hence no cracks and no double hits on shared edges.
// Clipping: triangles whose sphere-tested object crosses the near plane or the guard band (512 px outside the
// viewport, which keeps every coordinate inside int16 and every edge product inside int32) are clipped in view
// space; each new vertex on an edge is computed from the inside end towards the outside end, so the two
// triangles sharing that edge produce bit-identical vertices.
#include <stdlib.h>
#include <string.h>

#include "jx_3d.h"

#if defined(ESP_PLATFORM) && defined(JX3D_IRAM) && JX3D_IRAM
#define JX3D_HOT __attribute__((section(".iram1.jx3d")))
#else
#define JX3D_HOT
#endif

namespace jx::g3d {

struct Renderer::SV {   // projected vertex, 8 B
    int16_t x, y;       // 1/16 px
    uint16_t d;         // depth: near/z * kDScale (bigger = nearer)
    uint8_t fog;        // 0 = clear .. 255 = sky
    uint8_t pad;
};
struct Renderer::TR {   // visible triangle, 8 B
    uint16_t v[3];      // SV indices
    Color color;        // native RGB565, lit (fog is applied in the raster from the corners' fog)
};

namespace {

constexpr int kSub = 16;           // sub-pixel steps per pixel (4 bits)
constexpr int kGuard = 512;        // guard band in pixels
constexpr int kMaxView = 512;      // widest/tallest viewport (keeps all fixed-point math in range)
constexpr float kDScale = 65000.f; // depth at the near plane (headroom below 65535 for rounding)
constexpr int kFogLevels = 32;

enum : uint16_t {
    C_NEAR = 1, C_FAR = 2, C_GL = 4, C_GR = 8, C_GT = 16, C_GB = 32,
    C_SL = 64, C_SR = 128, C_ST = 256, C_SB = 512, C_BAD = 1024,
    C_CLIP = C_NEAR | C_GL | C_GR | C_GT | C_GB,
    C_REJECT = C_NEAR | C_FAR | C_SL | C_SR | C_ST | C_SB,
    C_NOPROJ = C_CLIP | C_BAD,
};

#if defined(__GNUC__)
typedef uint32_t __attribute__((may_alias)) u32a;
#else
typedef uint32_t u32a;
#endif

inline uint16_t bswap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }
// per-channel product of two RGB565 colours (0xFFFF = identity)
inline Color tint565(Color c, Color t)
{
    uint32_t r = ((c >> 11) & 31) * ((t >> 11) & 31) / 31, g = ((c >> 5) & 63) * ((t >> 5) & 63) / 63, b = (c & 31) * (t & 31) / 31;
    return (Color)((r << 11) | (g << 5) | b);
}
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline float fclampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int round16(float v) { return (int)(v * 16.f + 65536.5f) - 65536; }   // v*16 rounded; |v*16| < 65536

// clip planes in view space (x right, y up, z forward); inside when >= 0
struct Plane {
    float a, b, c, d;   // a*x + b*y + c*z + d
    float eval(Vec3 p) const { return a * p.x + b * p.y + c * p.z + d; }
};

struct Edge {
    int32_t x, step;    // 16.16 px at the current row, per-row step
    void init(int xt, int yt, int xb, int yb, int row)
    {
        step = (int32_t)(((int32_t)(xb - xt) * 65536) / (yb - yt));
        x = (xt << 12) + (int32_t)(((int64_t)(row * kSub + kSub / 2 - yt) * step) >> 4);
    }
};

JX3D_HOT void span_flat(uint16_t *zp, uint16_t *cp, int n, uint32_t D, int32_t dD, uint16_t col)
{
    for (; n > 0; --n) {
        uint32_t z = D >> 16;
        if (z > *zp) {
            *zp = (uint16_t)z;
            *cp = col;
        }
        ++zp;
        ++cp;
        D += (uint32_t)dD;
    }
}

JX3D_HOT void span_ramp(uint16_t *zp, uint16_t *cp, int n, uint32_t D, int32_t dD, int32_t F, int32_t dF,
                        const uint16_t *ramp)
{
    for (; n > 0; --n) {
        uint32_t z = D >> 16;
        if (z > *zp) {
            *zp = (uint16_t)z;
            *cp = ramp[F >> 16];
        }
        ++zp;
        ++cp;
        D += (uint32_t)dD;
        F += dF;
    }
}

void span_count(uint16_t *cp, int n)
{
    for (; n > 0; --n, ++cp) *cp = bswap16((uint16_t)(bswap16(*cp) + 1));
}

inline void rgb_of(Color c, float &r, float &g, float &b)
{
    r = (float)(((c >> 11) & 31) * 255 / 31);
    g = (float)(((c >> 5) & 63) * 255 / 63);
    b = (float)((c & 31) * 255 / 31);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------------------------
void Renderer::release()
{
    if (block_) {
        if (cfg_.alloc.release) cfg_.alloc.release(cfg_.alloc.ud, block_);
        else free(block_);
    }
    block_ = nullptr;
    bytes_ = 0;
    zb_ = nullptr;
    sv_ = nullptr;
    tr_ = nullptr;
    scratch_ = nullptr;
    codes_ = nullptr;
    sv_cap_ = tr_cap_ = scratch_cap_ = 0;
}

const char *Renderer::init(const Scene &s, const RenderConfig &cfg)
{
    release();
    if (cfg.band_h < 4 || cfg.band_h > 256) return "band_h out of range (4..256)";
    if (cfg.max_width < 1 || cfg.max_width > kMaxView) return "max_width out of range (1..512)";
    cfg_ = cfg;
    uint32_t t = s.total_object_tris(), v = s.total_object_verts();
    int tc = cfg.max_tris > 0 ? cfg.max_tris : (int)(t + t / 16 + 64 < 2048 ? t + t / 16 + 64 : 2048);
    int vc = cfg.max_verts > 0 ? cfg.max_verts : (int)(v + v / 16 + 128 < 8192 ? v + v / 16 + 128 : 8192);
    if (tc > 65535) tc = 65535;
    if (vc > 65535) vc = 65535;
    int sc = s.max_mesh_verts() > 0 ? s.max_mesh_verts() : 1;
    size_t o_z = 0, o_sv = (o_z + (size_t)cfg.max_width * cfg.band_h * 2 + 7) & ~(size_t)7;
    size_t o_tr = (o_sv + (size_t)vc * sizeof(SV) + 7) & ~(size_t)7;
    size_t o_sc = (o_tr + (size_t)tc * sizeof(TR) + 7) & ~(size_t)7;
    size_t o_cd = (o_sc + (size_t)sc * sizeof(Vec3) + 7) & ~(size_t)7;
    size_t total = o_cd + (size_t)sc * 2;
    uint8_t *b = (uint8_t *)(cfg.alloc.alloc ? cfg.alloc.alloc(cfg.alloc.ud, total) : malloc(total));
    if (!b) return "out of memory";
    block_ = b;
    bytes_ = total;
    zb_ = (uint16_t *)(b + o_z);
    sv_ = (SV *)(b + o_sv);
    tr_ = (TR *)(b + o_tr);
    scratch_ = (Vec3 *)(b + o_sc);
    codes_ = (uint16_t *)(b + o_cd);
    sv_cap_ = vc;
    tr_cap_ = tc;
    scratch_cap_ = sc;
    return nullptr;
}

bool Renderer::project(Vec3 w, float *sx, float *sy) const
{
    Vec3 p = xform(view_, w);
    if (!(p.z > 1e-6f)) return false;
    float iz = 1.0f / p.z;
    *sx = cx_ + f_ * p.x * iz;
    *sy = cy_ - f_ * p.y * iz;
    return true;
}

void Renderer::render(const Scene &s, Canvas &cv) { render(s, cv, Rect{0, 0, (int16_t)cv.width(), (int16_t)cv.height()}, nullptr); }

// ---------------------------------------------------------------------------------------------
// geometry
// ---------------------------------------------------------------------------------------------
void Renderer::render(const Scene &s, Canvas &cv, Rect vp, BandTarget *bands)
{
    st_ = RenderStats{};
    nsv_ = ntr_ = 0;
    uint32_t t0 = cfg_.clock_us ? cfg_.clock_us() : 0;
    vp = vp.intersect(Rect{0, 0, (int16_t)cv.width(), (int16_t)cv.height()});
    if (vp.w > cfg_.max_width) vp.w = (int16_t)cfg_.max_width;
    if (vp.h > kMaxView) vp.h = kMaxView;
    vp_ = vp;
    if (!block_ || vp.empty()) return;

    const Camera &cam = s.camera;
    const Env &env = s.env;
    const float vx = vp.x, vy = vp.y, vw = vp.w, vh = vp.h;
    // view matrix: rows = camera right, up, forward (z forward, left-handed screen space)
    Quat cq = normalize(cam.rot);
    Vec3 X = rotate(cq, Vec3{1, 0, 0}), Y = rotate(cq, Vec3{0, 1, 0}), F = rotate(cq, Vec3{0, 0, -1});
    Mat34 V = {{{X.x, X.y, X.z, -dot(X, cam.pos)}, {Y.x, Y.y, Y.z, -dot(Y, cam.pos)}, {F.x, F.y, F.z, -dot(F, cam.pos)}}};
    view_ = V;
    float fov = (cam.fov_y >= 1.f && cam.fov_y <= 170.f ? cam.fov_y : 60.f) * 0.5f * 3.14159265f / 180.f;   // NaN -> 60
    float near = cam.near_z > 1e-4f ? cam.near_z : 1e-4f;
    float far = cam.far_z > near ? cam.far_z : near * 2;
    f_ = (vh * 0.5f) / tanf(fov);
    cx_ = vx + vw * 0.5f;
    cy_ = vy + vh * 0.5f;
    near_ = near;
    const float f = f_, cx = cx_, cy = cy_;
    const float G = (float)kGuard;
    // side planes (screen, then guard band)
    const Plane P[8] = {
        {f, 0, cx - vx, 0},          {-f, 0, vx + vw - cx, 0},     {0, -f, cy - vy, 0},          {0, f, vy + vh - cy, 0},
        {f, 0, cx - (vx - G), 0},    {-f, 0, vx + vw + G - cx, 0}, {0, -f, cy - (vy - G), 0},    {0, f, vy + vh + G - cy, 0},
    };
    float Pn[8];
    for (int i = 0; i < 8; ++i) Pn[i] = 1.0f / sqrtf(P[i].a * P[i].a + P[i].b * P[i].b + P[i].c * P[i].c);

    // light (view space), ambient and light colour, fog
    Vec3 Ld = normalize(env.light_dir);
    Vec3 Lv{dot(X, Ld), dot(Y, Ld), dot(F, Ld)};
    const float ar = ((env.ambient >> 16) & 255) / 255.f, ag = ((env.ambient >> 8) & 255) / 255.f, ab = (env.ambient & 255) / 255.f;
    const float lr = ((env.light >> 16) & 255) / 255.f, lg = ((env.light >> 8) & 255) / 255.f, lb = (env.light & 255) / 255.f;
    sky_ = rgb((env.sky >> 16) & 255, (env.sky >> 8) & 255, env.sky & 255);
    sky_sw_ = bswap16(sky_);
    const bool fog_on = env.fog && env.fog_end > env.fog_start;
    const float fog_s = env.fog_start, fog_k = fog_on ? 255.f / (env.fog_end - env.fog_start) : 0;
    const float dk = near * kDScale;
    fog_dk_ = dk;
    fog_s_ = fog_s;
    fog_k31_ = fog_k * (kFogLevels - 1) / 255.f;
    const int bh = cfg_.band_h;
    const int vx0 = vp.x, vx1 = vp.x + vp.w, vy0 = vp.y, vy1 = vp.y + vp.h;

    // clamp limits: the guard band plus rounding slack; keeps every coordinate and edge product in range
    const float gx0 = vx - G - 64, gx1 = vx + vw + G + 64, gy0 = vy - G - 64, gy1 = vy + vh + G + 64;
    auto project_into = [&](SV &o, Vec3 p, bool nofog) {
        float iz = 1.0f / p.z;
        o.x = (int16_t)round16(fclampf(cx + f * p.x * iz, gx0, gx1));
        o.y = (int16_t)round16(fclampf(cy - f * p.y * iz, gy0, gy1));
        float d = dk * iz + 0.5f;
        o.d = (uint16_t)(d < 1.f ? 1.f : (d > 65535.f ? 65535.f : d));
        o.fog = (fog_on && !nofog) ? (uint8_t)(fclampf((p.z - fog_s) * fog_k, 0.f, 255.f) + 0.5f) : 0;
        o.pad = 0;
    };

    // lit colour of a triangle from its view-space corners
    auto shade = [&](Vec3 a, Vec3 b, Vec3 c, Color face, bool unlit, Color tint) -> Color {
        if (tint) face = tint565(face, tint);
        if (unlit) return face;
        Vec3 m = cross(c - a, b - a);   // true normal, expressed in z-forward space
        if (dot(m, a) > 0) m = -m;      // light the side that faces the camera
        float l2 = dot(m, m);
        float ndl = l2 > 0 ? -dot(m, Lv) / sqrtf(l2) : 0;
        if (ndl < 0) ndl = 0;
        float r, g, bb;
        rgb_of(face, r, g, bb);
        r *= ar + lr * ndl;
        g *= ag + lg * ndl;
        bb *= ab + lb * ndl;
        return rgb((uint8_t)fclampf(r, 0, 255), (uint8_t)fclampf(g, 0, 255), (uint8_t)fclampf(bb, 0, 255));
    };

    // store a projected triangle (indices into sv_)
    auto emit = [&](int ia, int ib, int ic, Color col) {
        const SV &A = sv_[ia], &B = sv_[ib], &C = sv_[ic];
        int ymin = imin(A.y, imin(B.y, C.y)), ymax = imax(A.y, imax(B.y, C.y));
        int xmin = imin(A.x, imin(B.x, C.x)), xmax = imax(A.x, imax(B.x, C.x));
        int r0 = imax((ymin + 7) >> 4, vy0), r2 = imin((ymax + 7) >> 4, vy1);
        int c0 = imax((xmin + 7) >> 4, vx0), c2 = imin((xmax + 7) >> 4, vx1);
        if (r0 >= r2 || c0 >= c2) return;   // covers no pixel centre of the viewport
        if (ntr_ >= tr_cap_) {
            st_.tris_dropped++;
            return;
        }
        TR &t = tr_[ntr_++];
        t.v[0] = (uint16_t)ia;
        t.v[1] = (uint16_t)ib;
        t.v[2] = (uint16_t)ic;
        t.color = col;
        st_.tris_drawn++;
    };

    for (int oi = 0; oi < s.object_count(); ++oi) {
        const Object &o = s.object(oi);
        if ((o.flags & (OBJ_HIDDEN | OBJ_FREE)) || o.mesh == kNone || o.mesh >= s.mesh_count()) continue;
        const Mesh &m = s.mesh(o.mesh);
        st_.objects++;
        Mat34 MV = V * mat_trs(o.pos, normalize(o.rot), o.scale);
        Vec3 c = xform(MV, m.center);
        float sc = fmaxf(fabsf(o.scale.x), fmaxf(fabsf(o.scale.y), fabsf(o.scale.z)));
        float r = m.radius * sc;
        if (!(fabsf(c.x) < 1e7f && fabsf(c.y) < 1e7f && fabsf(c.z) < 1e7f && r < 1e7f)) {   // NaN/huge: skip
            st_.objects_culled++;
            continue;
        }
        // sphere vs frustum
        bool out = c.z + r < near || c.z - r > far;
        bool slow = c.z - r < near || c.z + r > far;
        for (int i = 0; i < 4 && !out; ++i) out = P[i].eval(c) * Pn[i] < -r;
        for (int i = 4; i < 8 && !slow; ++i) slow = P[i].eval(c) * Pn[i] < r;
        if (out) {
            st_.objects_culled++;
            continue;
        }
        if (m.nv > scratch_cap_ || nsv_ + m.nv > sv_cap_) {
            st_.objects_dropped++;
            continue;
        }
        const int base = nsv_;
        nsv_ += m.nv;
        st_.verts += m.nv;
        const bool flip = (o.scale.x * o.scale.y * o.scale.z) < 0;
        const bool two = o.flags & OBJ_TWO_SIDED, unlit = o.flags & OBJ_UNLIT, nofog = o.flags & OBJ_NO_FOG;
        // vertices
        for (int i = 0; i < m.nv; ++i) {
            Vec3 p = xform(MV, m.v[i]);
            scratch_[i] = p;
            if (!slow) {
                project_into(sv_[base + i], p, nofog);
                continue;
            }
            uint16_t code = 0;
            if (!(fabsf(p.x) < 1e7f && fabsf(p.y) < 1e7f && fabsf(p.z) < 1e7f)) code = C_BAD;
            else {
                if (p.z < near) code |= C_NEAR;
                if (p.z > far) code |= C_FAR;
                for (int k = 0; k < 8; ++k)
                    if (P[k].eval(p) < 0) code |= (uint16_t)(k < 4 ? (C_SL << k) : (C_GL << (k - 4)));
            }
            codes_[i] = code;
            if (!(code & C_NOPROJ)) project_into(sv_[base + i], p, nofog);
        }
        // triangles
        for (int ti = 0; ti < m.nt; ++ti) {
            const Tri &t = m.t[ti];
            st_.tris_in++;
            uint16_t ocode = 0;
            if (slow) {
                uint16_t ca = codes_[t.a], cb = codes_[t.b], cc = codes_[t.c];
                if (ca & cb & cc & C_REJECT) continue;
                ocode = ca | cb | cc;
                if (ocode & C_BAD) continue;
            }
            if (!(ocode & C_CLIP)) {
                const SV &A = sv_[base + t.a], &B = sv_[base + t.b], &C = sv_[base + t.c];
                int64_t area = (int64_t)(B.x - A.x) * (C.y - A.y) - (int64_t)(C.x - A.x) * (B.y - A.y);
                if (area == 0) continue;
                if (((area < 0) == flip) && !two) {   // screen y is down: CCW front faces give area < 0
                    st_.tris_backface++;
                    continue;
                }
                Color col = shade(scratch_[t.a], scratch_[t.b], scratch_[t.c], t.color, unlit, o.tint);
                emit(base + t.a, base + t.b, base + t.c, col);
                continue;
            }
            // ---- clip path (near plane and/or guard band) ----
            Vec3 a = scratch_[t.a], b = scratch_[t.b], cc3 = scratch_[t.c];
            Vec3 mm = cross(cc3 - a, b - a);
            const bool front_view = dot(mm, a) < 0;   // CCW as seen: screen area < 0
            bool front = front_view != flip;
            if (!front && !two) {
                st_.tris_backface++;
                continue;
            }
            st_.tris_clipped++;
            struct PV {
                Vec3 p;
                int sv;   // -1 = new vertex
            };
            PV poly[2][10];
            int n = 3, cur = 0;
            poly[0][0] = {a, base + t.a};
            poly[0][1] = {b, base + t.b};
            poly[0][2] = {cc3, base + t.c};
            for (int pl = 0; pl < 5 && n >= 3; ++pl) {
                if (pl == 0 && !(ocode & C_NEAR)) continue;
                const PV *in = poly[cur];
                PV *outp = poly[cur ^ 1];
                int k = 0;
                float dv[10];
                bool any_out = false;
                for (int i = 0; i < n; ++i) {
                    dv[i] = pl == 0 ? in[i].p.z - near : P[3 + pl].eval(in[i].p);
                    any_out |= dv[i] < 0;
                }
                // a guard plane is applied when the CURRENT polygon pokes out (a near-clip vertex may): decided
                // from shared vertices only, so two triangles sharing an edge always clip it the same way
                if (!any_out) continue;
                for (int i = 0; i < n; ++i) {
                    int j = i + 1 == n ? 0 : i + 1;
                    bool ii = dv[i] >= 0, jj = dv[j] >= 0;
                    if (ii) outp[k++] = in[i];
                    if (ii != jj) {
                        // canonical: from the inside end towards the outside end
                        const PV &I = ii ? in[i] : in[j];
                        const PV &O = ii ? in[j] : in[i];
                        float di = ii ? dv[i] : dv[j], dO = ii ? dv[j] : dv[i];
                        float tt = di / (di - dO);
                        Vec3 q = I.p + (O.p - I.p) * tt;
                        if (pl == 0) q.z = near;
                        outp[k++] = {q, -1};
                    }
                }
                n = k;
                cur ^= 1;
            }
            if (n < 3) continue;
            PV *pv = poly[cur];
            if (nsv_ + n > sv_cap_) {
                st_.tris_dropped++;
                continue;
            }
            for (int i = 0; i < n; ++i)
                if (pv[i].sv < 0) {
                    project_into(sv_[nsv_], pv[i].p, nofog);
                    pv[i].sv = nsv_++;
                }
            Color col = shade(a, b, cc3, t.color, unlit, o.tint);
            for (int i = 1; i + 1 < n; ++i) {
                const SV &A = sv_[pv[0].sv], &B = sv_[pv[i].sv], &C = sv_[pv[i + 1].sv];
                int64_t area = (int64_t)(B.x - A.x) * (C.y - A.y) - (int64_t)(C.x - A.x) * (B.y - A.y);
                if (area == 0 || (area < 0) != front_view) continue;   // a sliver flipped by snapping would overlap
                emit(pv[0].sv, pv[i].sv, pv[i + 1].sv, col);
            }
        }
    }
    uint32_t t1 = cfg_.clock_us ? cfg_.clock_us() : 0;

    // ---- raster, band by band ----
    int nb = (vp.h + bh - 1) / bh;
    const int W = cv.width();
    for (int b = 0; b < nb; ++b) {
        int y0 = vy0 + b * bh, y1 = imin(y0 + bh, vy1);
        int stride = W;
        uint16_t *rows = bands ? bands->band_begin(y0, y1, &stride) : nullptr;
        if (!rows) {
            rows = cv.data() + (size_t)y0 * W;
            stride = W;
            if (bands) cv.markDirty(Rect{vp.x, (int16_t)y0, vp.w, (int16_t)(y1 - y0)});
        }
        raster_band(y0, y1, rows, stride);
        if (bands) bands->band_end(y0, y1);
    }
    if (!bands) cv.markDirty(vp);
    if (cfg_.clock_us) {
        uint32_t t2 = cfg_.clock_us();
        st_.us_geometry = t1 - t0;
        st_.us_raster = t2 - t1;
    }
}

// ---------------------------------------------------------------------------------------------
// raster
// ---------------------------------------------------------------------------------------------
void Renderer::raster_band(int y0, int y1, uint16_t *rows, int W)
{
    const int vx0 = vp_.x, vx1 = vp_.x + vp_.w, zw = vp_.w;
    const bool dbg = cfg_.debug_count;
    memset(zb_, 0, (size_t)zw * (y1 - y0) * 2);
    {
        uint32_t w2 = ((uint32_t)sky_sw_ << 16) | sky_sw_;
        uint16_t fill = dbg ? 0 : sky_sw_;
        if (dbg) w2 = 0;
        for (int r = y0; r < y1; ++r) {
            uint16_t *p = rows + (r - y0) * W + vx0;
            int n = zw;
            if (((uintptr_t)p & 2) && n) {
                *p++ = fill;
                --n;
            }
            u32a *q = (u32a *)(void *)p;
            for (int i = 0; i < (n >> 1); ++i) q[i] = w2;
            if (n & 1) p[n - 1] = fill;
        }
    }
    uint16_t rampbuf[kFogLevels + 2];
    const uint16_t *ramp = rampbuf + 1;

    for (int ti = 0; ti < ntr_; ++ti) {
        const TR &t = tr_[ti];
        const SV *v0 = &sv_[t.v[0]], *v1 = &sv_[t.v[1]], *v2 = &sv_[t.v[2]];
        if (v1->y < v0->y) { const SV *x = v0; v0 = v1; v1 = x; }
        if (v2->y < v1->y) { const SV *x = v1; v1 = v2; v2 = x; }
        if (v1->y < v0->y) { const SV *x = v0; v0 = v1; v1 = x; }
        // rows with a pixel centre in [Y0, Y2): skip the triangle unless they meet this band
        if (((v0->y + 7) >> 4) >= y1 || ((v2->y + 7) >> 4) <= y0) continue;
        st_.band_setups++;
        const int X0 = v0->x, Y0 = v0->y, X1 = v1->x, Y1 = v1->y, X2 = v2->x, Y2 = v2->y;
        int32_t area = (X2 - X0) * (Y1 - Y0) - (Y2 - Y0) * (X1 - X0);   // |coords| < 2^15 -> products < 2^30
        if (area == 0) continue;
        const bool midLeft = area > 0;
        const int r0 = (Y0 + 7) >> 4, r1 = (Y1 + 7) >> 4, r2 = (Y2 + 7) >> 4;

        // depth plane d(px, py) in pixel units around vertex 0
        const float fx0 = X0 * (1.f / kSub), fy0 = Y0 * (1.f / kSub);
        const float ex1 = (X1 - X0) * (1.f / kSub), ey1 = (Y1 - Y0) * (1.f / kSub);
        const float ex2 = (X2 - X0) * (1.f / kSub), ey2 = (Y2 - Y0) * (1.f / kSub);
        const float inv = 1.0f / (ex1 * ey2 - ex2 * ey1);
        const float dd1 = (float)v1->d - v0->d, dd2 = (float)v2->d - v0->d;
        const float dA = (dd1 * ey2 - dd2 * ey1) * inv, dB = (dd2 * ex1 - dd1 * ex2) * inv;
        const float dC = v0->d;   // d = dA*(x - x0) + dB*(y - y0) + dC
        const bool steep = !(fabsf(dA) < 32767.f);
        const int32_t dD = steep ? 0 : (int32_t)(dA * 65536.f);
        // fog: flat (one colour) when the corners differ by less than one ramp level, else per pixel: the level
        // is exact (from the depth, z = dk/d) at both ends of every span and linear in between, so neighbouring
        // triangles agree on their shared edges even when huge clipped triangles carry far-apart corners
        const int fmin = imin(v0->fog, imin(v1->fog, v2->fog)), fmax = imax(v0->fog, imax(v1->fog, v2->fog));
        const bool grad = !dbg && fmax - fmin >= 256 / kFogLevels;
        // flat: the same 32 levels as the ramp, so flat and per-pixel neighbours pick identical colours
        const int flev = ((v0->fog + v1->fog + v2->fog) * (kFogLevels - 1) + 3 * 127) / (3 * 255);
        uint16_t col = bswap16(flev == 0 || grad ? t.color : mix(t.color, sky_, (uint8_t)(flev * 255 / (kFogLevels - 1))));
        const float ftop = kFogLevels - 0.01f;
        auto level = [&](float d) { return fclampf((fog_dk_ / (d > 0.5f ? d : 0.5f) - fog_s_) * fog_k31_ + 0.5f, 0.f, ftop); };
        if (grad) {
            for (int i = 0; i < kFogLevels; ++i)
                rampbuf[1 + i] = bswap16(mix(t.color, sky_, (uint8_t)(i * 255 / (kFogLevels - 1))));
            rampbuf[0] = rampbuf[1];
            rampbuf[kFogLevels + 1] = rampbuf[kFogLevels];
        }

        for (int seg = 0; seg < 2; ++seg) {
            int ra = seg == 0 ? r0 : r1, rb = seg == 0 ? r1 : r2;
            int rs = imax(ra, y0), re = imin(rb, y1);
            if (rs >= re) continue;
            Edge e_long, e_short;
            e_long.init(X0, Y0, X2, Y2, rs);
            if (seg == 0) e_short.init(X0, Y0, X1, Y1, rs);
            else e_short.init(X1, Y1, X2, Y2, rs);
            Edge L = midLeft ? e_short : e_long;
            Edge R = midLeft ? e_long : e_short;
            for (int r = rs; r < re; ++r, L.x += L.step, R.x += R.step) {
                int xs = (L.x + 0x7FFF) >> 16, xe = (R.x + 0x7FFF) >> 16;
                if (xs < vx0) xs = vx0;
                if (xe > vx1) xe = vx1;
                int n = xe - xs;
                if (n <= 0) continue;
                st_.pixels += n;
                uint16_t *cp = rows + (r - y0) * W + xs;
                if (dbg) {
                    span_count(cp, n);
                    continue;
                }
                uint16_t *zp = zb_ + (r - y0) * zw + (xs - vx0);
                const float px = xs + 0.5f - fx0, py = r + 0.5f - fy0;   // relative to vertex 0
                float d = dA * px + dB * py + dC;
                if (steep) {   // nearly edge-on sliver: evaluate every pixel
                    for (int i = 0; i < n; ++i) {
                        float di = fclampf(d + dA * i, 0.f, 65535.f);
                        uint16_t z = (uint16_t)di;
                        if (z > zp[i]) {
                            zp[i] = z;
                            cp[i] = grad ? ramp[(int)level(di)] : col;
                        }
                    }
                    continue;
                }
                uint32_t D = (uint32_t)(fclampf(d, 0.f, 65535.f) * 65536.f);
                if (grad) {
                    // fog index from the span ends (clamped): F stays inside the ramp whatever the slope
                    int32_t Fs = (int32_t)(level(d) * 65536.f);
                    int32_t Fe = (int32_t)(level(d + dA * (n - 1)) * 65536.f);
                    span_ramp(zp, cp, n, D, dD, Fs, n > 1 ? (Fe - Fs) / (n - 1) : 0, ramp);
                } else {
                    span_flat(zp, cp, n, D, dD, col);
                }
            }
        }
    }
}

}  // namespace jx::g3d
