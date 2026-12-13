// Simulator side of the STUDIO game runtime (phase 6 task C): the session stepped from the UI loop, a modelled heap,
// and the script commands of tools/sim/scripts/game_*.txt (see tools/sim/games.ps1).
//
//   copygame glowmaze          copy tools/demo_games/glowmaze into the simulated card (/sd/janus/games/glowmaze)
//   copycode builtin/demo.luac copy a compiled script into /sd/janus/code/
//   heap 89700                 free internal heap the device would have when the game starts (default 89,700 B)
//   fakemusic                  the music player plays (holds memory: the "stop the music?" path)
//   hold up 800                the game sees the key held for 800 ms (no key events), then `wait`
//   gamestat                   print frame + memory statistics of the running or last game
//   expect game running|paused|ended      expect gamemsg <text>      expect gameprint <text>
//   expect beep <hz>           the last sound.beep frequency
//   expect luau0               after the last game: the VM freed everything and the arena was given back
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <filesystem>
#include <new>
#include <string>

#include "game_port.h"
#include "game_rt.h"
#include "jx_core.h"
#include "sim_core.h"
#include "lua.h"

namespace fs = std::filesystem;

namespace studio::game {

namespace {

size_t s_heap_base = 89700;   // phase 5 measurement: idle STUDIO heap
alignas(16) uint8_t s_arena_mem[kArenaBytes];
Arena s_arena;
Runtime *s_rt = nullptr;
size_t s_heap_before = 0;
bool s_ended_clean = false;
bool s_any = false;
FrameStats s_fs;
MemStats s_ms;
char s_last_print[96] = "";
char s_last_msg[200] = "";
Status s_last_status = Status::Quit;
uint32_t s_frames_total = 0;
uint64_t s_us_script = 0, s_us_push = 0, s_us_geo = 0, s_us_raster = 0, s_us_hud = 0, s_us_frame = 0, s_frames_timed = 0;
uint32_t s_us_frame_max = 0;

struct SimOut final : BandOut {
    uint16_t buf[2][kW * kBandH];
    jx::Canvas *c = nullptr;
    uint16_t *band_buffer(int y0, int) override { return buf[(y0 / kBandH) & 1]; }
    void band_done(int y0, int y1, uint16_t *rows) override { c->blit565Swapped(rows, 0, y0, kW, y1 - y0); }
    uint32_t clock_us() override { return (uint32_t)jx::luau::now_us(); }
};
SimOut s_out;

const char *state_name()
{
    if (!s_rt) return "ended";
    return s_rt->paused() ? "paused" : "running";
}

}  // namespace

// Heap model: the device's free heap at the start minus what the game takes from the heap (Luau with ~12 % block
// overhead, arena overflow). Everything else of a game lives in the borrowed framebuffer.
size_t port_heap_free()
{
    size_t used = 0;
    if (jx::sound::playing()) used += 30 * 1024;   // MP3 decoder + buffers while music plays (phase 4 figure)
    if (s_rt) {
        used += s_rt->vm_.mem().cur * 9 / 8;
        used += s_arena.heap_bytes();
    }
    return s_heap_base > used ? s_heap_base - used : 0;
}
size_t port_heap_largest() { return port_heap_free(); }
bool port_imu_start() { return true; }
void port_imu_stop() {}
bool port_imu_read(float a[3], float *temp_c)   // lying flat on a table, room temperature
{
    a[0] = 0;
    a[1] = 0;
    a[2] = 1;
    *temp_c = 24;
    return true;
}
int port_battery_percent() { return 78; }   // the simulator's status bar shows 78 %
void port_print(const char *s, size_t n)
{
    printf("[game print] %.*s\n", (int)n, s);
    snprintf(s_last_print, sizeof s_last_print, "%.*s", (int)n, s);
}
void register_console() {}

bool sim_session_start(const Launch &l)
{
    s_any = true;
    s_ended_clean = false;
    s_frames_total = 0;
    s_us_script = s_us_push = s_us_geo = s_us_raster = s_us_hud = s_us_frame = s_frames_timed = 0;
    s_us_frame_max = 0;
    s_heap_before = port_heap_free();
    s_arena.init(s_arena_mem, kArenaBytes);
    s_arena.alloc(kTaskStack);              // same layout as the device: the game task's stack + TCB come first
    s_arena.alloc(1400);                    // ~ StaticTask_t + the device's Session block
    s_rt = new (s_arena.alloc(sizeof(Runtime))) Runtime();
    s_arena.alloc(kBandBytes);              // the device's two band buffers
    s_arena.alloc(kBandBytes);
    bool ok = s_rt->load(l, s_arena, port_heap_free());
    MemStats m = s_rt->mem_stats();
    printf("[game] sizes: Runtime %u B, Scene %u B, Renderer %u B, Vm %u B, Object %u B\n", (unsigned)sizeof(Runtime),
           (unsigned)sizeof(jx::g3d::Scene), (unsigned)sizeof(jx::g3d::Renderer), (unsigned)sizeof(jx::luau::Vm),
           (unsigned)sizeof(jx::g3d::Object));
    printf("[game] %s: %s; arena %u/%u B (+%u B heap), scene %u B, renderer %u B, Luau budget %u B, after load %u B "
           "(heap model %u B free)\n",
           l.title, ok ? "loaded" : "load failed", (unsigned)m.arena_used, (unsigned)m.arena_cap, (unsigned)m.arena_heap,
           (unsigned)m.scene_bytes, (unsigned)m.render_bytes, (unsigned)m.luau_budget, (unsigned)m.luau_cur,
           (unsigned)port_heap_free());
    if (!ok) printf("[game] message: %s\n", s_rt->message());
    return ok;
}

Status sim_session_frame(uint32_t dt_ms)
{
    if (!s_rt) return Status::Quit;
    Status st = s_rt->step(dt_ms);
    s_rt->note_heap(port_heap_free());
    return st;
}

void sim_session_key(const jx::KeyEvent &e)
{
    if (s_rt) s_rt->key(e);
}

void sim_session_draw(jx::Canvas &c)
{
    if (!s_rt || s_rt->status() != Status::Running) return;
    s_out.c = &c;
    uint64_t t0 = jx::luau::now_us();
    s_rt->render(s_out);   // always: the simulated UI redraws the whole screen every frame
    uint32_t us = (uint32_t)(jx::luau::now_us() - t0);
    const jx::g3d::RenderStats &rs = s_rt->rend_.stats();
    s_frames_total++;
    s_frames_timed++;
    s_us_frame += us;
    if (us > s_us_frame_max) s_us_frame_max = us;
    s_fs = s_rt->frame_stats();
    (void)rs;
    s_us_script += s_fs.last_script;
    s_us_geo += s_fs.last_geo;
    s_us_raster += s_fs.last_raster;
    s_us_hud += s_fs.last_hud;
    s_us_push += s_fs.last_push;
}

SessionResult sim_session_end()
{
    SessionResult r;
    if (!s_rt) return r;
    r.status = s_rt->status();
    snprintf(r.message, sizeof r.message, "%s", s_rt->message());
    s_fs = s_rt->frame_stats();
    s_ms = s_rt->mem_stats();
    snprintf(s_last_msg, sizeof s_last_msg, "%s", r.message);
    s_last_status = r.status;
    s_rt->unload();
    bool vm_freed = s_rt->vm_.mem().cur == 0 && !s_rt->vm_.is_open();
    s_rt->~Runtime();
    s_rt = nullptr;
    size_t after = port_heap_free();
    s_ended_clean = vm_freed && after == s_heap_before;
    printf("[game] ended: status %d, \"%s\"; heap model %u -> %u B, VM freed %s\n", (int)r.status, r.message,
           (unsigned)s_heap_before, (unsigned)after, vm_freed ? "yes" : "NO");
    s_arena.init(s_arena_mem, kArenaBytes);
    return r;
}

}  // namespace studio::game

