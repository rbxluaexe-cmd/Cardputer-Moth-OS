// Platform glue for the Luau VM on ESP32-S3.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Turn on every "Luau*" fast flag, the same thing luau-compile does at startup, so the VM
// runs with the same feature set the PC compiler assumed. Call once before lua_newstate.
void luau_port_enable_flags(void);

#ifdef __cplusplus
}
#endif
