// STUDIO game runtime: loading, the frame (input -> update(dt) -> render in bands with HUD / pause overlay), the pause
// menu, collisions, rays, saves and the statistics. See game_rt.h for the memory plan.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <initializer_list>
#include <new>

#include "game_port.h"
#include "game_rt.h"
#include "jx_assets.h"
#include "jx_core.h"
#include "jx_themes.h"
#include "lua.h"

namespace studio::game {
using namespace jx;
using namespace jx::g3d;

Runtime *g_rt = nullptr;

namespace {

constexpr float kDeg = 57.29577951f, kRad = 0.01745329252f;

size_t align16(size_t n) { return (n + 15) & ~(size_t)15; }
size_t align8(size_t n) { return (n + 7) & ~(size_t)7; }
uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

struct Header {
    uint32_t nmesh, nobj, nverts, ntris, nstr, ntag, file_bytes;
};

// The .j3d header (first 32 bytes) from memory or the card.
bool read_header(const Launch &l, Header &h, char *why, size_t cap)
{
    uint8_t b[32];
    if (l.scene_mem) {
        if (l.scene_len < 32) return snprintf(why, cap, "built-in scene is empty"), false;
        memcpy(b, l.scene_mem, 32);
    } else {
        char path[160];
        snprintf(path, sizeof path, "%s/%s", l.dir, l.scene);
        FILE *f = storage::open(path, "rb");
        if (!f) return snprintf(why, cap, "Scene file %s is missing", l.scene), false;
        size_t n = fread(b, 1, 32, f);
        fclose(f);
        if (n != 32) return snprintf(why, cap, "Scene file %s is too short", l.scene), false;
    }
    if (memcmp(b, "JX3D", 4) != 0 || rd16(b + 4) != 1) return snprintf(why, cap, "%s is not a Moth OS 3D scene (v1)", l.scene), false;
    h.file_bytes = rd32(b + 8);
    h.nmesh = rd16(b + 16);
    h.nobj = rd16(b + 18);
    h.nverts = rd32(b + 20);
    h.ntris = rd32(b + 24);
    h.nstr = rd16(b + 28);
    h.ntag = rd16(b + 30);
    return true;
}

uint32_t extra_slots(uint32_t nobj) { return nobj < (uint32_t)kMaxObjects ? (uint32_t)kMaxObjects - nobj : 0; }

// Same layout as jx_3d's loader (g3d_scene.cpp): exact scene block size.
size_t scene_block(const Header &h)
{
    size_t cap = h.nobj + extra_slots(h.nobj);
    size_t o_v = align8(h.nmesh * sizeof(Mesh)), o_obj = align8(o_v + h.nverts * sizeof(Vec3));
    size_t o_tri = align8(o_obj + cap * sizeof(Object)), o_tag = align8(o_tri + h.ntris * sizeof(Tri));
    size_t o_str = align8(o_tag + h.ntag * 2);
    return align8(o_str + h.nstr + 1);
}

// Renderer block (jx_3d Renderer::init) for our config; verts = vertex slots, maxnv = largest mesh.
size_t render_block(uint32_t verts, uint32_t tris, uint32_t maxnv)
{
    size_t o_sv = align8((size_t)kW * kBandH * 2), o_tr = align8(o_sv + (size_t)verts * 8);
    size_t o_sc = align8(o_tr + (size_t)tris * 8), o_cd = align8(o_sc + (size_t)maxnv * sizeof(Vec3));
    return o_cd + (size_t)maxnv * 2;
}
// Renderer slots from what the scene holds when it loads, + room for objects the script spawns. A frame that needs
// more drops the farthest objects / triangles (counted in `game stat`: dropped=tris/objects).
uint32_t vert_slots(uint32_t object_verts) { return object_verts + object_verts / 8 + 128; }
uint32_t tri_slots(uint32_t object_tris)
{
    uint32_t t = object_tris + object_tris / 8 + 128;   // near-plane clipping can split a triangle in two
    return t < (uint32_t)kMaxDrawTris ? t : (uint32_t)kMaxDrawTris;
}

// Luau budget from the free heap: keep kHeapReserve, and allow ~20 % for heap block headers / alignment (the budget
// counts the bytes Luau asks for; the many small Luau blocks cost more than that in the heap).
size_t budget_for(size_t heap_free, size_t also_taken)
{
    size_t take = kHeapReserve + also_taken;
    size_t avail = heap_free > take ? heap_free - take : 0;
    size_t b = avail / 8 * 7;  // Luau counts what it asks for; the heap adds ~2-3% (measured: Glowmaze 55.3 KB -> 56.3 KB)
    return b > kMaxBudget ? kMaxBudget : b;
}

size_t script_size(const Launch &l)
{
    if (l.script_mem) return l.script_len;
    char path[160];
    snprintf(path, sizeof path, "%s/%s", l.dir, l.script);
    long n = storage::file_size(path);
    return n > 0 ? (size_t)n : 0;
}

void quat_to_euler(Quat q, float &yaw, float &pitch, float &roll)
{
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float m00 = 1 - 2 * (y * y + z * z), m02 = 2 * (x * z + w * y), m10 = 2 * (x * y + w * z);
    float m11 = 1 - 2 * (x * x + z * z), m12 = 2 * (y * z - w * x), m20 = 2 * (x * z - w * y);
    float m22 = 1 - 2 * (x * x + y * y);
    float s = -m12;
    if (s > 0.99999f || s < -0.99999f) {
        pitch = s > 0 ? 1.5707963f : -1.5707963f;
        yaw = atan2f(-m20, m00);
        roll = 0;
    } else {
        pitch = asinf(s);
        yaw = atan2f(m02, m22);
        roll = atan2f(m10, m11);
    }
}

const Font &hud_font(int size)
{
    return size <= 1 ? fonts::studio_12 : size >= 3 ? fonts::studio_b22 : fonts::studio_b16;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Arena
void Arena::init(uint8_t *base, size_t cap)
{
    base_ = base;
    cap_ = cap;
    lo_ = last_ = heap_ = 0;
    hi_ = cap;
}

void *Arena::alloc(size_t n)
{
    size_t at = align16(lo_);
    n = align16(n);
    if (at + n > hi_) return nullptr;
    last_ = at;
    lo_ = at + n;
    return base_ + at;
}

void *Arena::alloc_any(size_t n)
{
    void *p = alloc(n);
    if (p) return p;
    p = malloc(n);
    if (p) heap_ += n;
    return p;
}

// Arena blocks live until the arena is reset by its owner (end of the game); heap blocks go back at once.
void Arena::release(void *p)
{
    if (p && !owns(p)) free(p);
}

void *Arena::temp(size_t n)
{
    n = align16(n);
    if (n > hi_ || hi_ - n < align16(lo_)) return nullptr;
    hi_ -= n;
    return base_ + hi_;
}

// ---------------------------------------------------------------------------------------------------------------
// preflight
bool preflight(const Launch &l, size_t heap_free, Plan &p)
{
    p = Plan{};
    Header h;
    if (!read_header(l, h, p.why, sizeof p.why)) return false;
    p.scene_bytes = scene_block(h);
    // The renderer is sized from the objects' vertices/triangles, known only after loading (objects share meshes):
    // here a lower estimate (each mesh used once). load() has the exact figures and makes the final decision.
    p.render_bytes = render_block(vert_slots(h.nverts), tri_slots(h.ntris), h.nverts > 300 ? 300 : h.nverts);
    size_t cap = h.nobj + extra_slots(h.nobj);
    p.tables_bytes = align16(cap * sizeof(Runtime::ObjX)) + align16(h.nmesh * sizeof(Runtime::Box));
    p.runtime_bytes = align16(sizeof(Runtime));
    p.bands_bytes = 2 * kBandBytes;
#if defined(ESP_PLATFORM)
    p.stack_bytes = kTaskStack;
#else
    p.stack_bytes = kTaskStack;   // the simulator keeps the device layout so the numbers match
#endif
    size_t fixed = p.stack_bytes + p.runtime_bytes + p.bands_bytes;
    size_t need = fixed + align16(p.scene_bytes) + p.tables_bytes + align16(p.render_bytes);
    p.arena_need = need;
    // blocks go in order (scene, tables, renderer): whatever does not fit falls back to the heap
    size_t used = fixed;
    for (size_t b : {align16(p.scene_bytes), p.tables_bytes, align16(p.render_bytes)}) {
        if (used + b <= kArenaBytes) used += b;
        else p.overflow += b;
    }
    // the bytecode file is read into the arena's free top, or into the heap while it loads
    size_t code = script_size(l);
    if (!l.script_mem && code == 0) return snprintf(p.why, sizeof p.why, "Script %s is missing", l.script), false;
    size_t code_heap = (!l.script_mem && used + align16(code + 16) > kArenaBytes) ? code + 16 : 0;
    p.heap_free = heap_free;
    size_t take = kHeapReserve + p.overflow + code_heap;
    p.budget = budget_for(heap_free, p.overflow + code_heap);
    if (p.budget < kMinBudget) {
        snprintf(p.why, sizeof p.why, "Not enough memory: the game needs %u KB, %u KB are free",
                 (unsigned)((take + kMinBudget * 8 / 7 + 1023) / 1024), (unsigned)(heap_free / 1024));
        return false;
    }
    p.ok = true;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// load / unload
static void print_cb(void *ud, const char *s, size_t n)
{
    Runtime *rt = (Runtime *)ud;
    snprintf(rt->print_, sizeof rt->print_, "%.*s", (int)n, s);
    port_print(s, n);
}

const Runtime::Sprite *Runtime::sprite(int i) const
{
    if (i < 0 || i >= nspr_) return nullptr;
    return (const Sprite *)(spr_data_ + 8) + i;
}

// Reads and checks a .jsp sheet into the arena. Every entry must lie inside the file, so drawing never checks again.
bool Runtime::load_sprites(const Launch &l, Arena &arena, char *why, size_t cap)
{
    char path[160];
    snprintf(path, sizeof path, "%s/%s", l.dir, l.sprites);
    FILE *f = storage::open(path, "rb");
    if (!f) return snprintf(why, cap, "Sprite file %s is missing", l.sprites), false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 8 || (size_t)n > kMaxSpriteBytes) {
        fclose(f);
        return snprintf(why, cap, "%s: %ld bytes (the limit is %u KB)", l.sprites, n, (unsigned)(kMaxSpriteBytes / 1024)), false;
    }
    uint8_t *b = (uint8_t *)arena.alloc((size_t)n);
    if (!b) {
        fclose(f);
        return snprintf(why, cap, "Sprites need %ld KB, %u KB are left for them", (n + 1023) / 1024,
                        (unsigned)((arena.cap() - arena.used()) / 1024)), false;
    }
    bool ok = fread(b, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    spr_data_ = b;   // released by unload() whatever happens next
    if (!ok || memcmp(b, "JSP1", 4) != 0) return snprintf(why, cap, "%s is not a sprite sheet", l.sprites), false;
    int cnt = b[4] | b[5] << 8;
    if (cnt > kMaxSprites || 8 + (size_t)cnt * sizeof(Sprite) > (size_t)n)
        return snprintf(why, cap, "%s: bad sprite count", l.sprites), false;
    const Sprite *s = (const Sprite *)(b + 8);
    for (int i = 0; i < cnt; ++i)
        if (s[i].w == 0 || s[i].h == 0 || s[i].w > kW * 2 || s[i].h > kH * 2 || s[i].off & 1 ||
            (size_t)s[i].off + (size_t)s[i].w * s[i].h * 2 > (size_t)n)
            return snprintf(why, cap, "%s: sprite %d is damaged", l.sprites, i), false;
    spr_len_ = (size_t)n;
    nspr_ = cnt;
    return true;
}

bool Runtime::load(const Launch &l, Arena &arena, size_t heap_free_now)
{
    launch_ = l;
    arena_ = &arena;
    heap_entry_ = heap_min_ = heap_free_now;
    st_ = Status::LoadError;
    g_rt = this;
    Header h;
    if (!read_header(l, h, msg_, sizeof msg_)) return false;

    // 1. scene (arena)
    LoadOptions lo;
    lo.extra_objects = (uint16_t)extra_slots(h.nobj);
    lo.alloc = arena.g3d();
    const char *e;
    if (l.scene_mem) {
        e = scene_.load_memory(l.scene_mem, l.scene_len, lo);
    } else {
        char path[160];
        snprintf(path, sizeof path, "%s/%s", l.dir, l.scene);
        FILE *f = storage::open(path, "rb");
        e = f ? scene_.load_stream(f, lo) : "cannot open the file";
        if (f) fclose(f);
    }
    if (e) {
        snprintf(msg_, sizeof msg_, "Scene %s: %s", l.scene[0] ? l.scene : "(built-in)", e);
        return false;
    }

    // 2. per-object / per-mesh tables
    int cap = scene_.object_capacity();
    ox_ = (ObjX *)arena.alloc_any(sizeof(ObjX) * (size_t)cap);
    mbox_ = (Box *)arena.alloc_any(sizeof(Box) * (size_t)(scene_.mesh_count() ? scene_.mesh_count() : 1));
    if (!ox_ || !mbox_) {
        snprintf(msg_, sizeof msg_, "Not enough memory for the object tables");
        return false;
    }
    for (int i = 0; i < cap; ++i) {
        ox_[i].gen = 1;
        float y, p, r;
        quat_to_euler(scene_.object(i).rot, y, p, r);
        ox_[i].e[0] = p * kDeg;
        ox_[i].e[1] = y * kDeg;
        ox_[i].e[2] = r * kDeg;
    }
    for (int m = 0; m < scene_.mesh_count(); ++m) {
        const Mesh &M = scene_.mesh(m);
        Vec3 lo3 = M.v[0], hi3 = M.v[0];
        for (int i = 1; i < M.nv; ++i) {
            lo3 = Vec3{fminf(lo3.x, M.v[i].x), fminf(lo3.y, M.v[i].y), fminf(lo3.z, M.v[i].z)};
            hi3 = Vec3{fmaxf(hi3.x, M.v[i].x), fmaxf(hi3.y, M.v[i].y), fmaxf(hi3.z, M.v[i].z)};
        }
        mbox_[m] = Box{lo3, hi3};
    }
    {
        float y, p, r;
        quat_to_euler(scene_.camera.rot, y, p, r);
        cam_yaw_ = y * kDeg;
        cam_pitch_ = p * kDeg;
    }

    // 3. renderer (arena)
    RenderConfig rc;
    rc.band_h = kBandH;
    rc.max_tris = (int)tri_slots(scene_.total_object_tris());
    rc.max_verts = (int)vert_slots(scene_.total_object_verts());
    rc.clock_us = [] { return (uint32_t)jx::luau::now_us(); };
    rc.alloc = arena.g3d();
    if ((e = rend_.init(scene_, rc))) {
        snprintf(msg_, sizeof msg_, "Renderer: %s", e);
        return false;
    }

    // 3b. sprite sheet (arena only: it must not eat the script's heap)
    if (l.sprites[0] && !load_sprites(l, arena, msg_, sizeof msg_)) return false;
    if (l.imu) {
        if (!port_imu_start()) {
            snprintf(msg_, sizeof msg_, "This game needs the motion sensor, and it did not start");
            return false;
        }
        imu_on_ = true;
    }

    // 4. Luau, its budget from what is free now (the bytecode copy below is freed right after loading)
    size_t fr = port_heap_free();
    budget_ = budget_for(fr, 0);
    if (budget_ < kMinBudget) {
        snprintf(msg_, sizeof msg_, "Not enough memory: %u KB are free with the game loaded, the script needs %u KB",
                 (unsigned)(fr / 1024), (unsigned)((kHeapReserve + kMinBudget * 8 / 7 + 1023) / 1024));
        return false;
    }
    jx::luau::Config cfg;
    cfg.budget = budget_;
    cfg.libs = kLuauLibs | (l.coroutines ? (uint32_t)jx::luau::LIB_COROUTINE : 0u);
    cfg.print = print_cb;
    cfg.print_ud = this;
    cfg.open_extra = bind_open;
    cfg.open_ud = this;
    cfg.limits.time_ms = kStartMs;
    if (!vm_.open(cfg)) {
        snprintf(msg_, sizeof msg_, "Luau: %s", vm_.last().message);
        return false;
    }
    save_load();
    loaded_ = true;

    // 5. bytecode: into the arena's free top while it loads, else the heap
    const uint8_t *code = l.script_mem;
    size_t ncode = l.script_len;
    uint8_t *heap_code = nullptr;
    if (!code) {
        char path[160];
        snprintf(path, sizeof path, "%s/%s", l.dir, l.script);
        FILE *f = storage::open(path, "rb");
        if (!f) {
            snprintf(msg_, sizeof msg_, "Script %s is missing", l.script);
            return false;
        }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n <= 0 || n > 64 * 1024) {
            fclose(f);
            snprintf(msg_, sizeof msg_, "Script %s: bad size (%ld bytes)", l.script, n);
            return false;
        }
        uint8_t *buf = (uint8_t *)arena.temp((size_t)n + 16);
        if (!buf) buf = heap_code = (uint8_t *)malloc((size_t)n + 16);
        if (!buf) {
            fclose(f);
            snprintf(msg_, sizeof msg_, "Not enough memory to read %s (%ld bytes)", l.script, n);
            return false;
        }
        size_t got = fread(buf, 1, (size_t)n, f);
        fclose(f);
        memset(buf + n, 0, 16);   // the Luau loader trusts its input: a short file reads zeros
        if (got != (size_t)n) {
            free(heap_code);
            arena.temp_release();
            snprintf(msg_, sizeof msg_, "Script %s: read error", l.script);
            return false;
        }
        code = buf;
        ncode = (size_t)n;
    }
    char chunk[64];
    snprintf(chunk, sizeof chunk, "=%s", l.script[0] ? l.script : "main.luac");
    size_t cl = strlen(chunk);
    if (cl > 5 && !strcmp(chunk + cl - 5, ".luac")) chunk[cl - 1] = 'u';   // errors read "main.luau:12: ..."
    // luau_load + run instead of Vm::load_buffer: the loader must run with g_bind_loading set (see mt_index)
    lua_State *T = vm_.script();
    g_bind_loading = true;
    int ls = luau_load(T, chunk, (const char *)code, ncode, 0);
    g_bind_loading = false;
    free(heap_code);
    arena.temp_release();
    if (ls != 0) {
        const char *m = lua_tostring(T, -1);
        snprintf(msg_, sizeof msg_, "%s: %s", l.script, m ? m : "not valid bytecode (recompile with luau-compile)");
        lua_pop(T, 1);
        st_ = Status::LoadError;
        return false;
    }
    call_ = "The script";
    jx::luau::Result r = vm_.pcall(0, 0);
    if (!r.ok()) {
        set_error(nullptr, r);
        return false;
    }
    st_ = Status::Running;
    lua_getglobal(T, "start");
    bool has_start = lua_isfunction(T, -1);
    lua_pop(T, 1);
    if (has_start) {
        call_ = "start()";
        r = vm_.call_global("start", 0, 0);
        if (!r.ok()) {
            set_error(nullptr, r);
            return false;
        }
    }
    vm_.limits.time_ms = kUpdateMs;
    call_ = "update()";
    vm_.gc();   // what loading and start() left behind: the first frame starts from the live data only
    heap_loaded_ = port_heap_free();
    note_heap(heap_loaded_);
    win_t0_ = (uint32_t)jx::luau::now_us();
    dirty_ = true;
    return true;
}

void Runtime::unload()
{
    if (loaded_ && save_dirty_) save_flush();
    loaded_ = false;
    if (imu_on_) port_imu_stop();
    imu_on_ = false;
    vm_.close();
    rend_.release();
    scene_.clear();
    if (ox_ && arena_) arena_->release(ox_);
    if (mbox_ && arena_) arena_->release(mbox_);
    if (spr_data_ && arena_) arena_->release((void *)spr_data_);
    ox_ = nullptr;
    mbox_ = nullptr;
    spr_data_ = nullptr;
    spr_len_ = 0;
    nspr_ = 0;
    if (g_rt == this) g_rt = nullptr;
}

void Runtime::set_error(const char *prefix, const jx::luau::Result &r)
{
    using jx::luau::Result;
    st_ = Status::Error;
    if (r.status == Result::Timeout)
        snprintf(msg_, sizeof msg_, "%s did not return within %u ms: an endless loop?", call_,
                 (unsigned)vm_.limits.time_ms);
    else if (r.status == Result::Memory)
        snprintf(msg_, sizeof msg_, "Out of script memory (%u KB for this game)\n%s", (unsigned)(budget_ / 1024), r.message);
    else if (prefix)
        snprintf(msg_, sizeof msg_, "%s: %s", prefix, r.message);
    else
        snprintf(msg_, sizeof msg_, "%s", r.message);
}

// ---------------------------------------------------------------------------------------------------------------
// input
int Runtime::key_index(uint16_t base)
{
    if (base > 0 && base < 128) return base >= 'A' && base <= 'Z' ? base + 32 : base;
    switch (base) {
        case K_ENTER: return 128;
        case K_BACKSPACE: return 129;
        case K_TAB: return 130;
        default: return -1;
    }
}

void Runtime::key(const KeyEvent &e)
{
    const bool down = e.flags & KF_DOWN;
    if (down && !(e.flags & (KF_LONG | KF_REPEAT)) && (e.base == '`' || e.key == K_ESC || e.key == K_G0)) {
        if (st_ != Status::Running) return;
        paused_ = !paused_;
        psel_ = 0;
        dirty_ = true;
        if (paused_) {
            memset(held_, 0, sizeof held_);
            if (save_dirty_) save_flush();   // progress is on the card while the menu is open
        }
        return;
    }
    int i = key_index(e.base);
    if (down) {
        if (paused_) {
            pause_key(e);
            return;
        }
        if (i >= 0) {
            held_[i >> 5] |= 1u << (i & 31);
            latch_[i >> 5] |= 1u << (i & 31);
        }
    } else if ((e.flags & KF_UP) && i >= 0) {
        held_[i >> 5] &= ~(1u << (i & 31));
    }
}

void Runtime::hold(uint16_t base, uint32_t ms)
{
    int i = key_index(base);
    if (i < 0) return;
    for (auto &f : forced_)
        if (!f.until_ms || f.idx == i) {
            f.idx = (uint16_t)i;
            f.until_ms = now_ms_ + ms + 1;
            latch_[i >> 5] |= 1u << (i & 31);
            return;
        }
}

void Runtime::pause_key(const KeyEvent &e)
{
    Nav n = nav_of(e);
    if (n == Nav::Back) paused_ = false;
    else if (n == Nav::Up || e.base == ';') psel_ = (psel_ + 2) % 3;
    else if (n == Nav::Down || e.base == '.') psel_ = (psel_ + 1) % 3;
    else if (n == Nav::Ok || e.base == ' ') {
        if (psel_ == 0) paused_ = false;
        else st_ = psel_ == 1 ? Status::Restart : Status::Quit;
    } else return;
    dirty_ = true;
}

// ---------------------------------------------------------------------------------------------------------------
// frame
Status Runtime::step(uint32_t dt_ms)
{
    frame_t0_ = (uint32_t)jx::luau::now_us();
    cur_script_ = 0;
    if (st_ != Status::Running) return st_;
    if (interrupt_.load()) {
        st_ = Status::Interrupted;
        snprintf(msg_, sizeof msg_, "Stopped: an alarm, the timer or a reminder is due");
        return st_;
    }
    now_ms_ += dt_ms;
    if (paused_) return st_;
    if (dt_ms > (uint32_t)kMaxDtMs) dt_ms = kMaxDtMs;
    time_s_ += dt_ms * 0.001f;

    uint32_t forced[kKeySlots / 32] = {};
    for (auto &f : forced_)
        if (f.until_ms) {
            if ((int32_t)(now_ms_ - f.until_ms) >= 0) f.until_ms = 0;
            else forced[f.idx >> 5] |= 1u << (f.idx & 31);
        }
    for (int w = 0; w < kKeySlots / 32; ++w) {
        pressed_[w] = latch_[w];
        latch_[w] = 0;
    }
    memcpy(forced_bits_, forced, sizeof forced);
    nhud_ = nchars_ = 0;

    lua_State *T = vm_.script();
    lua_getglobal(T, "update");
    bool has = lua_isfunction(T, -1);
    lua_pop(T, 1);
    if (has) {
        uint32_t t0 = (uint32_t)jx::luau::now_us();
        lua_pushnumber(T, dt_ms * 0.001);
        jx::luau::Result r = vm_.call_global("update", 1, 0);
        cur_script_ = (uint32_t)jx::luau::now_us() - t0;
        if (!r.ok()) {
            set_error(nullptr, r);
            return st_;
        }
    }
    dirty_ = true;
    return st_;
}

bool Runtime::key_down(int i) const
{
    return i >= 0 && (((held_[i >> 5] | forced_bits_[i >> 5]) >> (i & 31)) & 1);
}
bool Runtime::key_pressed(int i) const { return i >= 0 && ((pressed_[i >> 5] >> (i & 31)) & 1); }

void Runtime::render(BandOut &out)
{
    out_ = &out;
    cur_hud_ = cur_push_ = 0;
    Canvas none(nullptr, kW, kH);
    rend_.render(scene_, none, Rect{0, 0, (int16_t)kW, (int16_t)kH}, this);
    dirty_ = false;
    out_ = nullptr;
    account((uint32_t)jx::luau::now_us() - frame_t0_);
}

uint16_t *Runtime::band_begin(int y0, int y1, int *stride)
{
    *stride = kW;
    return out_->band_buffer(y0, y1);
}

void Runtime::band_end(int y0, int y1)
{
    uint32_t t0 = out_->clock_us();
    uint16_t *rows = out_->band_buffer(y0, y1);   // the same buffer band_begin returned
    draw_overlays(rows, y0, y1);
    uint32_t t1 = out_->clock_us();
    out_->band_done(y0, y1, rows);
    uint32_t t2 = out_->clock_us();
    cur_hud_ += t1 - t0;
    cur_push_ += t2 - t1;
}

void Runtime::draw_overlays(uint16_t *rows, int y0, int y1)
{
    if (!nhud_ && !paused_) return;
    Canvas c(rows, kW, y1 - y0);
    for (int i = 0; i < nhud_; ++i) {
        const HudItem &h = hud_[i];
        if (h.y + h.h <= y0 || h.y >= y1) continue;
        int y = h.y - y0;
        if (h.kind == 0) {
            const Font &f = hud_font(h.font);
            const char *s = hud_chars_ + h.str;
            c.text(f, h.x + 1, y + 1, s, h.back);   // shadow: readable on any background
            c.text(f, h.x, y, s, h.color);
        } else if (h.kind == 1) {
            c.fillRect(h.x, y, h.w, h.h, h.back);
            int fw = (int)(h.w * h.frac + 0.5f);
            if (fw > 0) c.fillRect(h.x, y, fw, h.h, h.color);
        } else {
            // sprite: copy the rows that fall in this band, skipping the transparent key; bit 0 of font = mirror
            const Sprite *s = sprite(h.str);
            if (!s) continue;
            const uint16_t *px = (const uint16_t *)(spr_data_ + s->off);
            const uint16_t key = (uint16_t)(0xF81F >> 8 | (0xF81F & 0xFF) << 8);   // big-endian magenta
            int ra = y0 > h.y ? y0 - h.y : 0, rb = h.y + h.h < y1 ? h.h : y1 - h.y;
            int ca = h.x < 0 ? -h.x : 0, cb = h.x + h.w > kW ? kW - h.x : h.w;
            bool mirror = h.font & 1;
            // drawn at h.w x h.h: nearest pixel of the sprite (16.16 steps; 1:1 when the sizes match)
            const uint32_t sx = ((uint32_t)s->w << 16) / (uint32_t)h.w, sy = ((uint32_t)s->h << 16) / (uint32_t)h.h;
            for (int r = ra; r < rb; ++r) {
                const uint16_t *src = px + (size_t)((r * sy) >> 16) * s->w;
                uint16_t *dst = rows + (size_t)(h.y + r - y0) * kW + h.x;
                for (int k = ca; k < cb; ++k) {
                    int u = (int)((k * sx) >> 16);
                    uint16_t v = src[mirror ? s->w - 1 - u : u];
                    if (v != key) dst[k] = v;
                }
            }
        }
    }
    if (paused_) draw_pause(c, y0);
}

void Runtime::draw_pause(Canvas &c, int yoff)
{
    const ui::Theme &th = ui::theme_studio;
    c.darken(Rect{0, 0, (int16_t)kW, (int16_t)c.height()}, 130);
    const int pw = 132, ph = 84, px = (kW - pw) / 2, py = (kH - ph) / 2 - yoff;
    c.fillRoundRect(px, py, pw, ph, th.radius, th.surface);
    c.roundRect(px, py, pw, ph, th.radius, th.accent, 1);
    c.text(*th.f_bold, kW / 2, py + 4, "PAUSED", th.accent2, Align::Center);
    // clock and battery (the status bar is hidden while a game runs)
    char tbuf[24], info[40];
    struct tm t = jx::clock::local();
    jx::clock::fmt_time(tbuf, sizeof tbuf, t);
    snprintf(info, sizeof info, "%s%s%s  %d%%", tbuf, jx::clock::ampm(t)[0] ? " " : "", jx::clock::ampm(t),
             port_battery_percent());
    c.text(*th.f_small, kW / 2, py + ph + 4, info, th.text, Align::Center);
    static const char *const kItems[3] = {"Resume", "Restart", "Quit"};
    for (int i = 0; i < 3; ++i) {
        int iy = py + 28 + i * 18;
        if (i == psel_) {
            c.fillRoundRect(px + 8, iy, pw - 16, 17, th.radius, th.accent);
            c.text(*th.f_body, kW / 2, iy + 1, kItems[i], th.on_accent, Align::Center);
        } else {
            c.text(*th.f_body, kW / 2, iy + 1, kItems[i], th.text, Align::Center);
        }
    }
}

void Runtime::account(uint32_t us_frame)
{
    const RenderStats &rs = rend_.stats();
    fs_.frames++;
    win_n_++;
    win_frame_ += us_frame;
    if (us_frame > win_max_) win_max_ = us_frame;
    win_script_ += cur_script_;
    win_geo_ += rs.us_geometry;
    uint32_t bands = cur_hud_ + cur_push_;
    win_raster_ += rs.us_raster > bands ? rs.us_raster - bands : 0;
    win_hud_ += cur_hud_;
    win_push_ += cur_push_;
    fs_.last_script = cur_script_;
    fs_.last_geo = rs.us_geometry;
    fs_.last_raster = rs.us_raster > bands ? rs.us_raster - bands : 0;
    fs_.last_hud = cur_hud_;
    fs_.last_push = cur_push_;
    fs_.tris = rs.tris_drawn;
    fs_.tris_dropped = rs.tris_dropped;
    fs_.objs_dropped = rs.objects_dropped;
    uint32_t now = (uint32_t)jx::luau::now_us();
    uint32_t span = now - win_t0_;
    if (span >= 1000000 && win_n_) {
        fs_.fps_x10 = (uint32_t)((uint64_t)win_n_ * 10000000ull / span);
        fs_.us_frame = win_frame_ / win_n_;
        fs_.us_frame_max = win_max_;
        fs_.us_script = win_script_ / win_n_;
        fs_.us_geo = win_geo_ / win_n_;
        fs_.us_raster = win_raster_ / win_n_;
        fs_.us_hud = win_hud_ / win_n_;
        fs_.us_push = win_push_ / win_n_;
        win_t0_ = now;
        win_n_ = win_frame_ = win_max_ = win_script_ = win_geo_ = win_raster_ = win_hud_ = win_push_ = 0;
    }
}

void Runtime::note_heap(size_t free_now)
{
    if (free_now < heap_min_) heap_min_ = free_now;
}

MemStats Runtime::mem_stats() const
{
    MemStats m;
    m.heap_entry = heap_entry_;
    m.heap_loaded = heap_loaded_;
    m.heap_min = heap_min_;
    if (arena_) {
        m.arena_used = arena_->used();
        m.arena_cap = arena_->cap();
        m.arena_heap = arena_->heap_bytes();
    }
    m.scene_bytes = scene_.memory_bytes();
    m.render_bytes = rend_.memory_bytes();
    m.luau_budget = budget_;
    jx::luau::Mem lm = vm_.mem();
    m.luau_cur = lm.cur;
    m.luau_peak = lm.peak;
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// transforms, collisions, rays
static void quat_matrix(Quat q, float m[3][3])
{
    float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0][0] = 1 - 2 * (y * y + z * z);
    m[0][1] = 2 * (x * y - w * z);
    m[0][2] = 2 * (x * z + w * y);
    m[1][0] = 2 * (x * y + w * z);
    m[1][1] = 1 - 2 * (x * x + z * z);
    m[1][2] = 2 * (y * z - w * x);
    m[2][0] = 2 * (x * z - w * y);
    m[2][1] = 2 * (y * z + w * x);
    m[2][2] = 1 - 2 * (x * x + y * y);
}

void Runtime::sync_quat(int slot)
{
    const float *e = ox_[slot].e;
    scene_.object(slot).rot = quat_euler(e[1] * kRad, e[0] * kRad, e[2] * kRad);
}

void Runtime::sync_camera()
{
    if (cam_pitch_ > 89.9f) cam_pitch_ = 89.9f;
    if (cam_pitch_ < -89.9f) cam_pitch_ = -89.9f;
    scene_.camera.rot = quat_euler(cam_yaw_ * kRad, cam_pitch_ * kRad, 0);
}

bool Runtime::world_box(int slot, Vec3 &lo, Vec3 &hi) const
{
    const Object &o = scene_.object(slot);
    if (o.mesh == kNone || o.mesh >= scene_.mesh_count()) {
        lo = hi = o.pos;
        return true;
    }
    const Box &b = mbox_[o.mesh];
    Vec3 c = (b.lo + b.hi) * 0.5f, e = (b.hi - b.lo) * 0.5f;
    c = mul(c, o.scale);
    e = Vec3{e.x * fabsf(o.scale.x), e.y * fabsf(o.scale.y), e.z * fabsf(o.scale.z)};
    float m[3][3];
    quat_matrix(o.rot, m);
    Vec3 wc = o.pos + Vec3{m[0][0] * c.x + m[0][1] * c.y + m[0][2] * c.z, m[1][0] * c.x + m[1][1] * c.y + m[1][2] * c.z,
                           m[2][0] * c.x + m[2][1] * c.y + m[2][2] * c.z};
    Vec3 we{fabsf(m[0][0]) * e.x + fabsf(m[0][1]) * e.y + fabsf(m[0][2]) * e.z,
            fabsf(m[1][0]) * e.x + fabsf(m[1][1]) * e.y + fabsf(m[1][2]) * e.z,
            fabsf(m[2][0]) * e.x + fabsf(m[2][1]) * e.y + fabsf(m[2][2]) * e.z};
    lo = wc - we;
    hi = wc + we;
    return true;
}

// First object whose triangles the ray o + t*d (|d| = 1) hits for 0 <= t <= maxd. Hidden objects are skipped.
int Runtime::raycast(Vec3 o, Vec3 d, float maxd, int ignore, float *dist) const
{
    int best = -1;
    float bt = maxd;
    for (int i = 0; i < scene_.object_count(); ++i) {
        const Object &ob = scene_.object(i);
        if (i == ignore || (ob.flags & (OBJ_HIDDEN | OBJ_FREE)) || ob.mesh == kNone || ob.mesh >= scene_.mesh_count())
            continue;
        // slab test against the world box
        Vec3 lo, hi;
        world_box(i, lo, hi);
        float t0 = 0, t1 = bt;
        const float oo[3] = {o.x, o.y, o.z}, dd[3] = {d.x, d.y, d.z}, l3[3] = {lo.x, lo.y, lo.z}, h3[3] = {hi.x, hi.y, hi.z};
        bool miss = false;
        for (int a = 0; a < 3 && !miss; ++a) {
            if (fabsf(dd[a]) < 1e-12f) {
                miss = oo[a] < l3[a] || oo[a] > h3[a];
                continue;
            }
            float inv = 1.0f / dd[a], ta = (l3[a] - oo[a]) * inv, tb = (h3[a] - oo[a]) * inv;
            if (ta > tb) { float x = ta; ta = tb; tb = x; }
            if (ta > t0) t0 = ta;
            if (tb < t1) t1 = tb;
            miss = t0 > t1;
        }
        if (miss) continue;
        // into object space: p_local = R^T (p - pos) / scale; t is the same parameter
        if (fabsf(ob.scale.x) < 1e-9f || fabsf(ob.scale.y) < 1e-9f || fabsf(ob.scale.z) < 1e-9f) continue;
        float m[3][3];
        quat_matrix(ob.rot, m);
        Vec3 q = o - ob.pos;
        Vec3 lo_o{(m[0][0] * q.x + m[1][0] * q.y + m[2][0] * q.z) / ob.scale.x,
                  (m[0][1] * q.x + m[1][1] * q.y + m[2][1] * q.z) / ob.scale.y,
                  (m[0][2] * q.x + m[1][2] * q.y + m[2][2] * q.z) / ob.scale.z};
        Vec3 lo_d{(m[0][0] * d.x + m[1][0] * d.y + m[2][0] * d.z) / ob.scale.x,
                  (m[0][1] * d.x + m[1][1] * d.y + m[2][1] * d.z) / ob.scale.y,
                  (m[0][2] * d.x + m[1][2] * d.y + m[2][2] * d.z) / ob.scale.z};
        const Mesh &M = scene_.mesh(ob.mesh);
        for (int t = 0; t < M.nt; ++t) {
            Vec3 a = M.v[M.t[t].a], b = M.v[M.t[t].b], c = M.v[M.t[t].c];
            Vec3 e1 = b - a, e2 = c - a, p = cross(lo_d, e2);
            float det = dot(e1, p);
            if (fabsf(det) < 1e-12f) continue;
            float inv = 1.0f / det;
            Vec3 s = lo_o - a;
            float u = dot(s, p) * inv;
            if (u < 0 || u > 1) continue;
            Vec3 qq = cross(s, e1);
            float v = dot(lo_d, qq) * inv;
            if (v < 0 || u + v > 1) continue;
            float tt = dot(e2, qq) * inv;
            if (tt >= 0 && tt < bt) {
                bt = tt;
                best = i;
            }
        }
    }
    if (best >= 0 && dist) *dist = bt;
    return best;
}

// ---------------------------------------------------------------------------------------------------------------
// save: a few key/value lines next to the game ("n key 12.5", "s key text", "b key 1")
void Runtime::save_load()
{
    memset(save_, 0, sizeof save_);
    save_dirty_ = false;
    if (!launch_.save_path[0]) return;
    char buf[1600];
    long n = storage::read_all(launch_.save_path, buf, sizeof buf - 1);
    if (n <= 0) return;
    buf[n] = 0;
    int k = 0;
    for (char *line = buf; line && *line && k < kSaveMax;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char type = line[0];
        char *key = line + 2, *val = nullptr;
        if ((type == 'n' || type == 's' || type == 'b') && line[1] == ' ' && (val = strchr(key, ' '))) {
            *val++ = 0;
            SaveEntry &e = save_[k];
            if (strlen(key) < sizeof e.key) {
                snprintf(e.key, sizeof e.key, "%s", key);
                if (type == 'n') e.type = 1, e.num = strtod(val, nullptr);
                else if (type == 's') e.type = 2, snprintf(e.str, sizeof e.str, "%s", val);
                else e.type = 3, e.num = atoi(val) != 0;
                k++;
            }
        }
        line = nl ? nl + 1 : nullptr;
    }
}

void Runtime::save_flush()
{
    if (!launch_.save_path[0]) return;
    char buf[1600];
    size_t n = 0;
    for (const SaveEntry &e : save_) {
        if (!e.type) continue;
        int w = e.type == 1   ? snprintf(buf + n, sizeof buf - n, "n %s %.9g\n", e.key, e.num)
                : e.type == 2 ? snprintf(buf + n, sizeof buf - n, "s %s %s\n", e.key, e.str)
                              : snprintf(buf + n, sizeof buf - n, "b %s %d\n", e.key, e.num != 0 ? 1 : 0);
        if (w < 0 || (size_t)w >= sizeof buf - n) break;
        n += (size_t)w;
    }
    char dir[112];
    snprintf(dir, sizeof dir, "%s", launch_.save_path);
    char *sl = strrchr(dir, '/');
    if (sl) {
        *sl = 0;
        storage::ensure_dir(dir);
    }
    if (storage::write_atomic(launch_.save_path, buf, n)) save_dirty_ = false;
}

}  // namespace studio::game