using namespace studio::game;

static std::string sim_root()
{
    const char *r = getenv("JX_SIM_ROOT");
    return r ? r : ".";
}

static bool copy_tree(const fs::path &from, const fs::path &to)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    for (auto &e : fs::directory_iterator(from, ec)) {
        if (!e.is_regular_file()) continue;
        std::string ext = e.path().extension().string();
        if (ext == ".cpp" || ext == ".ps1") continue;
        fs::copy_file(e.path(), to / e.path().filename(), fs::copy_options::overwrite_existing, ec);
        if (ec) return false;
    }
    return true;
}

static uint16_t key_base(const char *k)
{
    if (!strcmp(k, "up")) return ';';
    if (!strcmp(k, "down")) return '.';
    if (!strcmp(k, "left")) return ',';
    if (!strcmp(k, "right")) return '/';
    if (!strcmp(k, "space")) return ' ';
    if (!strcmp(k, "enter")) return jx::K_ENTER;
    if (strlen(k) == 1) return (uint8_t)k[0];
    return 0;
}

static void print_stats()
{
    const FrameStats &f = s_fs;
    MemStats m = s_rt ? s_rt->mem_stats() : s_ms;
    double n = s_frames_timed ? (double)s_frames_timed : 1.0;
    printf("[gamestat] state=%s frames=%u tris=%u dropped=%u/%u | PC us/frame (render only): total %.0f (max %u) | "
           "script %.1f geo %.1f raster %.1f hud %.1f bands-out %.1f\n",
           state_name(), (unsigned)f.frames, (unsigned)f.tris, (unsigned)f.tris_dropped, (unsigned)f.objs_dropped,
           s_us_frame / n, (unsigned)s_us_frame_max, s_us_script / n, s_us_geo / n, s_us_raster / n, s_us_hud / n,
           s_us_push / n);
    printf("[gamestat] arena %u/%u B (+%u heap) scene %u render %u | Luau budget %u cur %u peak %u | heap model: "
           "entry %u loaded %u min %u now %u\n",
           (unsigned)m.arena_used, (unsigned)m.arena_cap, (unsigned)m.arena_heap, (unsigned)m.scene_bytes,
           (unsigned)m.render_bytes, (unsigned)m.luau_budget, (unsigned)m.luau_cur, (unsigned)m.luau_peak,
           (unsigned)m.heap_entry, (unsigned)m.heap_loaded, (unsigned)m.heap_min, (unsigned)port_heap_free());
}

