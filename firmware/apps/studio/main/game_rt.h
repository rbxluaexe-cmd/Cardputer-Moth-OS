// STUDIO game runtime (phase 6 task C): one game = a jx_3d scene + Luau bytecode, run frame by frame.
// Platform-free: the same code runs on the device (game_port_dev.cpp: its own task, bands pushed by DMA) and in the
// PC simulator (tools/sim/game_sim.cpp: stepped from the UI loop, bands copied into the simulated screen).
//
// Memory plan (numbers in game_app.h): while a game runs, the UI does not draw, so the runtime BORROWS the 64,800-byte
// framebuffer as an arena: runtime state, the game task's stack (device), two 14-row band buffers, the scene block,
// the renderer block and the per-object tables all live there. The system heap is left to the Luau VM (its budget is
// sized from what is free, keeping kHeapReserve for the system). The screen is rendered band by band into the two
// band buffers (ping-pong): while one band is pushed to the panel by DMA, the next one renders; the HUD and the pause
// menu are drawn into each band before it is pushed, so they never tear against the 3D image.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "jx_3d.h"
#include "jx_keys.h"
#include "jx_luau.h"

struct lua_State;

namespace studio::game {

constexpr int kW = 240, kH = 135;
constexpr int kBandH = 9;                           // renderer band = DMA band: 15 bands of 4,320 B (135 = 15 x 9)
constexpr size_t kArenaBytes = (size_t)kW * kH * 2; // the framebuffer
constexpr size_t kBandBytes = (size_t)kW * kBandH * 2;
constexpr size_t kTaskStack = 12 * 1024;            // device game task (Luau needs up to ~0.5 KB per nested C call)
constexpr size_t kHeapReserve = 12 * 1024;          // system heap always left free while a game runs (>= 10 KB)
constexpr size_t kMinBudget = 40 * 1024;            // Luau: ~30 KB to open + 10 KB for the script, or no start
constexpr size_t kMaxBudget = 72 * 1024;
constexpr int kMaxObjects = 64;                     // scene objects incl. spawn slots (editor limit)
constexpr int kMaxDrawTris = 800;                   // renderer triangle slots (editor limit "<= 800 drawn")
constexpr uint32_t kUpdateMs = 250;                 // time limit of one update() call
constexpr uint32_t kStartMs = 3000;                 // time limit of the top-level chunk / start()
constexpr uint32_t kLuauLibs = jx::luau::LIB_TABLE | jx::luau::LIB_STRING | jx::luau::LIB_MATH;   // 25.6 KB open
constexpr int kMaxDtMs = 100;                       // dt handed to update() is clamped (no tunnelling after a hitch)

// What to run: a game folder on the card, or built-in bytes (the "3D" demo).
struct Launch {
    char title[48] = "";       // shown in messages
    char dir[100] = "";        // "/sd/janus/games/<folder>" ("" = built-in)
    char scene[48] = "";       // "<start>.j3d"
    char script[48] = "";      // "main.luac"
    char save_path[112] = "";  // save.set/get file
    char sprites[48] = "";     // optional sprite sheet (game.json "sprites", .jsp), loaded into the arena
    bool imu = false;          // game.json "sensors": true -> motion sensor on while the game runs
    bool coroutines = false;   // game.json "coroutines": true -> the coroutine library (converted Scratch / micro:bit
                               // programs run each script as a coroutine; about 1 KB more for the VM)
    bool microbit = false;     // game.json "microbit": true -> the native `mb` library (game_mb.cpp)
    bool scratch = false;      // game.json "scratch": true -> the native `scratch` library (game_scratch.cpp)
    const uint8_t *scene_mem = nullptr;
    size_t scene_len = 0;
    const uint8_t *script_mem = nullptr;
    size_t script_len = 0;
};

// Bump allocator over borrowed memory: permanent blocks from the bottom, one temporary block from the top. A block
// that does not fit falls back to the heap (counted; released with free()).
class Arena {
public:
    void init(uint8_t *base, size_t cap);
    void *alloc(size_t n);              // arena only (nullptr if full)
    void *alloc_any(size_t n);          // arena, else heap
    void release(void *p);              // heap block: free(); arena block: popped if it is the last one
    void *temp(size_t n);               // from the top (one at a time); nullptr if no room
    void temp_release() { hi_ = cap_; }
    bool owns(const void *p) const { return p >= base_ && p < base_ + cap_; }
    size_t used() const { return lo_; }
    size_t cap() const { return cap_; }
    size_t heap_bytes() const { return heap_; }
    static void *g3d_alloc(void *ud, size_t n) { return ((Arena *)ud)->alloc_any(n); }
    static void g3d_release(void *ud, void *p) { ((Arena *)ud)->release(p); }
    jx::g3d::Allocator g3d() { return jx::g3d::Allocator{g3d_alloc, g3d_release, this}; }

private:
    uint8_t *base_ = nullptr;
    size_t cap_ = 0, lo_ = 0, hi_ = 0, last_ = 0, heap_ = 0;
};

// Memory plan of one game, computed before it starts (from the .j3d header and the bytecode size).
struct Plan {
    size_t scene_bytes = 0, render_bytes = 0, tables_bytes = 0, runtime_bytes = 0, bands_bytes = 0, stack_bytes = 0;
    size_t arena_need = 0, overflow = 0;   // overflow: what does not fit in the arena and goes to the heap
    size_t heap_free = 0, budget = 0;      // Luau budget picked from heap_free
    bool ok = false;
    char why[120] = "";
};
// Fills `p`. heap_free = free system heap now (before anything of the game is allocated).
bool preflight(const Launch &l, size_t heap_free, Plan &p);

struct FrameStats {             // averages over the last second (us), device or simulator clock
    uint32_t frames = 0;        // since the game started
    uint32_t fps_x10 = 0;
    uint32_t us_frame = 0, us_frame_max = 0;
    uint32_t us_script = 0;     // update() incl. bindings
    uint32_t us_geo = 0;        // renderer transform/cull/project pass
    uint32_t us_raster = 0;     // band rasterization (sky + triangles)
    uint32_t us_hud = 0;        // HUD / pause overlay drawn into the bands
    uint32_t us_push = 0;       // CPU time inside the band pushes (waiting for the previous band's DMA)
    uint32_t tris = 0, tris_dropped = 0, objs_dropped = 0;
    uint32_t last_script = 0, last_geo = 0, last_raster = 0, last_hud = 0, last_push = 0;   // the last frame (us)
};
struct MemStats {
    size_t heap_entry = 0, heap_loaded = 0, heap_min = 0, heap_exit = 0;   // heap_exit/leak: set by the port
    size_t arena_used = 0, arena_cap = 0, arena_heap = 0;
    size_t scene_bytes = 0, render_bytes = 0;
    size_t luau_budget = 0, luau_cur = 0, luau_peak = 0;
    size_t stack_free = 0;
};

enum class Status : uint8_t { Running, Quit, Restart, Error, LoadError, Interrupted };

// Where the bands go (device: ping-pong buffers + DMA; simulator: the simulated screen).
struct BandOut {
    virtual uint16_t *band_buffer(int y0, int y1) = 0;   // pixel (0, y0), stride kW
    virtual void band_done(int y0, int y1, uint16_t *rows) = 0;
    virtual uint32_t clock_us() = 0;

protected:
    ~BandOut() = default;
};

class Runtime : public jx::g3d::BandTarget {
public:
    Runtime() = default;
    ~Runtime() { unload(); }

