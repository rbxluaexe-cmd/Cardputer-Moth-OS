// Platform glue for jx_luau: a monotonic clock and the heartbeat timer. On the device it also provides lua_clock()
// (os.clock), which ref/luau/VM/src/lperf.cpp would implement with clock() (CPU ticks) there; the simulator compiles
// lperf.cpp instead.
#include "jx_luau.h"
#include "lua.h"

#if defined(ESP_PLATFORM)
#include <stdlib.h>
#include "esp_timer.h"

double lua_clock()
{
    return double(esp_timer_get_time()) * 1e-6;
}

namespace jx::luau {

uint64_t now_us()
{
    return uint64_t(esp_timer_get_time());
}

// esp_timer callbacks run on the esp_timer task; the beat only stores a pointer, so it is short and lock-free.
struct Heartbeat {
    esp_timer_handle_t t;
};

Heartbeat *heartbeat_start(uint32_t period_ms, void (*fn)(void *), void *arg)
{
    Heartbeat *hb = (Heartbeat *)calloc(1, sizeof(Heartbeat));
    if (!hb) return nullptr;
    esp_timer_create_args_t a = {};
    a.callback = fn;
    a.arg = arg;
    a.dispatch_method = ESP_TIMER_TASK;
    a.name = "luau_beat";
    if (esp_timer_create(&a, &hb->t) != ESP_OK) {
        free(hb);
        return nullptr;
    }
    esp_timer_start_periodic(hb->t, uint64_t(period_ms) * 1000);
    return hb;
}

void heartbeat_stop(Heartbeat *hb)
{
    if (!hb) return;
    esp_timer_stop(hb->t);
    esp_timer_delete(hb->t);  // the esp_timer task runs callbacks one at a time; none of ours is left after this
    free(hb);
}

}  // namespace jx::luau

#else
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace jx::luau {

uint64_t now_us()
{
    using namespace std::chrono;
    return uint64_t(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

struct Heartbeat {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    bool quit = false;
};

Heartbeat *heartbeat_start(uint32_t period_ms, void (*fn)(void *), void *arg)
{
    Heartbeat *hb = new Heartbeat;
    hb->th = std::thread([hb, period_ms, fn, arg] {
        std::unique_lock<std::mutex> lk(hb->m);
        while (!hb->cv.wait_for(lk, std::chrono::milliseconds(period_ms), [hb] { return hb->quit; })) fn(arg);
    });
    return hb;
}

void heartbeat_stop(Heartbeat *hb)
{
    if (!hb) return;
    {
        std::lock_guard<std::mutex> lk(hb->m);
        hb->quit = true;
    }
    hb->cv.notify_all();
    hb->th.join();
    delete hb;
}

}  // namespace jx::luau
#endif
