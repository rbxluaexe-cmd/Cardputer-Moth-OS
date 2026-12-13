// JANUS Luau spike, ESP32-S3 side: platform hooks for bench.cpp and the benchmark task.
#include "bench_platform.h"

#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>

// Native stack for the task that runs the VM. Luau's interpreter loop does not recurse for
// Lua->Lua calls; native depth only grows with C->Lua re-entry (pcall, metamethods, sort
// comparators), capped by LUAI_MAXCCALLS. The report prints the high-water mark.
#define BENCH_TASK_STACK 16384

static const uint32_t kHeapCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

uint64_t plat_time_us()
{
    return uint64_t(esp_timer_get_time());
}

bool plat_heap(size_t* free_bytes, size_t* largest_block, size_t* min_ever_free)
{
    *free_bytes = heap_caps_get_free_size(kHeapCaps);
    *largest_block = heap_caps_get_largest_free_block(kHeapCaps);
    *min_ever_free = heap_caps_get_minimum_free_size(kHeapCaps);
    return true;
}

size_t plat_stack_unused()
{
    return size_t(uxTaskGetStackHighWaterMark(NULL)); // bytes on ESP-IDF
}

void plat_yield()
{
    vTaskDelay(1);
}

const char* plat_name()
{
    return "ESP32-S3 (Cardputer ADV, 240 MHz, no PSRAM)";
}

static void bench_task(void*)
{
    // give the USB-Serial-JTAG console a moment so the monitor sees the start of the report
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    printf("\nchip rev v%d.%d, %d cores, task on core %d, task stack %d B\n", chip.revision / 100, chip.revision % 100, chip.cores,
        xPortGetCoreID(), BENCH_TASK_STACK);

    bench_run();

    printf("bench task: stack %d B, never used %u B => peak native stack use %u B\n", BENCH_TASK_STACK,
        unsigned(uxTaskGetStackHighWaterMark(NULL)), unsigned(BENCH_TASK_STACK - uxTaskGetStackHighWaterMark(NULL)));
    for (;;)
    {
        // repeat the result so it can be caught after opening the monitor late; reset to rerun
        vTaskDelay(pdMS_TO_TICKS(10000));
        printf("%s\n", g_bench_summary);
    }
}

extern "C" void app_main(void)
{
    xTaskCreatePinnedToCore(bench_task, "luau_bench", BENCH_TASK_STACK, NULL, 5, NULL, 1);
}