    // Loads everything (arena must be empty apart from what the port put there first). heap_free_now: free system
    // heap after the port's own allocations. On failure status() is LoadError and message() says why.
    bool load(const Launch &l, Arena &arena, size_t heap_free_now);
    void unload();

    void key(const jx::KeyEvent &e);
    void hold(uint16_t base, uint32_t ms);     // console/test: key `base` held for ms (no key events needed)
    // One frame: input + update(dt) (unless paused), then render() unless nothing changed (paused, no key).
    Status step(uint32_t dt_ms);
    bool needs_render() const { return st_ == Status::Running && (!paused_ || dirty_); }
    void render(BandOut &out);
    void interrupt() { interrupt_.store(true); }   // any task: ends the game (an alarm is due)

    Status status() const { return st_; }
    const char *message() const { return msg_; }
    bool paused() const { return paused_; }
    const FrameStats &frame_stats() const { return fs_; }
    MemStats mem_stats() const;
    void note_heap(size_t free_now);   // port: track the lowest free heap
    uint32_t elapsed_ms() const { return (uint32_t)(time_s_ * 1000); }
    const char *last_print() const { return print_; }

    // ---- used by the Luau bindings (game_bind.cpp) ----
    struct ObjX {
        uint16_t gen;
        float e[3];  // rx, ry, rz degrees (the rotation the script sees)
    };
    struct Box {
        jx::g3d::Vec3 lo, hi;
    };
    struct HudItem {
        int16_t x, y, w, h;
        uint16_t color, back;
        uint8_t kind, font;   // kind 0 text, 1 bar, 2 sprite (font = flip flags)
        uint16_t str;         // text: offset in hud_chars_; sprite: its index
        float frac;
    };
    static constexpr int kHudItems = 64, kHudChars = 640;
    // Sprite sheet (.jsp): "JSP1", u16 count, u16 0, then count x {u16 w, u16 h, u32 offset}, pixels RGB565
    // big-endian (the panel's order) at `offset`; 0xF81F (magenta) is transparent. Lives in the arena.
    struct Sprite {
        uint16_t w, h;
        uint32_t off;
    };
    static constexpr int kMaxSprites = 128;
    static constexpr size_t kMaxSpriteBytes = 40 * 1024;
    const uint8_t *spr_data_ = nullptr;   // whole file (header included)
    size_t spr_len_ = 0;
    int nspr_ = 0;
    const Sprite *sprite(int i) const;
    bool imu_on_ = false;
    static constexpr int kSaveMax = 16;
    struct SaveEntry {
        char key[24];
        uint8_t type;   // 0 free, 1 number, 2 string, 3 boolean
        double num;
        char str[48];
    };
    static constexpr int kKeySlots = 160;   // ASCII + a few specials, see key_index()
    static int key_index(uint16_t base);

