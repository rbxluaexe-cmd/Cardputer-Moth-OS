// JANUS 3D simulator: renders the jx_3d test scenes to PNGs, checks coverage (no cracks / no double hits),
// round-trips every scene through the .j3d writer + loader and fuzzes the loader.
//   gfx3d_demo                      all tests -> tools/sim/out/g3d_*.png + g3d_*.j3d, exit code 1 on failure
//   gfx3d_demo info <file.j3d>      load + print a summary
//   gfx3d_demo render <file.j3d> <out.png>
//   gfx3d_demo fuzz <iterations>    just the fuzzer (more iterations)
#include <chrono>
#include <math.h>
#include <random>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "jx_3d.h"
#include "jx_3d_build.h"
#include "jx_gfx.h"
#include "png.h"

using namespace jx;
using namespace jx::g3d;

static const int W = 240, H = 135;
static std::string g_out = SIM_OUT_DIR;
static int g_fail = 0;
static uint16_t g_fb[W * H];

#define CHECK(c, ...)                                   \
    do {                                                \
        if (!(c)) {                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            ++g_fail;                                   \
        }                                               \
    } while (0)

static uint32_t now_us()
{
    using namespace std::chrono;
    return (uint32_t)duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

static void savePng(const Canvas &cv, const std::string &path, int scale)
{
    int w = cv.width(), h = cv.height();
    std::vector<uint16_t> px((size_t)w * h);
    cv.readRect(Rect{0, 0, (int16_t)w, (int16_t)h}, px.data());
    int ow = w * scale, oh = h * scale;
    std::vector<uint8_t> rgb((size_t)ow * oh * 3);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            uint16_t c = px[(size_t)(y / scale) * w + x / scale];
            uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            uint8_t *o = &rgb[((size_t)y * ow + x) * 3];
            o[0] = (uint8_t)((r << 3) | (r >> 2));
            o[1] = (uint8_t)((g << 2) | (g >> 4));
            o[2] = (uint8_t)((b << 3) | (b >> 2));
        }
    if (!writePng(path.c_str(), ow, oh, rgb.data())) printf("cannot write %s\n", path.c_str());
}

static void saveShot(const Canvas &cv, const char *name)
{
    savePng(cv, g_out + "/" + name + ".png", 1);
    savePng(cv, g_out + "/" + name + "_x3.png", 3);
}

// ---------------------------------------------------------------------------------------------
// test scenes
// ---------------------------------------------------------------------------------------------
static Color checker(float x, float z, float, void *)
{
    return (((int)floorf(x) + (int)floorf(z)) & 1) ? hex(0xC8C8C0) : hex(0x9A9A92);
}

static void scene_cubes(SceneBuilder &b)
{
    b.env.fog = false;
    b.env.sky = 0x9CC6EE;
    b.camera.pos = v3(0, 3.2f, 7.5f);
    b.camera.rot = quat_look(v3(0, 0.6f, 0) - b.camera.pos);
    int floor = b.grid("floor", 10, 10, 1.0f, nullptr, checker, nullptr);
    b.object("floor", floor, v3(0, 0, 0));
    const Color c6[6] = {hex(0xE53935), hex(0x8E24AA), hex(0xFDD835), hex(0x3949AB), hex(0x43A047), hex(0xFB8C00)};
    int cube = b.box6("cube", v3(1, 1, 1), c6);
    b.object("c0", cube, v3(0, 0.5f, 0));
    b.object("c1", cube, v3(-2.2f, 0.8f, -1), quat_euler(0.6f, 0.4f, 0.3f), v3(1.2f, 1.2f, 1.2f));
    b.object("c2", cube, v3(2.3f, 0.5f, -0.5f), quat_euler(-0.4f, 0, 0), v3(1.6f, 1, 0.7f));
    b.object("c3", cube, v3(1.0f, 0.35f, 2.2f), quat_euler(0.9f, 0, 0), v3(0.7f, 0.7f, 0.7f));
    b.object("tall", cube, v3(-1.2f, 1.5f, -3.5f), quat_euler(0.3f, 0, 0), v3(0.8f, 3, 0.8f));
    int pyr = b.pyramid("pyr", 1.4f, 1.6f, hex(0xF4C430));
    b.object("pyr", pyr, v3(3.2f, 0, -3.2f), quat_euler(0.4f, 0, 0));
    int ball = b.ico("ball", 0.75f, 2, hex(0x26A69A));
    b.object("ball", ball, v3(-3.0f, 0.75f, 1.4f));
}

static float terrain_h(float x, float z, void *)
{
    float h = 2.2f * sinf(x * 0.13f) * cosf(z * 0.11f) + 1.1f * sinf(x * 0.31f + z * 0.27f) +
              0.5f * sinf(x * 0.71f - z * 0.53f + 2.0f);
    return h < -0.6f ? -0.6f : h;   // flat lakes
}
static Color terrain_c(float x, float z, float y, void *)
{
    uint32_t hsh = (uint32_t)((int)floorf(x * 3) * 73856093) ^ (uint32_t)((int)floorf(z * 3) * 19349663);
    int j = (int)((hsh >> 27) & 7) - 4;
    if (y <= -0.59f) return rgb(40, 110, 190);
    if (y < -0.2f) return rgb((uint8_t)(200 + j), (uint8_t)(185 + j), 120);
    if (y < 1.8f) return rgb((uint8_t)(70 + j * 2), (uint8_t)(150 + j * 3), (uint8_t)(55 + j));
    if (y < 2.8f) return rgb((uint8_t)(115 + j * 2), (uint8_t)(110 + j * 2), (uint8_t)(100 + j * 2));
    return rgb(240, 240, 245);
}

