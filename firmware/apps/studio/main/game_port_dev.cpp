// STUDIO game runtime, device side: the game session task, the band output (ping-pong buffers + DMA), the console.
//
// Session: the UI task (inside ui::step, frame lock held) calls run_session(). It borrows the framebuffer as the
// arena, starts the game task on core 1 (static task: its stack and TCB live in the arena too) and waits. While it
// waits it keeps the music queue going (studio::media_service), runs the power policy and ends the game when an alarm,
// the timer or a reminder is due (the shell rings it as soon as run_session returns). The game task reads the
// keyboard itself, runs frames until the game ends, waits for the last DMA push, frees everything and suspends; the
// UI task deletes it, clears the framebuffer and the whole UI is drawn again.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#if defined(ESP_PLATFORM)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "game_port.h"
#include "game_rt.h"
#include "jx_console.h"
#include "jx_core.h"
#include "jx_hal.h"
#include "media_app.h"
#include "jx_lab.h"

namespace studio::game {
using namespace jx;

static const char *TAG = "game";

size_t port_heap_free() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
int port_battery_percent() { return hal::battery_read().percent; }
bool port_imu_start() { return jx::lab::imu_start() == ESP_OK; }
void port_imu_stop() { jx::lab::imu_stop(); }
bool port_imu_read(float a[3], float *temp_c)
{
    jx::lab::Imu m;
    if (!jx::lab::imu_read(&m)) return false;
    a[0] = m.ax;
    a[1] = m.ay;
    a[2] = m.az;
    *temp_c = m.temp_c;
    return true;
}
size_t port_heap_largest() { return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
void port_print(const char *s, size_t n) { ESP_LOGI(TAG, "print: %.*s", (int)n, s); }

namespace {

// ---- what the console can read (a copy: the runtime itself lives in the borrowed framebuffer) -------------------
struct Snapshot {
    bool running;
    char title[48];
    FrameStats fs;
    MemStats ms;
    size_t heap_before, heap_after;   // around the whole session (after: task deleted, everything freed)
    int32_t leak;                     // heap_before - heap_after
    uint32_t sessions;
    char status[16];
    char message[120];
};
Snapshot s_snap;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
std::atomic<uint32_t> s_hold_req{0};      // (key << 16) | ms/10
std::atomic<int> s_shot_req{0};           // 1 = wanted, 2 = being sent, 0 = done

void snap_update(const Runtime &rt, bool running)
{
    FrameStats fs = rt.frame_stats();
    MemStats ms = rt.mem_stats();
    portENTER_CRITICAL(&s_mux);
    s_snap.running = running;
    s_snap.fs = fs;
    s_snap.ms = ms;
    portEXIT_CRITICAL(&s_mux);
}

// ---- band output: two band buffers in the arena, pushed by DMA while the next band renders ----------------------
struct DevOut final : BandOut {
    uint16_t *buf[2];
    bool shot = false;
    uint16_t *band_buffer(int y0, int) override { return buf[(y0 / kBandH) & 1]; }
    void band_done(int y0, int y1, uint16_t *rows) override
    {
        if (shot) {   // `game shot`: stream this band (little-endian RGB565 rows, like the `shot` command)
            uint16_t row[kW];
            for (int y = y0; y < y1; ++y) {
                const uint16_t *r = rows + (size_t)(y - y0) * kW;
                for (int x = 0; x < kW; ++x) row[x] = (uint16_t)((r[x] >> 8) | (r[x] << 8));
                console::blob_chunk(row, sizeof row);
            }
        }
        hal::display_push_buf(y0, y1, rows);   // returns when the previous band's DMA is done
    }
    uint32_t clock_us() override { return (uint32_t)esp_timer_get_time(); }
};

struct Session {
    Launch launch;
    Arena arena;
    Runtime *rt;
    DevOut out;
    volatile bool done;
    Status status;
    char message[200];
};
Session *s_sess = nullptr;   // in the arena

void game_task(void *arg)
{
    Session &S = *(Session *)arg;
    Runtime &rt = *S.rt;
    portENTER_CRITICAL(&s_mux);
    s_snap.running = true;
    portEXIT_CRITICAL(&s_mux);
    if (rt.load(S.launch, S.arena, port_heap_free())) {
        ESP_LOGI(TAG, "%s: loaded, arena %u/%u B (+%u B heap), Luau budget %u B, heap free %u B", S.launch.title,
                 (unsigned)S.arena.used(), (unsigned)S.arena.cap(), (unsigned)S.arena.heap_bytes(),
                 (unsigned)rt.mem_stats().luau_budget, (unsigned)port_heap_free());
        uint32_t last = hal::millis(), last_snap = last;
        bool was_dimmed = false;
        for (;;) {
            KeyEvent e;
            while (hal::key_get(&e, 0)) {
                bool swallow = power::dimmed() && e.down();   // the first key on a dimmed screen only wakes it
                power::activity();
                if (!swallow) rt.key(e);
            }
            if (uint32_t h = s_hold_req.exchange(0)) rt.hold((uint16_t)(h >> 16), (h & 0xFFFF) * 10);
            // the screen dimmed (nobody played for a while): pause, so progress is saved before the device sleeps
            bool dim = power::dimmed();
            if (dim && !was_dimmed && !rt.paused()) {
                KeyEvent esc{};
                esc.key = K_ESC;
                esc.base = '`';
                esc.flags = KF_DOWN;
                rt.key(esc);
            }
            was_dimmed = dim;

            uint32_t now = hal::millis();
            uint32_t t0 = now;
            Status st = rt.step(now - last);
            last = now;
            if (st != Status::Running) break;
            bool shot = s_shot_req.load() == 1;
            if (rt.needs_render() || shot) {
                if (shot) {
                    s_shot_req.store(2);
                    console::blob_begin("SHOT", "240 135 rgb565le");
                    S.out.shot = true;
                }
                rt.render(S.out);
                if (shot) {
                    hal::display_wait();
                    S.out.shot = false;
                    console::blob_end();
                    s_shot_req.store(0);
                }
            }
            rt.note_heap(port_heap_free());
            if (now - last_snap >= 500) {
                last_snap = now;
                snap_update(rt, true);
            }
            // pacing: at most ~60 fps, and always give the idle task of core 1 a tick (task watchdog)
            uint32_t used = hal::millis() - t0;
            vTaskDelay(used < 15 ? pdMS_TO_TICKS(16 - used) : 1);
            if (rt.paused() && !rt.needs_render()) vTaskDelay(pdMS_TO_TICKS(30));
        }
    }
    hal::display_wait();   // the last band buffer is in the arena: let the DMA finish before giving it back
    S.status = rt.status();
    snprintf(S.message, sizeof S.message, "%s", rt.message());
    snap_update(rt, false);
    rt.unload();
    S.done = true;
    vTaskSuspend(nullptr);
}

const char *status_text(Status s)
{
    switch (s) {
        case Status::Running: return "running";
        case Status::Quit: return "quit";
        case Status::Restart: return "restart";
        case Status::Error: return "error";
        case Status::LoadError: return "load-error";
        case Status::Interrupted: return "interrupted";
    }
    return "?";
}

}  // namespace

SessionResult run_session(const Launch &l)
{
    SessionResult res;
    hal::display_wait();
    size_t heap_before = port_heap_free();
    uint8_t *fb = (uint8_t *)hal::framebuffer();

    // Arena layout: [task stack][TCB][Session][Runtime][band 0][band 1][scene][tables][renderer] ... [bytecode, temp]
    Arena arena;
    arena.init(fb, kArenaBytes);
    StackType_t *stack = (StackType_t *)arena.alloc(kTaskStack);
    StaticTask_t *tcb = (StaticTask_t *)arena.alloc(sizeof(StaticTask_t));
    Session *S = new (arena.alloc(sizeof(Session))) Session();
    S->launch = l;
    S->rt = new (arena.alloc(sizeof(Runtime))) Runtime();
    S->out.buf[0] = (uint16_t *)arena.alloc(kBandBytes);
    S->out.buf[1] = (uint16_t *)arena.alloc(kBandBytes);
    S->arena = arena;   // the session's copy hands out the rest
    s_sess = S;
    memset(stack, 0xA5, 64);
    portENTER_CRITICAL(&s_mux);
    memset(&s_snap.fs, 0, sizeof s_snap.fs);
    memset(&s_snap.ms, 0, sizeof s_snap.ms);
    snprintf(s_snap.title, sizeof s_snap.title, "%s", l.title);
    s_snap.heap_before = heap_before;
    s_snap.sessions++;
    snprintf(s_snap.status, sizeof s_snap.status, "running");
    s_snap.message[0] = 0;
    portEXIT_CRITICAL(&s_mux);

    TaskHandle_t h = xTaskCreateStaticPinnedToCore(game_task, "game", kTaskStack, S, 3, stack, tcb, 1);
    uint32_t last = hal::millis();
    bool interrupted = false;
    while (!S->done) {
        vTaskDelay(pdMS_TO_TICKS(40));
        uint32_t now = hal::millis();
        media_service(now - last);   // the music queue keeps going (next track)
        last = now;
        power::tick();
        time_t t = clock::now();
        if (!interrupted && (alarms::due(t) >= 0 || timer::due(t) || reminders::due(t))) {
            interrupted = true;   // the shell rings it right after this returns
            S->rt->interrupt();
        }
    }
    while (eTaskGetState(h) != eSuspended) vTaskDelay(1);
    UBaseType_t stack_free = uxTaskGetStackHighWaterMark(h) * sizeof(StackType_t);
    vTaskDelete(h);
    vTaskDelay(2);
    res.status = S->status;
    snprintf(res.message, sizeof res.message, "%s", S->message);
    MemStats ms_copy = s_snap.ms;
    S->rt->~Runtime();
    s_sess = nullptr;
    memset(fb, 0, kArenaBytes);   // the UI redraws everything (ui::request_redraw by the caller)
    size_t heap_after = port_heap_free();
    portENTER_CRITICAL(&s_mux);
    s_snap.running = false;
    s_snap.ms = ms_copy;
    s_snap.ms.stack_free = stack_free;
    s_snap.ms.heap_exit = heap_after;
    s_snap.heap_after = heap_after;
    s_snap.leak = (int32_t)heap_before - (int32_t)heap_after;
    snprintf(s_snap.status, sizeof s_snap.status, "%s", status_text(res.status));
    snprintf(s_snap.message, sizeof s_snap.message, "%s", res.message);
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "session end: %s; heap %u -> %u B (leak %d), stack free %u B", status_text(res.status),
             (unsigned)heap_before, (unsigned)heap_after, (int)s_snap.leak, (unsigned)stack_free);
    return res;
}

// ---- console ----------------------------------------------------------------------------------------------------
namespace {

void cmd_game(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "stat";
    if (!strcmp(sub, "stat")) {
        Snapshot s;
        portENTER_CRITICAL(&s_mux);
        s = s_snap;
        portEXIT_CRITICAL(&s_mux);
        if (!s.sessions) {
            console::reply("ok game none heap=%u largest=%u", (unsigned)port_heap_free(), (unsigned)port_heap_largest());
            return;
        }
        const FrameStats &f = s.fs;
        const MemStats &m = s.ms;
        console::reply("ok game title=\"%s\" state=%s frames=%lu fps=%lu.%lu frame_us=%lu max_us=%lu script_us=%lu "
                       "geo_us=%lu raster_us=%lu hud_us=%lu push_us=%lu tris=%lu dropped=%lu/%lu",
                       s.title, s.running ? "running" : s.status, (unsigned long)f.frames,
                       (unsigned long)(f.fps_x10 / 10), (unsigned long)(f.fps_x10 % 10), (unsigned long)f.us_frame,
                       (unsigned long)f.us_frame_max, (unsigned long)f.us_script, (unsigned long)f.us_geo,
                       (unsigned long)f.us_raster, (unsigned long)f.us_hud, (unsigned long)f.us_push,
                       (unsigned long)f.tris, (unsigned long)f.tris_dropped, (unsigned long)f.objs_dropped);
        console::reply("ok game-mem heap_before=%u heap_loaded=%u heap_min=%u heap_after=%u leak=%ld arena=%u/%u "
                       "arena_heap=%u scene=%u render=%u luau_budget=%u luau_cur=%u luau_peak=%u stack_free=%u "
                       "heap_now=%u",
                       (unsigned)s.heap_before, (unsigned)m.heap_loaded, (unsigned)m.heap_min,
                       (unsigned)s.heap_after, s.running ? 0L : (long)s.leak, (unsigned)m.arena_used,
                       (unsigned)m.arena_cap, (unsigned)m.arena_heap, (unsigned)m.scene_bytes,
                       (unsigned)m.render_bytes, (unsigned)m.luau_budget, (unsigned)m.luau_cur,
                       (unsigned)m.luau_peak, (unsigned)m.stack_free, (unsigned)port_heap_free());
        if (!s.running && s.message[0]) console::reply("ok game-msg %s", s.message);
        return;
    }
    if (!strcmp(sub, "shot")) {
        if (!s_sess) {
            console::reply("err no game running (use shot)");
            return;
        }
        s_shot_req.store(1);
        for (int i = 0; i < 300 && s_shot_req.load() != 0 && s_sess; ++i) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_shot_req.exchange(0) != 0) console::reply("err game shot timed out");
        return;
    }
    if (!strcmp(sub, "hold") && argc >= 4) {
        if (!s_sess) {
            console::reply("err no game running");
            return;
        }
        const char *k = argv[2];
        uint16_t base = 0;
        if (!strcmp(k, "up")) base = ';';
        else if (!strcmp(k, "down")) base = '.';
        else if (!strcmp(k, "left")) base = ',';
        else if (!strcmp(k, "right")) base = '/';
        else if (!strcmp(k, "space")) base = ' ';
        else if (!strcmp(k, "enter")) base = K_ENTER;
        else if (strlen(k) == 1) base = (uint8_t)k[0];
        long ms = atol(argv[3]);
        if (!base || ms <= 0 || ms > 60000) {
            console::reply("err usage: game hold <key|up|down|left|right|space|enter> <ms 1..60000>");
            return;
        }
        s_hold_req.store(((uint32_t)base << 16) | (uint32_t)(ms / 10 ? ms / 10 : 1));
        console::reply("ok hold %s %ld ms", k, ms);
        return;
    }
    console::reply("err usage: game stat | game shot | game hold <key> <ms>");
}

}  // namespace

void register_console() { console::add("game", "game runtime: game stat | game shot | game hold <key> <ms>", cmd_game); }

}  // namespace studio::game
#endif