    jx::g3d::Scene scene_;
    jx::g3d::Renderer rend_;
    jx::luau::Vm vm_;
    ObjX *ox_ = nullptr;
    Box *mbox_ = nullptr;
    float cam_yaw_ = 0, cam_pitch_ = 0;
    HudItem hud_[kHudItems];
    char hud_chars_[kHudChars];
    int nhud_ = 0, nchars_ = 0;
    SaveEntry save_[kSaveMax];
    bool save_dirty_ = false;
    uint32_t held_[kKeySlots / 32] = {}, pressed_[kKeySlots / 32] = {}, latch_[kKeySlots / 32] = {},
             forced_bits_[kKeySlots / 32] = {};
    bool key_down(int idx) const;      // input.down: held now (key events or a console hold)
    bool key_pressed(int idx) const;   // input.pressed: went down since the previous update()
    struct ForcedHold {
        uint16_t idx;
        uint32_t until_ms;
    } forced_[4] = {};
    float time_s_ = 0;
    uint32_t now_ms_ = 0;
    Launch launch_;
    char print_[96] = "";

    void sync_quat(int slot);          // ox_[slot].e -> object rotation
    void sync_camera();                // cam_yaw_/cam_pitch_ -> camera rotation
    bool world_box(int slot, jx::g3d::Vec3 &lo, jx::g3d::Vec3 &hi) const;
    int raycast(jx::g3d::Vec3 o, jx::g3d::Vec3 d, float maxd, int ignore, float *dist) const;
    void save_load();
    void save_flush();
    void set_error(const char *prefix, const jx::luau::Result &r);

    // BandTarget
    uint16_t *band_begin(int y0, int y1, int *stride) override;
    void band_end(int y0, int y1) override;

private:
    void draw_overlays(uint16_t *rows, int y0, int y1);
    bool load_sprites(const Launch &l, Arena &arena, char *why, size_t cap);
    void draw_pause(jx::Canvas &c, int yoff);
    void pause_key(const jx::KeyEvent &e);
    void account(uint32_t us_frame);

    Arena *arena_ = nullptr;
    BandOut *out_ = nullptr;
    Status st_ = Status::LoadError;
    std::atomic<bool> interrupt_{false};
    bool paused_ = false, dirty_ = true, loaded_ = false;
    int psel_ = 0;
    const char *call_ = "update()";   // what runs now (time-limit message)
    char msg_[200] = "";
    FrameStats fs_;
    size_t budget_ = 0, heap_entry_ = 0, heap_loaded_ = 0, heap_min_ = 0;
    // stats window
    uint32_t win_t0_ = 0, win_n_ = 0, win_frame_ = 0, win_max_ = 0, win_script_ = 0, win_geo_ = 0, win_raster_ = 0,
             win_hud_ = 0, win_push_ = 0;
    uint32_t cur_script_ = 0, cur_hud_ = 0, cur_push_ = 0, frame_t0_ = 0;
};

// The one runtime that is running (bindings, console). nullptr when no game runs.
extern Runtime *g_rt;

// Luau bindings (game_bind.cpp): registered through jx::luau::Config::open_extra.
void bind_open(lua_State *L, void *rt);
void mb_open(lua_State *L);   // game_mb.cpp
void scratch_open(lua_State *L);   // game_scratch.cpp
void hud_push_text(int x, int y, const char *s, size_t len, uint16_t rgb565, int size);   // a hud.text item
extern bool g_bind_loading;   // set around luau_load(): object/camera fields read as nil (see mt_index)

// CRC-32 (zlib) of a file; false if it cannot be read. (game_pkg.cpp)
bool file_crc32(const char *path, uint32_t *crc, size_t *size);
uint32_t crc32_update(uint32_t crc, const void *data, size_t n);

}  // namespace studio::game