static void scene_terrain(SceneBuilder &b)
{
    b.env.sky = 0xA8CBEA;
    b.env.fog = true;
    b.env.fog_start = 12;
    b.env.fog_end = 46;
    b.camera.pos = v3(0, 5.5f, 24);
    b.camera.rot = quat_euler(0.15f, -0.2f, 0);
    b.camera.far_z = 50;
    int g = b.grid("terrain", 32, 32, 1.6f, terrain_h, terrain_c, nullptr);
    b.object("terrain", g, v3(0, 0, 0));
}

// camera at the end of a corridor whose floor, walls and some boxes pass through / behind the near plane
static void scene_near(SceneBuilder &b)
{
    b.env.sky = 0x202838;
    b.env.ambient = 0x404040;
    b.env.fog = true;
    b.env.fog_start = 4;
    b.env.fog_end = 26;
    b.camera.pos = v3(0, 1.0f, 0);
    b.camera.rot = quat_euler(0.35f, -0.12f, 0.05f);
    b.camera.near_z = 0.25f;
    b.camera.far_z = 30;
    int floor = b.grid("floor", 6, 40, 1.0f, nullptr, checker, nullptr);
    b.object("floor", floor, v3(0, 0, -8));
    // walls: grids stood up (normal +X for the left wall, -X for the right one)
    int wall = b.grid("wall", 3, 40, 1.0f, nullptr, checker, nullptr);
    b.object("wallL", wall, v3(-3, 1.5f, -8), quat_axis_angle(v3(0, 0, 1), -1.5707963f));
    b.object("wallR", wall, v3(3, 1.5f, -8), quat_axis_angle(v3(0, 0, 1), 1.5707963f));
    const Color c6[6] = {hex(0xE53935), hex(0x8E24AA), hex(0xFDD835), hex(0x3949AB), hex(0x43A047), hex(0xFB8C00)};
    int cube = b.box6("cube", v3(1, 1, 1), c6);
    b.object("cut", cube, v3(-0.75f, 0.9f, -0.1f), quat_euler(0.5f, 0.2f, 0), v3(1.2f, 1.2f, 1.2f));   // crosses near
    b.object("behind", cube, v3(0.3f, 1.0f, 1.5f));                                                        // behind the camera
    b.object("far1", cube, v3(1.6f, 0.5f, -6), quat_euler(0.3f, 0, 0));
    b.object("far2", cube, v3(-1.8f, 0.6f, -12), quat_euler(-0.7f, 0, 0));
    int pillar = b.cylinder("pillar", 0.3f, 3, 10, hex(0xB0BEC5), hex(0x90A4AE));
    for (int i = 0; i < 6; ++i) b.object("pillar", pillar, v3(i & 1 ? 2.2f : -2.2f, 0, -3.0f - i * 4.0f));
}

static void scene_intersect(SceneBuilder &b)
{
    b.env.fog = false;
    b.env.sky = 0xDDE6EE;
    b.camera.pos = v3(0.5f, 2.6f, 5.2f);
    b.camera.rot = quat_look(v3(0, 0.6f, 0) - b.camera.pos);
    int floor = b.grid("floor", 8, 8, 1.0f, nullptr, checker, nullptr);
    b.object("floor", floor, v3(0, 0, 0));
    int red = b.box("red", v3(1.4f, 1.4f, 1.4f), hex(0xE53935));
    int blue = b.box("blue", v3(1.4f, 1.4f, 1.4f), hex(0x1E88E5));
    b.object("a", red, v3(-1.0f, 0.7f, 0), quat_euler(0.3f, 0, 0));
    b.object("b", blue, v3(-0.4f, 1.0f, 0.3f), quat_euler(0.9f, 0.5f, 0.2f));
    // two crossing quads (an X), two-sided
    int q = b.add_mesh("quad");
    b.vert(q, v3(-0.8f, 0, 0));
    b.vert(q, v3(0.8f, 0, 0));
    b.vert(q, v3(0.8f, 1.6f, 0));
    b.vert(q, v3(-0.8f, 1.6f, 0));
    b.quad(q, 0, 1, 2, 3, hex(0xFFB300));
    b.object("x1", q, v3(1.6f, 0, 0), quat_euler(0.785f, 0, 0), v3(1, 1, 1), OBJ_TWO_SIDED);
    int q2 = b.add_mesh("quad2");
    b.vert(q2, v3(-0.8f, 0, 0));
    b.vert(q2, v3(0.8f, 0, 0));
    b.vert(q2, v3(0.8f, 1.6f, 0));
    b.vert(q2, v3(-0.8f, 1.6f, 0));
    b.quad(q2, 0, 1, 2, 3, hex(0x8E24AA));
    b.object("x2", q2, v3(1.6f, 0, 0), quat_euler(-0.785f, 0, 0), v3(1, 1, 1), OBJ_TWO_SIDED);
    // a pyramid stabbing through a tilted slab, a ball sunk into the floor
    int pyr = b.pyramid("pyr", 1.2f, 2.2f, hex(0x43A047));
    b.object("pyr", pyr, v3(0.6f, -0.3f, -1.8f));
    int slab = b.box("slab", v3(2.0f, 0.08f, 1.6f), hex(0xF5F5F5));
    b.object("slab", slab, v3(0.6f, 0.9f, -1.8f), quat_euler(0, 0.25f, 0.2f));
    int ball = b.ico("ball", 0.8f, 2, hex(0x00ACC1));
    b.object("ball", ball, v3(-2.4f, 0.2f, -1.2f));
}

