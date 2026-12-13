// Device-only: console command "g3d" (3D engine bench). Renders into the real framebuffer under the frame lock,
// shows the last frame for a moment, then lets the UI redraw.
//   g3d bench [n=100] [band_h=27] [max_tris=auto]   the standard ~600-visible-triangle scene, n frames
//   g3d file <path.j3d> [n=50]      any scene file (e.g. /sd/janus/games/x/level.j3d)
#if defined(ESP_PLATFORM)
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jx_3d.h"
#include "jx_3d_build.h"
#include "jx_console.h"
#include "jx_hal.h"
#include "jx_ui.h"

namespace jx::g3d {

static uint32_t clock_us() { return (uint32_t)esp_timer_get_time(); }

static void run(Scene &scene, int n, int band_h, int max_tris, const char *what, size_t heap_before)
{
    RenderConfig cfg;
    cfg.band_h = band_h;
    cfg.max_tris = max_tris;
    cfg.clock_us = clock_us;
    Renderer r;
    const char *e = r.init(scene, cfg);
    if (e) {
        console::reply("err renderer: %s", e);
        return;
    }
    size_t heap_after = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    console::frame_lock();
    hal::display_wait();
    Canvas cv(hal::framebuffer(), 240, 135);
    uint32_t geo = 0, ras = 0, tmin = UINT32_MAX, tmax = 0;
    int64_t t0 = esp_timer_get_time();
    Quat base = scene.camera.rot;
    for (int i = 0; i < n; ++i) {
        scene.camera.rot = quat_euler(0.25f * sinf(i * 0.05f), 0, 0) * base;   // sway so the view changes
        int64_t a = esp_timer_get_time();
        r.render(scene, cv);
        uint32_t dt = (uint32_t)(esp_timer_get_time() - a);
        if (dt < tmin) tmin = dt;
        if (dt > tmax) tmax = dt;
        geo += r.stats().us_geometry;
        ras += r.stats().us_raster;
    }
    int64_t total = esp_timer_get_time() - t0;
    scene.camera.rot = base;
    const RenderStats &st = r.stats();
    hal::display_push_rows(0, 135);
    hal::display_wait();
    vTaskDelay(pdMS_TO_TICKS(1500));
    cv.markAllDirty();
    ui::request_redraw();
    console::frame_unlock();
    long avg = (long)(total / (n > 0 ? n : 1));
    console::reply("ok %s frames=%d avg_us=%ld min_us=%lu max_us=%lu geo_us=%lu raster_us=%lu fps=%ld.%ld tris_in=%lu "
                   "drawn=%lu backface=%lu clipped=%lu dropped=%lu px=%lu band_h=%d scene_b=%u render_b=%u heap_used=%u "
                   "heap_free=%u",
                   what, n, avg, (unsigned long)tmin, (unsigned long)tmax, (unsigned long)(geo / (n ? n : 1)),
                   (unsigned long)(ras / (n ? n : 1)), avg ? 1000000L / avg : 0, avg ? (10000000L / avg) % 10 : 0,
                   (unsigned long)st.tris_in, (unsigned long)st.tris_drawn, (unsigned long)st.tris_backface,
                   (unsigned long)st.tris_clipped, (unsigned long)st.tris_dropped, (unsigned long)st.pixels, band_h,
                   (unsigned)scene.memory_bytes(), (unsigned)r.memory_bytes(), (unsigned)(heap_before - heap_after),
                   (unsigned)heap_after);
}

static void cmd_g3d(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "bench")) {
        int n = argc >= 3 ? atoi(argv[2]) : 100;
        int bh = argc >= 4 ? atoi(argv[3]) : 27;
        int mt = argc >= 5 ? atoi(argv[4]) : 0;
        if (n < 1) n = 1;
        if (n > 2000) n = 2000;
        size_t heap0 = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        Scene scene;
        const char *e;
        {
            std::vector<uint8_t> bytes;
            {
                SceneBuilder b;
                build_bench_scene(b);
                bytes = b.write();
            }
            e = scene.load_memory(bytes.data(), bytes.size());
        }
        if (e) {
            console::reply("err scene: %s", e);
            return;
        }
        run(scene, n, bh, mt, "bench", heap0);
    } else if (argc >= 3 && !strcmp(argv[1], "file")) {
        int n = argc >= 4 ? atoi(argv[3]) : 50;
        if (n < 1) n = 1;
        if (n > 2000) n = 2000;
        size_t heap0 = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        Scene scene;
        int64_t t0 = esp_timer_get_time();
        const char *e = scene.load_file(argv[2]);
        if (e) {
            console::reply("err load: %s (offset %lu)", e, (unsigned long)scene.error_offset());
            return;
        }
        console::reply("ok loaded in %ld ms: meshes=%d objects=%d", (long)((esp_timer_get_time() - t0) / 1000),
                       scene.mesh_count(), scene.object_count());
        run(scene, n, 27, 0, "file", heap0);
    } else {
        console::reply("err usage: g3d bench [n] [band_h] [max_tris] | g3d file <path.j3d> [n]");
    }
}

void register_console() { console::add("g3d", "g3d bench [n] [band_h] [max_tris] | g3d file <path.j3d> [n] (3D engine)", cmd_g3d); }

}  // namespace jx::g3d
#endif