int sim_game_cmd(const char *cmd, const char *arg)
{
    std::string c = cmd;
    if (c == "copygame") {
        fs::path from = fs::path(SIM_DEMO_DIR) / arg, to = fs::path(sim_root()) / "sd/janus/games" / fs::path(arg).filename();
        return copy_tree(from, to) ? 1 : -1;
    }
    if (c == "copycode") {
        fs::path from = fs::path(SIM_DEMO_DIR) / arg, to = fs::path(sim_root()) / "sd/janus/code";
        std::error_code ec;
        fs::create_directories(to, ec);
        fs::copy_file(from, to / from.filename(), fs::copy_options::overwrite_existing, ec);
        return ec ? -1 : 1;
    }
    if (c == "heap") {
        s_heap_base = (size_t)atol(arg);
        return 1;
    }
    if (c == "fakemusic") {
        jx::sound::music_play("/sd/music/fake.mp3");
        return 1;
    }
    if (c == "hold") {
        char k[16] = "";
        int ms = 0;
        if (sscanf(arg, "%15s %d", k, &ms) != 2 || !key_base(k) || !s_rt) return -1;
        s_rt->hold(key_base(k), (uint32_t)ms);
        return 1;
    }
    if (c == "luaumem") {   // what the VM holds right after open(), per library set
        static const struct { const char *n; uint32_t libs; } sets[] = {
            {"base only", 0}, {"+table", jx::luau::LIB_TABLE}, {"+string", jx::luau::LIB_STRING},
            {"+math", jx::luau::LIB_MATH}, {"+coroutine", jx::luau::LIB_COROUTINE}, {"+bit32", jx::luau::LIB_BIT32},
            {"+vector", jx::luau::LIB_VECTOR}, {"LIB_GAME", jx::luau::LIB_GAME},
            {"table+string+math", jx::luau::LIB_TABLE | jx::luau::LIB_STRING | jx::luau::LIB_MATH}};
        for (auto &st : sets) {
            jx::luau::Vm vm;
            jx::luau::Config cfg;
            cfg.budget = 200 * 1024;
            cfg.libs = st.libs;
            vm.open(cfg);
            printf("[luaumem] %-20s %6u B\n", st.n, (unsigned)vm.mem().cur);
        }
        return 1;
    }
    if (c == "gametp") {   // gametp ball portal | gametp ball mesh:gem  (test shortcut: put an object on another)
        char who[48] = "", target[48] = "";
        if (!s_rt || sscanf(arg, "%47s %47s", who, target) != 2) return -1;
        jx::g3d::Scene &sc = s_rt->scene_;
        int a = sc.find_object(who), t = -1;
        if (!strncmp(target, "mesh:", 5)) {
            for (int i = 0; i < sc.object_count() && t < 0; ++i) {
                const jx::g3d::Object &o = sc.object(i);
                if (!(o.flags & jx::g3d::OBJ_FREE) && o.mesh < sc.mesh_count() && !strcmp(sc.name(sc.mesh(o.mesh).name), target + 5))
                    t = i;
            }
        } else {
            t = sc.find_object(target);
        }
        if (a < 0 || t < 0) {
            printf("[gametp] %s -> %s: not found\n", who, target);
            return 1;
        }
        sc.object(a).pos.x = sc.object(t).pos.x;
        sc.object(a).pos.z = sc.object(t).pos.z;
        return 1;
    }
    if (c == "gamepos") {
        int a = s_rt ? s_rt->scene_.find_object(arg) : -1;
        if (a < 0) return -1;
        const jx::g3d::Vec3 &p = s_rt->scene_.object(a).pos;
        printf("[gamepos] %s %.2f %.2f %.2f\n", arg, p.x, p.y, p.z);
        return 1;
    }
    if (c == "luauproto") {   // what a bytecode file costs once loaded (functions, constants, line info), not run
        std::string path = std::string(SIM_DEMO_DIR) + "/" + arg;
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return -1;
        std::string buf;
        char tmp[4096];
        size_t n;
        while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf.append(tmp, n);
        fclose(f);
        jx::luau::Vm vm;
        jx::luau::Config cfg;
        cfg.budget = 200 * 1024;
        cfg.libs = kLuauLibs;
        vm.open(cfg);
        vm.gc();
        size_t before = vm.mem().cur;
        int st = luau_load(vm.script(), "=x", buf.data(), buf.size(), 0);
        vm.gc();
        printf("[luauproto] %s: %zu B bytecode -> %u B in the VM (status %d)\n", arg, buf.size(),
               (unsigned)(vm.mem().cur - before), st);
        return 1;
    }
    if (c == "gamestat") {
        print_stats();
        return 1;
    }
    return 0;
}

int sim_game_expect(const char *arg)
{
    char what[16] = "", a1[200] = "";
    sscanf(arg, "%15s %199[^\n]", what, a1);
    std::string w = what;
    if (w == "game") return !strcmp(state_name(), a1) ? 1 : 0;
    if (w == "gamemsg") return strstr(s_rt ? s_rt->message() : s_last_msg, a1) ? 1 : 0;
    if (w == "gameprint") return strstr(s_last_print, a1) ? 1 : 0;
    if (w == "beep") {
        char want[32];
        snprintf(want, sizeof want, "tone %s ", a1);
        return !strncmp(sim_last_sound(), want, strlen(want)) ? 1 : 0;
    }
    if (w == "luau0") return s_any && !s_rt && s_ended_clean ? 1 : 0;
    return -1;
}