// huge triangles: ground 4 km wide, a long wall far off both screen sides, all crossing near / guard band
static void scene_guard(SceneBuilder &b)
{
    b.env.sky = 0xF2B8A0;
    b.env.fog = true;
    b.env.fog_start = 5;
    b.env.fog_end = 60;
    b.camera.pos = v3(0, 0.6f, 0);
    b.camera.rot = quat_euler(0.3f, -0.05f, 0);
    b.camera.near_z = 0.1f;
    b.camera.far_z = 80;
    int g = b.add_mesh("ground");
    b.vert(g, v3(-2000, 0, -2000));
    b.vert(g, v3(-2000, 0, 2000));
    b.vert(g, v3(2000, 0, 2000));
    b.vert(g, v3(2000, 0, -2000));
    b.tri(g, 0, 1, 2, hex(0x5D8A3A));
    b.tri(g, 0, 2, 3, hex(0x4E7A30));
    b.object("ground", g, v3(0, 0, 0));
    int w = b.add_mesh("wall");
    b.vert(w, v3(-500, 0, 0));
    b.vert(w, v3(500, 0, 0));
    b.vert(w, v3(500, 2, 0));
    b.vert(w, v3(-500, 2, 0));
    b.quad(w, 0, 1, 2, 3, hex(0xB0503A));
    b.object("wall", w, v3(0, 0, -9), quat_euler(0.2f, 0, 0));
    // one long sliver triangle from behind the camera to far away
    int s = b.add_mesh("sliver");
    b.vert(s, v3(0, 0.01f, 5));
    b.vert(s, v3(0.4f, 0.01f, -60));
    b.vert(s, v3(-0.4f, 0.01f, -60));
    b.tri(s, 0, 1, 2, hex(0xFFFFFF));
    b.object("road", s, v3(-1.5f, 0, 0));
    int cube = b.box("cube", v3(1, 1, 1), hex(0x3949AB));
    b.object("cube", cube, v3(2.0f, 0.5f, -4));
}

static void scene_flags(SceneBuilder &b)
{
    b.env.sky = 0x303848;
    b.env.fog = true;
    b.env.fog_start = 4;
    b.env.fog_end = 16;
    b.camera.pos = v3(0, 2.0f, 6.0f);
    b.camera.rot = quat_look(v3(0, 0.8f, -1) - b.camera.pos);
    int floor = b.grid("floor", 12, 12, 1.0f, nullptr, checker, nullptr);
    b.object("floor", floor, v3(0, 0, -2));
    // an "L" (not mirror symmetric): normal and mirrored (scale.x = -1)
    const Color c6[6] = {hex(0xE53935), hex(0x8E24AA), hex(0xFDD835), hex(0x3949AB), hex(0x43A047), hex(0xFB8C00)};
    int box = b.box6("box", v3(1, 1, 1), c6);
    b.object("L1a", box, v3(-2.2f, 0.5f, 0), Quat{}, v3(0.6f, 1.0f, 0.6f));
    b.object("L1b", box, v3(-1.8f, 0.2f, 0), Quat{}, v3(0.6f, 0.4f, 0.6f));
    b.object("L2a", box, v3(-0.6f, 0.5f, 0), Quat{}, v3(-0.6f, 1.0f, 0.6f));   // mirrored: must look the same lit
    b.object("L2b", box, v3(-1.0f, 0.2f, 0), Quat{}, v3(-0.6f, 0.4f, 0.6f));
    // a one-sided and a two-sided plane, both seen from the back
    int q = b.add_mesh("quad");
    b.vert(q, v3(-0.5f, 0, 0));
    b.vert(q, v3(0.5f, 0, 0));
    b.vert(q, v3(0.5f, 1.2f, 0));
    b.vert(q, v3(-0.5f, 1.2f, 0));
    b.quad(q, 0, 1, 2, 3, hex(0xFFB300));
    b.object("onesided", q, v3(0.6f, 0, 0.3f), quat_euler(3.14159f, 0, 0));   // invisible (back face)
    b.object("twosided", q, v3(1.8f, 0, 0.3f), quat_euler(3.14159f, 0, 0), v3(1, 1, 1), OBJ_TWO_SIDED);
    int ball = b.ico("ball", 0.5f, 1, hex(0xFFFFFF));
    b.object("unlit", ball, v3(3.0f, 0.5f, 0), Quat{}, v3(1, 1, 1), OBJ_UNLIT);
    b.object("hidden", ball, v3(0, 2.5f, 0), Quat{}, v3(1, 1, 1), OBJ_HIDDEN);
    b.object("fogged", ball, v3(-2.0f, 0.5f, -9));
    b.object("nofog", ball, v3(2.0f, 0.5f, -9), Quat{}, v3(1, 1, 1), OBJ_NO_FOG);
    b.object("marker", -1, v3(0, 0, 0));
    b.tag("test");
}

