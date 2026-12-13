// Platform glue for the Luau VM. Replaces VM/src/lperf.cpp (lua_clock).
#include "lua.h"
#include "luau_port.h"
#include "Luau/Common.h"
#include "Luau/ExperimentalFlags.h"

#include <string.h>

#if defined(ESP_PLATFORM)
#include "esp_timer.h"
double lua_clock()
{
    return double(esp_timer_get_time()) * 1e-6;
}
#endif

extern "C" void luau_port_enable_flags(void)
{
    for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag; flag = flag->next)
        if (strncmp(flag->name, "Luau", 4) == 0 && !Luau::isAnalysisFlagExperimental(flag->name))
            flag->value = true;
}
