// STUDIO Lab: FreeRTOS side of the platform port (the simulator has its own in tools/sim/lab_stub.cpp).
#ifdef ESP_PLATFORM
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jx_hal.h"
#include "lab_common.h"

namespace studio::lab {

namespace {
struct Once { TaskFn fn; void *arg; };
}

struct Loop {
    TaskFn step;
    void *arg;
    std::atomic<bool> stop{false}, done{false};
};

void spawn(TaskFn fn, void *arg, const char *name, uint32_t stack)
{
    Once *o = new Once{fn, arg};
    auto body = [](void *p) {
        Once *o = (Once *)p;
        TaskFn f = o->fn;
        void *a = o->arg;
        delete o;
        f(a);
        vTaskDelete(nullptr);
    };
    if (xTaskCreate(body, name, stack, o, 4, nullptr) != pdPASS) {
        delete o;
        fn(arg);  // no memory for a task: run it here rather than lose the job (the UI waits, nothing else breaks)
    }
}

Loop *loop_start(TaskFn step, void *arg, const char *name, uint32_t stack)
{
    Loop *l = new Loop;
    l->step = step;
    l->arg = arg;
    auto body = [](void *p) {
        Loop *l = (Loop *)p;
        while (!l->stop.load()) l->step(l->arg);
        l->done.store(true);
        vTaskDelete(nullptr);
    };
    if (xTaskCreate(body, name, stack, l, 4, nullptr) != pdPASS) {
        delete l;
        return nullptr;
    }
    return l;
}

void loop_stop(Loop *l)
{
    if (!l) return;
    l->stop.store(true);
    while (!l->done.load()) vTaskDelay(pdMS_TO_TICKS(5));
    delete l;
}

void sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
uint32_t ms() { return jx::hal::millis(); }

}  // namespace studio::lab
#endif