// ---------------------------------------------------------------------------------------------
// render helpers
// ---------------------------------------------------------------------------------------------
static bool load_built(const SceneBuilder &b, const char *name, Scene &s)
{
    std::string path = g_out + "/g3d_" + name + ".j3d";
    CHECK(b.validate() == nullptr, "%s: builder: %s", name, b.validate());
    std::vector<uint8_t> bytes = b.write();
    CHECK(!bytes.empty(), "%s: write failed", name);
    CHECK(b.save(path.c_str()), "%s: save failed", name);
    const char *e = s.load_file(path.c_str());
    CHECK(e == nullptr, "%s: load_file: %s", name, e);
    Scene s2;   // memory path must agree
    e = s2.load_memory(bytes.data(), bytes.size());
    CHECK(e == nullptr, "%s: load_memory: %s", name, e);
    if (!s.loaded() || !s2.loaded()) return false;
    CHECK(s.mesh_count() == (int)b.meshes.size() && s.object_count() == (int)b.objects.size(), "%s: counts", name);
    for (int i = 0; i < s.mesh_count(); ++i) {
        CHECK(s.mesh(i).nv == b.meshes[i].v.size() && s.mesh(i).nt == b.meshes[i].t.size(), "%s: mesh %d", name, i);
        CHECK(!memcmp(s.mesh(i).v, b.meshes[i].v.data(), b.meshes[i].v.size() * 12), "%s: mesh %d verts", name, i);
        CHECK(!memcmp(s.mesh(i).t, b.meshes[i].t.data(), b.meshes[i].t.size() * 8), "%s: mesh %d tris", name, i);
    }
    for (int i = 0; i < s.object_count(); ++i)
        CHECK(b.objects[i].name == s.object_name(i), "%s: object %d name", name, i);
    return true;
}

struct Timing {
    double avg_us, geo_us, ras_us;
};

static Timing time_render(Renderer &r, const Scene &s, Canvas &cv, int n)
{
    double geo = 0, ras = 0;
    uint32_t t0 = now_us();
    for (int i = 0; i < n; ++i) {
        r.render(s, cv);
        geo += r.stats().us_geometry;
        ras += r.stats().us_raster;
    }
    uint32_t t1 = now_us();
    return Timing{(double)(t1 - t0) / n, geo / n, ras / n};
}

static void run_scene(const char *name, void (*fn)(SceneBuilder &), int max_tris = 0)
{
    SceneBuilder b;
    fn(b);
    Scene s;
    if (!load_built(b, name, s)) return;
    RenderConfig cfg;
    cfg.clock_us = now_us;
    cfg.max_tris = max_tris;
    Renderer r;
    const char *e = r.init(s, cfg);
    CHECK(e == nullptr, "%s: renderer init: %s", name, e);
    if (e) return;
    Canvas cv(g_fb, W, H);
    r.render(s, cv);
    std::string shot = std::string("g3d_") + name;
    saveShot(cv, shot.c_str());
    const RenderStats st = r.stats();
    Timing t = time_render(r, s, cv, 300);
    printf("%-10s tris_in=%4u drawn=%4u back=%4u clip=%3u drop=%u px=%5u setups=%4u | scene %5zu B, renderer %5zu B | "
           "PC %6.1f us/frame (geo %5.1f, raster %5.1f)\n",
           name, st.tris_in, st.tris_drawn, st.tris_backface, st.tris_clipped, st.tris_dropped, st.pixels,
           st.band_setups, s.memory_bytes(), r.memory_bytes(), t.avg_us, t.geo_us, t.ras_us);
    CHECK(st.tris_dropped == 0, "%s: dropped triangles", name);
}

// band height / triangle cap vs time and memory on the bench scene (PC time is only a hint for the device)
static void band_sweep()
{
    SceneBuilder b;
    build_bench_scene(b);
    Scene s;
    std::vector<uint8_t> bytes = b.write();
    if (s.load_memory(bytes.data(), bytes.size())) return;
    Canvas cv(g_fb, W, H);
    printf("bench600: %d verts in objects, %u tris in objects, largest mesh %d verts, .j3d %zu B\n",
           (int)s.total_object_verts(), s.total_object_tris(), s.max_mesh_verts(), bytes.size());
    for (int bh : {14, 19, 27, 34, 45, 68, 135}) {
        for (int cap : {0, 800}) {
            RenderConfig cfg;
            cfg.band_h = bh;
            cfg.max_tris = cap;
            Renderer r;
            if (r.init(s, cfg)) continue;
            r.render(s, cv);
            uint32_t drop = r.stats().tris_dropped, setups = r.stats().band_setups;
            Timing t = time_render(r, s, cv, 400);
            printf("  band_h %3d max_tris %4s: renderer %5zu B (depth band %5d B) setups %4u dropped %u  PC %5.1f us\n", bh,
                   cap ? "800" : "auto", r.memory_bytes(), 240 * bh * 2, setups, drop, t.avg_us);
        }
    }
}

