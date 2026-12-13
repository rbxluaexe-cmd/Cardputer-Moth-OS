# JANUS spike: Luau VM on the ESP32-S3

Feasibility test: run Luau bytecode compiled on the PC on the Cardputer ADV (ESP32-S3FN8, no PSRAM).

## Pinned source

* `third_party/luau` = https://github.com/luau-lang/luau tag **0.750**, commit
  `d87dca357ec377579c12e68651356f7d08fbedfb` (2026-12-11), cloned with `--depth 1`. Left unmodified.
* Bytecode version 14 (`LBC_VERSION_TARGET`). `luau-compile.exe` is built from this same tree, so
  compiler and VM always agree.
* Only `VM/src` + `VM/include` + `Common/include` (headers only) go on the device. `Common/src`,
  `Compiler`, `Ast`, `Bytecode` and `CodeGen` stay on the PC. `VM/src/lperf.cpp` is replaced by
  `components/luau_vm/port/luau_port.cpp` (`lua_clock` from `esp_timer`).

## Layout

| Path | What |
|---|---|
| `components/luau_vm/` | ESP-IDF component. `luau_sources.cmake` is shared with the PC harness: source list, config defines, and a configure-time copy of `lmem.cpp` (`build/.../gen/lmem_paged.cpp`) whose page sizes become macros. |
| `main/bench.cpp` | Portable benchmark (same file runs on the device and on the PC harness). |
| `main/main.cpp` | Device hooks + benchmark task (16 KB stack, core 1). |
| `main/bytecode_blobs.h` | GENERATED: bytecode of `scripts/*.luau`. |
| `scripts/*.luau` | Test scripts. |
| `../luau_host/compile.ps1` | Builds `luau-compile.exe` if missing (MSVC) and regenerates `bytecode_blobs.h` (`-O2 -g1`). |
| `../luau_host/harness/` | Same VM + bench as a 32-bit Windows exe (pointer sizes match the S3), for memory numbers without a device. |

## VM configuration (why)

| Define | Value | Luau default | Reason |
|---|---|---|---|
| `LUA_USE_LONGJMP` | 1 | 0 | errors via setjmp/longjmp; C++ exceptions stay off |
| `LUAI_SMALLPAGESIZE` | 1024 | 16384 | Luau allocates every GC object from per-size-class pages. With stock pages a fresh state takes 254 KB. |
| `LUAI_LARGEPAGESIZE` | 2048 | 32768 | same |
| `LUAI_MAXSMALLSIZE` | 256 | 1024 | objects above 256 B get their own block, so rare sizes do not pin a page each |
| `LUAI_MAXCCALLS` | 20 | 200 | each C->Lua re-entry is ~0.5 KB of native stack (`luau_execute` 176 B, `luaD_rawrunprotected` 128 B incl. jmp_buf, pcall/call glue ~200 B) |
| `LUAI_MAXCALLS` | 1000 | 20000 | Lua call depth; Lua frames live on the heap (runaway recursion peaks at ~92 KB) |
| `LUA_IDSIZE` | 64 | 256 | on-stack chunk-id buffers |
| `LUA_MEMORY_CATEGORIES`, `LUA_UTAG_LIMIT`, `LUA_LUTAG_LIMIT` | 8, 16, 16 | 256, 128, 128 | smaller tables in `global_State` |
| GC goal / stepmul (runtime, `lua_gc`) | 120 / 400 | 200 / 200 | Luau has **no emergency GC**: a failed allocation is "not enough memory" at once, so the collector must stay close behind |

Fast flags: `luau_port_enable_flags()` turns on every `Luau*` flag, which is what `luau-compile` does.

Fresh sandboxed state (`lua_newstate` + `luaL_openlibs` + 2 bindings + `luaL_sandbox`), 32-bit PC harness:

| small/large page, max small size | VM bytes |
|---|---|
| 16K / 32K / 1024 (stock) | 254,296 |
| 4K / 8K / 1024 | 82,192 |
| 2K / 4K / 1024 | 57,496 |
| 1K / 2K / 1024 | 45,968 |
| **1K / 2K / 256 (used)** | **38,384** |
| 1K / 2K / 128 | 36,864 |

## Commands

PC side (Git Bash or PowerShell):

    powershell -NoProfile -ExecutionPolicy Bypass -File C:\Janus\spikes\luau_host\compile.ps1          # add -Build to rebuild luau-compile
    # optional PC run of the same benchmark (32-bit):
    cmake -S C:\Janus\spikes\luau_host\harness -B C:\Janus\spikes\luau_host\build_harness32 -G "Visual Studio 17 2022" -A Win32
    cmake --build C:\Janus\spikes\luau_host\build_harness32 --config Release
    C:\Janus\spikes\luau_host\build_harness32\Release\luau_spike_host.exe

Firmware (PowerShell; idf.py refuses Git Bash):

    powershell -NoProfile -ExecutionPolicy Bypass -File C:\Janus\tools\idf.ps1 -C C:\Janus\spikes\luau -B C:\Janus\spikes\luau\build set-target esp32s3   # once
    powershell -NoProfile -ExecutionPolicy Bypass -File C:\Janus\tools\idf.ps1 -C C:\Janus\spikes\luau -B C:\Janus\spikes\luau\build build

Flashing (lead only). It is a normal standalone project with the default IDF bootloader and the
JANUS partition table; the app goes to `menu` (factory, 0x10000) and is 0x8B220 bytes (~557 KB).

* Whole image (replaces the JANUS custom bootloader and the menu app until they are reflashed):
  `idf.ps1 -C C:\Janus\spikes\luau -B C:\Janus\spikes\luau\build -p COM7 flash monitor`
* App only into the 4 MB `studio` slot (keeps bootloader and menu; needs the JANUS bootloader to boot ota_1):
  `esptool --chip esp32s3 -p COM7 write-flash 0x310000 C:\Janus\spikes\luau\build\janus_luau_spike.bin`

The test starts 2 s after boot, prints one line per test and ends with `LUAU_SPIKE OK ...`
(or `FAIL`), repeated every 10 s. `tables10k` is expected to fail with "not enough memory" on the
device (it needs ~400 KB at peak); that is reported, not counted as a failure.
