// PC side of the Luau spike: platform hooks for bench.cpp.
#include "bench_platform.h"

#include <chrono>
#include <stdio.h>

uint64_t plat_time_us()
{
    using namespace std::chrono;
    return uint64_t(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

bool plat_heap(size_t*, size_t*, size_t*)
{
    return false;
}

size_t plat_stack_unused()
{
    return 0;
}

void plat_yield() {}

const char* plat_name()
{
    return sizeof(void*) == 4 ? "PC (Win32, 32-bit pointers like the ESP32-S3)" : "PC (x64)";
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    return bench_run();
}