// Phase 6 task C: per-band output. Bands rendered into a small ping-pong buffer through a BandTarget must give the
// exact pixels of a normal render (also inside a viewport), and an object tint must change only that object.
struct PingPong : BandTarget {
    uint16_t buf[2][240 * 14];
    int n = 0, calls = 0, last_y1 = -1, order_bad = 0;
    uint16_t *dst = nullptr;   // the band is copied here (a whole frame) in band_end
    int cur_y0 = 0;
    uint16_t *band_begin(int y0, int y1, int *stride) override
    {
        if (y0 != (last_y1 < 0 ? y0 : last_y1)) ++order_bad;
        if (y1 - y0 > 14) ++order_bad;
        cur_y0 = y0;
        *stride = 240;
        return buf[n & 1];
    }
    void band_end(int y0, int y1) override
    {
        memcpy(dst + (size_t)y0 * 240, buf[n & 1], (size_t)(y1 - y0) * 240 * 2);
        ++n;
        ++calls;
        last_y1 = y1;
    }
};
static void band_target_test()
{
    SceneBuilder b;
    build_bench_scene(b);
    Scene s;
    std::vector<uint8_t> bytes = b.write();
    CHECK(s.load_memory(bytes.data(), bytes.size()) == nullptr, "bandtarget load");
    RenderConfig cfg;
    cfg.band_h = 14;
    cfg.max_tris = 800;
    Renderer r;
    CHECK(r.init(s, cfg) == nullptr, "bandtarget init");
    static uint16_t ref[W * H], got[W * H];
    Canvas cref(ref, W, H), cgot(got, W, H);
    static PingPong pp;
    for (int vpi = 0; vpi < 2; ++vpi) {
        Rect vp = vpi ? Rect{30, 22, 180, 96} : Rect{0, 0, (int16_t)W, (int16_t)H};
        memset(ref, 0x5A, sizeof ref);
        memset(got, 0x5A, sizeof got);
        r.render(s, cref, vp);
        pp.dst = got;
        pp.n = pp.calls = pp.order_bad = 0;
        pp.last_y1 = -1;
        r.render(s, cgot, vp, &pp);
        CHECK(pp.calls == (vp.h + 13) / 14, "bandtarget: %d bands for h %d", pp.calls, vp.h);
        CHECK(pp.order_bad == 0, "bandtarget: bands out of order / too tall");
        CHECK(cgot.takeDirty().empty(), "bandtarget: canvas marked dirty");
        int diff = 0;
        for (int y = vp.y; y < vp.y + vp.h; ++y)
            for (int x = vp.x; x < vp.x + vp.w; ++x) diff += ref[y * W + x] != got[y * W + x];
        CHECK(diff == 0, "bandtarget: %d pixels differ from a canvas render (viewport %d)", diff, vpi);
    }
    // tint: white = unchanged, red tint on one object changes some pixels and keeps the others
    memset(ref, 0, sizeof ref);
    r.render(s, cref);
    int obj = 1;   // a house
    s.object(obj).tint = 0xFFFF;
    memset(got, 0, sizeof got);
    r.render(s, cgot);
    CHECK(!memcmp(ref, got, sizeof ref), "tint 0xFFFF changed the image");
    s.object(obj).tint = rgb(255, 0, 0);
    r.render(s, cgot);
    int changed = 0;
    for (int i = 0; i < W * H; ++i) changed += ref[i] != got[i];
    CHECK(changed > 20, "tint red changed only %d pixels", changed);
    s.object(obj).tint = 0;
    printf("band target: %d bands, identical to a canvas render (full + viewport); tint ok (%d px)\n", pp.calls, changed);
}

// bench scene rendered inside a viewport surrounded by UI, to check the viewport clipping
static void run_viewport()
{
    SceneBuilder b;
    build_bench_scene(b);
    Scene s;
    if (!load_built(b, "viewport", s)) return;
    Renderer r;
    RenderConfig cfg;
    CHECK(r.init(s, cfg) == nullptr, "viewport init");
    Canvas cv(g_fb, W, H);
    cv.clear(hex(0x101018));
    Rect vp{30, 22, 180, 96};
    r.render(s, cv, vp);
    cv.rect(vp.x - 1, vp.y - 1, vp.w + 2, vp.h + 2, hex(0xFF6A13));
    cv.fillRect(0, 0, W, 14, hex(0x1A1A24));
    cv.fillRect(0, 128, W, 7, hex(0x1A1A24));
    float sx, sy;
    if (r.project(s.object(1).pos, &sx, &sy)) cv.fillCircle(sx, sy, 2.5f, hex(0xB6FF00));   // marker on house 1
    saveShot(cv, "g3d_viewport");
    // nothing outside the viewport (except our own frame) may have been touched by the 3D pass
    int bad = 0;
    for (int y = 15; y < 128; ++y)
        for (int x = 0; x < W; ++x) {
            bool in = x >= vp.x - 1 && x < vp.x + vp.w + 1 && y >= vp.y - 1 && y < vp.y + vp.h + 1;
            if (!in && cv.get(x, y) != hex(0x101018)) ++bad;
        }
    CHECK(bad == 0, "viewport: %d pixels drawn outside", bad);
}

