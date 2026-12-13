// Thin C shim over luau_compile (luacode.h) for JANUS Link.
// The device VM (firmware/components/jx_luau) turns on every non-experimental "Luau*" fast flag; the compiler
// must run with the same flags or the bytecode could differ (e.g. different opcodes / version).
#include "Luau/Common.h"
#include "Luau/ExperimentalFlags.h"
#include "luacode.h"

#include <mutex>
#include <stdlib.h>
#include <string.h>

static void set_flags_once()
{
    static std::once_flag once;
    std::call_once(once, [] {
        for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag; flag = flag->next)
            if (strncmp(flag->name, "Luau", 4) == 0 && !Luau::isAnalysisFlagExperimental(flag->name))
                flag->value = true;
    });
}

// Compiles `source`. Returns a malloc'd buffer (free with janus_luau_free) of *out_size bytes: bytecode whose first
// byte is the bytecode version, or (first byte 0) an error text "<chunk>:<line>: <message>" after that zero byte.
extern "C" char* janus_luau_compile(const char* source, size_t size, int optimization, int debug, size_t* out_size)
{
    set_flags_once();
    lua_CompileOptions opts = {};
    opts.optimizationLevel = optimization;
    opts.debugLevel = debug;
    return luau_compile(source, size, &opts, out_size);
}

extern "C" void janus_luau_free(char* p)
{
    free(p);
}
