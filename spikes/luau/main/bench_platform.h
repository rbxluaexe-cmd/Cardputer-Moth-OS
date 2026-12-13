// What the portable benchmark (bench.cpp) needs from the platform.
// Implemented by main.cpp on the ESP32-S3 and by spikes/luau_host/harness/host_main.cpp on the PC.
#pragma once
#include <stddef.h>
#include <stdint.h>

uint64_t plat_time_us();
// Returns false when the platform has no meaningful system heap numbers (PC).
bool plat_heap(size_t* free_bytes, size_t* largest_block, size_t* min_ever_free);
// Bytes of native stack never touched by the running task so far (0 if unknown).
size_t plat_stack_unused();
void plat_yield();
const char* plat_name();

// Runs every test, prints the report and the final LUAU_SPIKE line. Returns 0 if all passed.
int bench_run();
extern char g_bench_summary[640]; // the final LUAU_SPIKE line (without newline)