// ---------------------------------------------------------------------------------------------
// coverage: every pixel of a closed jittered mesh must be hit exactly once
// ---------------------------------------------------------------------------------------------
static int coverage_mesh(SceneBuilder &b, std::mt19937 &rng, int n, float size)
{
    std::uniform_real_distribution<float> U(-0.2f, 0.2f);   // small enough that no triangle can fold over
    int m = b.add_mesh("sheet");
    float cell = size / n;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            float jx = (i > 0 && i < n) ? U(rng) * cell : 0, jy = (j > 0 && j < n) ? U(rng) * cell : 0;
            b.vert(m, v3(-size / 2 + i * cell + jx, -size / 2 + j * cell + jy, 0));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            int a = j * (n + 1) + i, c1 = a + 1, d = a + n + 1, c = d + 1;   // a bottom-left, CCW from +Z: a c1 c d
            if (rng() & 1) {
                b.tri(m, a, c1, c, 0x1111);
                b.tri(m, a, c, d, 0x2222);
            } else {
                b.tri(m, a, c1, d, 0x3333);
                b.tri(m, c1, c, d, 0x4444);
            }
        }
    // plus a 96-slice fan in the middle (slivers meeting at one vertex), slightly in front
    int f = b.add_mesh("fan");
    int ctr = b.vert(f, v3(0, 0, 0));
    for (int i = 0; i < 96; ++i) b.vert(f, v3(1.7f * cosf(i * 6.2831853f / 96), 1.7f * sinf(i * 6.2831853f / 96), 0));
    for (int i = 0; i < 96; ++i) b.tri(f, ctr, 1 + i, 1 + (i + 1) % 96, 0x5555);
    return m;
}

static void coverage_test()
{
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> U(0, 1);
    Canvas cv(g_fb, W, H);
    int frames = 0, holes = 0, doubles = 0, empty_frames = 0;
    bool saved = false;
    for (int it = 0; it < 400; ++it) {
        bool tilted = it % 2 == 1;
        SceneBuilder b;
        b.env.fog = false;
        // tilted: 1-unit cells seen from >= 1 unit up stay >= ~0.3 px tall; much flatter slivers (a fraction of a
        // 1/16 px step) can fold over each other after snapping (harmless with depth, but not "exactly once")
        int sheet = coverage_mesh(b, rng, tilted ? 40 : 18, tilted ? 40.f : 30.f);
        // the fan sits on its own object in front of the sheet (a separate layer: counted separately)
        b.object("sheet", sheet, v3(0, 0, 0));
        float roll = U(rng) * 6.2831853f;
        if (!tilted) {
            b.camera.pos = v3(U(rng) * 0.3f, U(rng) * 0.3f, 9.0f + U(rng));
            b.camera.rot = quat_euler(0, 0, roll);
        } else {
            // the sheet lies on the ground; the camera stands on it (near plane cuts it), looking at the horizon
            b.objects[0].rot = quat_axis_angle(v3(1, 0, 0), -1.5707963f);
            b.camera.pos = v3(U(rng) * 2 - 1, 1.0f + U(rng) * 2, U(rng) * 2 - 1);
            b.camera.rot = quat_euler(U(rng) * 6.28f, -0.2f - U(rng) * 0.6f, (U(rng) - 0.5f) * 0.6f);
            b.camera.near_z = 0.05f + U(rng) * 0.5f;
            b.camera.far_z = 200;
        }
        Scene s;
        std::vector<uint8_t> bytes = b.write();
        if (s.load_memory(bytes.data(), bytes.size())) {
            CHECK(false, "coverage scene load");
            return;
        }
        RenderConfig cfg;
        cfg.debug_count = true;
        cfg.max_tris = 8000;
        cfg.max_verts = 8000;
        Renderer r;
        CHECK(r.init(s, cfg) == nullptr, "coverage init");
        r.render(s, cv);
        CHECK(r.stats().tris_dropped == 0, "coverage dropped");
        ++frames;
        int ones = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                Color c = cv.get(x, y);
                if (c >= 2) ++doubles;
                if (c == 1) ++ones;
                if (!tilted && c == 0) ++holes;   // the flat sheet covers the whole screen
            }
        if (ones == 0) ++empty_frames;
        if (tilted) {   // a convex sheet: per column and per row the covered pixels must be one run
            for (int x = 0; x < W; ++x) {
                int first = -1, last = -1;
                for (int y = 0; y < H; ++y)
                    if (cv.get(x, y)) {
                        if (first < 0) first = y;
                        last = y;
                    }
                for (int y = first; y >= 0 && y <= last; ++y) holes += cv.get(x, y) == 0;
            }
            for (int y = 0; y < H; ++y) {
                int first = -1, last = -1;
                for (int x = 0; x < W; ++x)
                    if (cv.get(x, y)) {
                        if (first < 0) first = x;
                        last = x;
                    }
                for (int x = first; x >= 0 && x <= last; ++x) holes += cv.get(x, y) == 0;
            }
        }
        if (tilted && !saved && ones < W * H * 8 / 10) {   // a picture of one tilted frame: black = 0, grey = 1, red = 2+
            saved = true;
            static uint16_t vis[W * H];
            Canvas cv2(vis, W, H);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    Color c = cv.get(x, y);
                    cv2.pixel(x, y, c == 0 ? 0 : (c == 1 ? hex(0x707070) : hex(0xFF0000)));
                }
            saveShot(cv2, "g3d_coverage");
        }
    }
    // the fan mesh is a second layer only where it is drawn on top of the sheet: it is not in this scene
    printf("coverage: %d frames (half with the sheet cut by the near plane), holes=%d double_hits=%d empty=%d\n", frames,
           holes, doubles, empty_frames);
    CHECK(holes == 0 && doubles == 0, "coverage: holes=%d doubles=%d", holes, doubles);
    CHECK(empty_frames < frames / 10, "coverage: too many empty frames (%d)", empty_frames);
}

