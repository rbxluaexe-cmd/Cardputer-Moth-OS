// Console commands for the Luau VM (device only; the lead wires register_console() into STUDIO's on_ready):
//   luau run <path.luac> [budget_kb=48] [time_ms=10000]
//       runs a bytecode file in a fresh sandboxed VM on its own task (12 KB stack). print() lines come back as
//       "luau> ...". Holding ESC (the ` key) stops the script. Ends with one line:
//       "ok luau status=<ok|error|memory|timeout|stopped|load|file> ms=.. peak=.. open=.. ..." or "err ...".
//   luau mem
//       opens a VM with the default config (48 KB, all libraries), reports what it costs, closes it, checks for leaks.
#include "jx_luau.h"

#if defined(ESP_PLATFORM)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "jx_console.h"
#include "jx_hal.h"

namespace jx::luau {
namespace {
using console::reply;

constexpr uint32_t kStack = 12 * 1024;     // native stack of the script task (see the high-water mark in the reply)
constexpr uint32_t kHeapCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

struct Job {
    char path[128];
    size_t budget;
    uint32_t time_ms;
    SemaphoreHandle_t done;
    uint64_t last_yield_us;
    // results
    bool opened;
    Result open_r;
    Result r;
    size_t vm_open;        // VM bytes after open (state + libraries + script thread)
    size_t sys_open;       // system heap taken by open
    size_t min_free;       // lowest free heap seen while the script ran (approx: sampled in poll)
    size_t vm_after_close;
    uint32_t fails;
    size_t stack_unused;
};

void print_cb(void *, const char *s, size_t n)
{
    reply("luau> %.*s", (int)(n > 240 ? 240 : n), s);
}

// Called by the VM about every 20 ms while the script runs: ESC check + let lower-priority tasks (idle/watchdog) run.
bool poll_cb(void *ud)
{
    Job *j = (Job *)ud;
    size_t fr = heap_caps_get_free_size(kHeapCaps);
    if (fr < j->min_free) j->min_free = fr;
    uint64_t now = now_us();
    if (now - j->last_yield_us > 100000) {
        vTaskDelay(1);
        j->last_yield_us = now_us();
    }
    return hal::key_is_down('`');  // ESC
}

void run_task(void *arg)
{
    Job *j = (Job *)arg;
    {
        Vm vm;
        Config cfg;
        cfg.budget = j->budget;
        cfg.print = print_cb;
        cfg.poll = poll_cb;
        cfg.poll_ud = j;
        cfg.limits.time_ms = j->time_ms;
        size_t h0 = heap_caps_get_free_size(kHeapCaps);
        j->min_free = h0;
        j->last_yield_us = now_us();
        j->opened = vm.open(cfg);
        j->open_r = vm.last();
        if (j->opened) {
            j->vm_open = vm.mem().cur;
            j->sys_open = h0 - heap_caps_get_free_size(kHeapCaps);
            vm.reset_peak();
            j->r = vm.load_file(j->path);
            j->fails = vm.mem().fails;
            vm.close();
            j->vm_after_close = vm.mem().cur;
        }
    }
    j->stack_unused = uxTaskGetStackHighWaterMark(nullptr);
    xSemaphoreGive(j->done);
    vTaskDelete(nullptr);
}

void cmd_run(int argc, char **argv)
{
    if (argc < 3) {
        reply("err usage: luau run <path.luac> [budget_kb] [time_ms]");
        return;
    }
    Job *jp = (Job *)calloc(1, sizeof(Job));  // heap, not .bss: only exists while a run is going
    if (!jp) {
        reply("err no memory");
        return;
    }
    Job &job = *jp;
    snprintf(job.path, sizeof job.path, "%s", argv[2]);
    job.budget = (argc > 3 ? atoi(argv[3]) : 48) * 1024;
    job.time_ms = argc > 4 ? atoi(argv[4]) : 10000;
    if (job.budget < 8 * 1024) job.budget = 8 * 1024;
    job.done = xSemaphoreCreateBinary();
    if (!job.done) {
        free(jp);
        reply("err no memory");
        return;
    }
    size_t free0 = heap_caps_get_free_size(kHeapCaps), largest0 = heap_caps_get_largest_free_block(kHeapCaps);
    // core 0, below the console (5) and the keyboard (12); the UI on core 1 keeps running
    if (xTaskCreatePinnedToCore(run_task, "luau", kStack, &job, 4, nullptr, 0) != pdPASS) {
        vSemaphoreDelete(job.done);
        free(jp);
        reply("err cannot start the luau task (heap %u)", (unsigned)free0);
        return;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    vSemaphoreDelete(job.done);
    vTaskDelay(2);  // let the idle task free the finished task's stack before measuring
    size_t free1 = heap_caps_get_free_size(kHeapCaps);
    if (!job.opened) {
        reply("err luau open: %s (%s) heap=%u largest=%u", job.open_r.message, status_name(job.open_r.status),
              (unsigned)free0, (unsigned)largest0);
        free(jp);
        return;
    }
    if (job.r.message[0]) reply("luau> [%s] %s", status_name(job.r.status), job.r.message);
    reply("ok luau status=%s ms=%.2f peak=%u open=%u budget=%u fails=%u sys_open=%u heap=%u largest=%u "
          "min_during=%u heap_after=%u leak=%u stack_used=%u/%u",
          status_name(job.r.status), job.r.us / 1000.0, (unsigned)job.r.peak, (unsigned)job.vm_open,
          (unsigned)job.budget, (unsigned)job.fails, (unsigned)job.sys_open, (unsigned)free0, (unsigned)largest0,
          (unsigned)job.min_free, (unsigned)free1, (unsigned)job.vm_after_close,
          (unsigned)(kStack - job.stack_unused), (unsigned)kStack);
    free(jp);
}

void cmd_mem()
{
    size_t h0 = heap_caps_get_free_size(kHeapCaps), l0 = heap_caps_get_largest_free_block(kHeapCaps);
    size_t vm_open = 0, sys_open = 0, peak = 0;
    bool ok;
    char msg[160];
    {
        Vm vm;
        Config cfg;
        cfg.print = print_cb;
        ok = vm.open(cfg);
        snprintf(msg, sizeof msg, "%s", vm.last().message);
        if (ok) {
            vm_open = vm.mem().cur;
            peak = vm.mem().peak;
            sys_open = h0 - heap_caps_get_free_size(kHeapCaps);
        }
        vm.close();
        if (vm.mem().cur) snprintf(msg, sizeof msg, "LEAK %u bytes after close", (unsigned)vm.mem().cur);
    }
    size_t h1 = heap_caps_get_free_size(kHeapCaps);
    if (!ok) {
        reply("err luau open: %s heap=%u largest=%u", msg, (unsigned)h0, (unsigned)l0);
        return;
    }
    reply("ok luau open=%u peak_open=%u sys_open=%u budget=%u heap=%u largest=%u heap_after_close=%u %s",
          (unsigned)vm_open, (unsigned)peak, (unsigned)sys_open, 48u * 1024, (unsigned)h0, (unsigned)l0, (unsigned)h1,
          strncmp(msg, "LEAK", 4) == 0 ? msg : "");
}

void cmd_luau(int argc, char **argv)
{
    const char *w = argc > 1 ? argv[1] : "";
    if (!strcmp(w, "run"))
        cmd_run(argc, argv);
    else if (!strcmp(w, "mem"))
        cmd_mem();
    else
        reply("err usage: luau run <path.luac> [budget_kb] [time_ms] | luau mem");
}

}  // namespace

void register_console()
{
    console::add("luau", "luau run <path.luac> [budget_kb] [time_ms] | luau mem (Luau VM)", cmd_luau);
}

}  // namespace jx::luau

#else
namespace jx::luau {
void register_console() {}
}  // namespace jx::luau
#endif