// fan only: the 96 slivers around one vertex must tile the disc exactly
static void fan_test()
{
    std::mt19937 rng(777);
    std::uniform_real_distribution<float> U(0, 1);
    Canvas cv(g_fb, W, H);
    int doubles = 0, holes = 0;
    for (int it = 0; it < 100; ++it) {
        SceneBuilder b;
        b.env.fog = false;
        coverage_mesh(b, rng, 2, 1.0f);
        b.object("fan", 1, v3(U(rng) * 0.2f, U(rng) * 0.2f, 0), quat_euler(0, 0, U(rng) * 6.28f));
        b.camera.pos = v3(0, 0, 4.0f + U(rng));
        Scene s;
        std::vector<uint8_t> bytes = b.write();
        if (s.load_memory(bytes.data(), bytes.size())) continue;
        RenderConfig cfg;
        cfg.debug_count = true;
        Renderer r;
        r.init(s, cfg);
        r.render(s, cv);
        for (int y = 0; y < H; ++y) {
            int first = -1, last = -1;
            for (int x = 0; x < W; ++x) {
                Color c = cv.get(x, y);
                if (c >= 2) ++doubles;
                if (c) {
                    if (first < 0) first = x;
                    last = x;
                }
            }
            for (int x = first; x >= 0 && x <= last; ++x) holes += cv.get(x, y) == 0;
        }
    }
    printf("fan: 100 frames of 96 slivers around one vertex, holes=%d double_hits=%d\n", holes, doubles);
    CHECK(holes == 0 && doubles == 0, "fan: holes=%d doubles=%d", holes, doubles);
}

// ---------------------------------------------------------------------------------------------
// loader fuzz
// ---------------------------------------------------------------------------------------------
static void fuzz(int iterations)
{
    std::vector<std::vector<uint8_t>> seeds;
    void (*fns[])(SceneBuilder &) = {scene_cubes, scene_flags, scene_guard, build_bench_scene};
    for (auto fn : fns) {
        SceneBuilder b;
        fn(b);
        seeds.push_back(b.write());
    }
    std::mt19937 rng(99);
    Canvas cv(g_fb, W, H);
    int trunc_ok = 0, crc_ok = 0, nocrc_loaded = 0, nocrc_failed = 0, tested = 0;
    // 1) every truncation fails
    for (auto &sd : seeds) {
        size_t step = sd.size() > 3000 ? sd.size() / 1500 : 1;
        for (size_t n = 0; n < sd.size(); n += step) {
            Scene s;
            std::vector<uint8_t> cut(sd.begin(), sd.begin() + n);
            if (!s.load_memory(cut.data(), cut.size())) ++trunc_ok;
            ++tested;
        }
    }
    // 2) random corruption with the CRC on: must always fail; 3) with the CRC off: parse whatever is left, render it
    for (int it = 0; it < iterations; ++it) {
        const std::vector<uint8_t> &sd = seeds[rng() % seeds.size()];
        std::vector<uint8_t> d = sd;
        int nflip = 1 + (int)(rng() % 8);
        for (int k = 0; k < nflip; ++k) {
            size_t at = rng() % d.size();
            switch (rng() % 4) {
            case 0: d[at] ^= (uint8_t)(1u << (rng() % 8)); break;
            case 1: d[at] = (uint8_t)rng(); break;
            case 2: d[at] = 0xFF; break;
            default: d[at] = 0; break;
            }
        }
        if (rng() % 8 == 0) d.resize(rng() % d.size());   // sometimes truncated as well
        if (d == sd) continue;
        Scene s;
        if (!s.load_memory(d.data(), d.size())) ++crc_ok;
        LoadOptions o;
        o.check_crc = false;
        o.extra_objects = (uint16_t)(rng() % 3);
        Scene s2;
        if (s2.load_memory(d.data(), d.size(), o)) {
            ++nocrc_failed;
            continue;
        }
        ++nocrc_loaded;
        Renderer r;
        if (r.init(s2) == nullptr) r.render(s2, cv);
    }
    printf("fuzz: %d truncations (accepted %d), %d corruptions: CRC on accepted %d | CRC off: %d loaded+rendered, %d "
           "rejected cleanly\n",
           tested, trunc_ok, iterations, crc_ok, nocrc_loaded, nocrc_failed);
    CHECK(trunc_ok == 0, "fuzz: a truncated file loaded");
    CHECK(crc_ok == 0, "fuzz: a corrupted file passed the CRC");
}

// silly runtime values must not crash or hang the renderer
static void robustness()
{
    SceneBuilder b;
    scene_cubes(b);
    Scene s;
    std::vector<uint8_t> bytes = b.write();
    LoadOptions lo;
    lo.extra_objects = 4;
    CHECK(s.load_memory(bytes.data(), bytes.size(), lo) == nullptr, "robust load");
    Renderer r;
    CHECK(r.init(s) == nullptr, "robust init");
    Canvas cv(g_fb, W, H);
    const float nan = nanf(""), inf = INFINITY;
    int a = s.spawn(1, v3(nan, 0, 0));
    int c = s.spawn(1, v3(0, 0, 0), Quat{nan, 0, 0, 0}, v3(inf, 1, 1));
    int d = s.spawn(1, v3(1e30f, -1e30f, 1e30f), Quat{}, v3(1e5f, 1e5f, 1e5f));
    int e = s.spawn(1, v3(0, 1, 6), Quat{}, v3(0, 0, 0));
    CHECK(a >= 0 && c >= 0 && d >= 0 && e >= 0, "spawn");
    CHECK(s.spawn(1, v3(0, 0, 0)) < 0, "spawn past capacity must fail");
    r.render(s, cv);
    s.object(d).pos = v3(0, 0, 0);   // 1e5 scale around the camera: everything clipped
    r.render(s, cv);
    Camera keep = s.camera;
    s.camera.pos = v3(nan, 0, 0);
    r.render(s, cv);
    s.camera = keep;
    s.camera.fov_y = nan;
    r.render(s, cv);
    s.camera = keep;
    s.camera.near_z = 0;
    s.camera.far_z = -1;
    r.render(s, cv);
    s.camera = keep;
    s.despawn(a);
    s.despawn(c);
    s.despawn(d);
    s.despawn(e);
    CHECK(s.object_count() == (int)b.objects.size(), "despawn trims free slots");
    CHECK(s.find_object("tall") == 5 && s.find_object("nope") == -1, "find_object");
    printf("robustness: NaN/inf/huge transforms, zero scale, broken camera: no crash\n");
}

static int cmd_info(const char *path)
{
    Scene s;
    const char *e = s.load_file(path);
    if (e) {
        printf("error: %s (offset %u)\n", e, s.error_offset());
        return 1;
    }
    printf("%s: %d meshes, %d objects, %d tags, %zu bytes in memory\n", path, s.mesh_count(), s.object_count(),
           s.tag_count(), s.memory_bytes());
    for (int i = 0; i < s.mesh_count(); ++i)
        printf("  mesh %d '%s': %u verts %u tris r=%.2f\n", i, s.name(s.mesh(i).name), s.mesh(i).nv, s.mesh(i).nt,
               s.mesh(i).radius);
    for (int i = 0; i < s.object_count(); ++i) {
        const Object &o = s.object(i);
        printf("  obj %d '%s' mesh %d pos %.2f %.2f %.2f flags %x tags %x\n", i, s.object_name(i),
               o.mesh == kNone ? -1 : o.mesh, o.pos.x, o.pos.y, o.pos.z, o.flags, o.tags);
    }
    return 0;
}

static int cmd_render(const char *path, const char *png)
{
    Scene s;
    const char *e = s.load_file(path);
    if (e) {
        printf("error: %s\n", e);
        return 1;
    }
    Renderer r;
    if ((e = r.init(s))) {
        printf("error: %s\n", e);
        return 1;
    }
    Canvas cv(g_fb, W, H);
    r.render(s, cv);
    savePng(cv, png, 1);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "info")) return cmd_info(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "render")) return cmd_render(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "fuzz")) {
        fuzz(atoi(argv[2]));
        return g_fail ? 1 : 0;
    }
    printf("sizeof: Mesh %zu, Object %zu, Tri %zu, Vec3 %zu (device: Mesh 32, Object 52)\n", sizeof(Mesh),
           sizeof(Object), sizeof(Tri), sizeof(Vec3));
    run_scene("cubes", scene_cubes);
    run_scene("terrain", scene_terrain, 2400);
    run_scene("bench600", build_bench_scene);
    run_scene("near", scene_near);
    run_scene("intersect", scene_intersect);
    run_scene("guard", scene_guard);
    run_scene("flags", scene_flags);
    run_viewport();
    band_sweep();
    band_target_test();
    coverage_test();
    fan_test();
    robustness();
    fuzz(20000);
    printf("%s\n", g_fail ? "SOME CHECKS FAILED" : "all 3D checks passed");
    return g_fail ? 1 : 0;
}
