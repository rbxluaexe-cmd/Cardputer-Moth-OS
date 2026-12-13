# Phase 6 brief: 3D engine, Luau scripting, game editor

Spec: "A small low-poly 3D engine. I build scenes and write scripts in the PC app, then send them to the Cardputer.
Scripting in Luau (compile on the PC, run on the device). Test early whether it fits in memory; if it doesn't, use
Lua and tell me." Tiny chip: ESP32-S3 at 240 MHz with an FPU (single precision), 8 MB flash, NO PSRAM. About
90 KB of heap is free in STUDIO when idle (the 240x135 RGB565 framebuffer, 64.8 KB, is already allocated).
STUDIO's flash slot is 3.5 MB (1.5 MB used).

## Game package (made by the PC editor, sent to the card)
`/sd/janus/games/<name>/`:
- `game.json`: `{"name","author","version","start":"<scene>","script":"main.luac"}`
- `<scene>.j3d`: binary scene (format owned by jx_3d, documented in its header): meshes (vertices + triangles +
  per-face RGB565 colour), objects (name, mesh, position/rotation/scale, tags), camera, 1 directional light +
  ambient, sky colour, fog.
- `*.luac`: Luau bytecode compiled on the PC with the SAME Luau commit as the device VM
  (ref/luau @ d87dca357ec377579c12e68651356f7d08fbedfb). `*.luau` sources may sit next to them (not needed).

## Task A (Opus): Luau on the device - fit test first
`firmware/components/jx_luau/` (VM only: ref/luau/VM + Common; no compiler, no codegen on the device).
- Build the VM sources from ref/luau directly (CMake list, no copying of the tree); compile with
  `LUA_USE_LONGJMP=1` (IDF builds with -fno-exceptions), C++17, -Os for the VM if it helps size.
- API (`jx_luau.h`): create a sandboxed state with a custom allocator that enforces a byte budget (default 48 KB)
  and tracks current/peak use; load bytecode from a file (`luau_load`); run with an instruction/time limit
  (interrupt callback, so `while true do end` can't hang the device; ESC must be able to stop a script); print()
  goes to a callback; error messages with line numbers; close frees everything.
- Console (`luau run <path.luac> [budget_kb]`, `luau mem`) registered by a `register_console()` the lead wires.
- PC side: build `luau-compile` from ref/luau with CMake + MSVC (`tools/luau/build.ps1` -> `tools/luau/bin/`);
  `tools/luau/tests/*.luau` (fib, tables/strings/closures, a GC stress loop, an infinite loop, an error) compiled
  to `.luac` by the script.
- Simulator: `tools/sim/luau.cmake` (yours only): a `luau_sim` exe that links the same jx_luau sources and runs a
  .luac with the same budget, printing peak memory + time.
- Measure and report: STUDIO flash growth, RAM after state creation + base libs, peak for each test, fib(25)
  time in the simulator; anything that does not fit. The lead runs the device measurements.
- If the VM cannot fit in ~48 KB of heap for small scripts, say so with numbers and stop (fallback = Lua 5.4).

## Task B (Opus): the 3D engine core
`firmware/components/jx_3d/` - platform-free C++ (no ESP-IDF includes outside an optional bench file), sim-testable.
- Float math (vec3, quat, mat4), meshes with per-face colours, objects with transforms, a camera (fov, near/far).
- Renderer into a `jx::gfx::Canvas` (RGB565, byte-swapped framebuffer - see jx_gfx): transform, near-plane clip,
  backface cull, flat shading (directional + ambient), linear fog to the sky colour, then rasterize.
- No full-screen z-buffer (64.8 KB does not fit next to everything else): rasterize in horizontal bands with a
  band z-buffer (e.g. 240 x 27 x uint16 = 13 KB, 5 bands; band height a constant), triangles binned per band
  after one transform pass. Sub-pixel correct edges, top-left fill rule, no cracks.
- Budget: 30 fps at 240x135 with ~600 visible triangles on the device; all memory allocated at scene load,
  nothing per frame; report bytes per triangle/vertex and the band buffer.
- The `.j3d` binary format (versioned, little-endian, documented in the header) + loader with bounds checks
  (a corrupt file must fail cleanly, never crash).
- Simulator: `tools/sim/gfx3d.cmake` (yours only): a `gfx3d_demo` exe rendering test scenes (cubes, a terrain
  grid, a ~600-triangle scene, objects crossing the near plane, overlapping/intersecting triangles) to PNGs in
  tools/sim/out/, plus a timing number per frame (PC time is only a hint).
- Device bench: `g3d bench` console command (in a separate .cpp, ESP_PLATFORM only) rendering the 600-triangle
  scene N times and reporting ms/frame; `register_console()` for the lead to wire.

## Task C (after A and B): the game runtime in STUDIO
`firmware/apps/studio/main/game_*.cpp`, entry `make_games()` (carousel "Games"; "3D" opens the same runtime on a
built-in demo; "Code" = run a single .luac with a print console).
- Games list = folders in /sd/janus/games with a game.json (name, author; "No games yet: make one in JANUS Link").
- Run: load the start scene (jx_3d) + main.luac (jx_luau), call the script's `start()`, then `update(dt)` every
  frame, render, draw the HUD texts the script asked for, 30 fps target, ESC = pause menu (Resume / Restart /
  Quit). Script errors show file:line and the message, never a crash. All memory freed on exit (heap back to
  where it was: check with `stat`).
- Luau API (documented in docs/GAME_API.md, the same text the PC editor shows):
  `scene.find(name) -> obj`, `obj.x/y/z`, `obj.rx/ry/rz` (degrees), `obj.sx/sy/sz`, `obj.visible`,
  `obj:move(dx,dy,dz)`, `obj:turn(dx,dy,dz)`, `obj.color`, `scene.spawn(meshName,x,y,z) / obj:destroy()`
  (capped pool), `camera.x/y/z/yaw/pitch/fov`, `camera:look_at(x,y,z)`, `input.down(key)/pressed(key)` (letters,
  arrows ; . , /, space, enter), `hud.text(x,y,str,color)`, `hud.bar(...)`, `sound.beep(freq,ms)` /
  `sound.play(path)`, `time.now()`, `math.*`, `collide(a,b)` (AABB), `ray(x,y,z,dx,dy,dz) -> obj, dist`,
  `save.set/get(key, value)` (small, per game). Numbers are floats; colors are 0xRRGGBB.
- Simulator: `-App games` with scripts; a demo game shipped in tools/demo_games/ (e.g. a low-poly maze or a
  ball-on-platform game) compiled with tools/luau.

## Task D (after B; parallel with C): the PC editor tab "Games" in JANUS Link
- Projects in Documents/JANUS Games/<name>/ (game.json, scenes as JSON for the editor + exported .j3d, scripts).
- Scene editor with three.js (MIT): orbit/fly camera, object list, add primitives (cube, plane, ramp, pyramid,
  low-poly cylinder/sphere, terrain grid), import OBJ (triangle limit shown), move/rotate/scale (gizmo + number
  fields), colours per object and per face, sky/fog/light, start camera. Triangle and memory counter with the
  device limits from jx_3d.
- Script editor (CodeMirror 6, MIT) with Luau highlighting and the API reference from docs/GAME_API.md.
- Compile Luau in Rust: build.rs compiles ref/luau Compiler+Ast+Common with the `cc` crate (same commit as the
  device VM, so the bytecode always matches) and calls `luau_compile` (luacode.h). Errors with line numbers.
- Export .j3d with the same format as jx_3d (a Rust writer + a test that the C++ loader in the simulator accepts
  the file), package, and Send to the device over the link (existing put), into /sd/janus/games/<name>/.
- Works in the Windows build and the AppImage.

## Decisions after A and B (lead, 2026-12-13 11:20), binding for C and D
- Device numbers: idle STUDIO heap 89.7 KB (largest block 72 KB). Luau state 30.8 KB to open (48 KB budget = ~17 KB
  for the script). jx_3d bench scene (1252 tris in objects, 675 drawn): 11.6 ms/frame at band_h 27 (34.6 KB renderer)
  and 12.8 ms at band_h 14 + max_tris 800 (23.6 KB); scene 10.2 KB. Display: ST7789 at 40 MHz SPI, a full frame
  (64.8 KB) is ~13 ms of DMA from the ONE framebuffer.
- Limits the editor enforces and the runtime assumes: <= 1600 triangles per scene, <= 800 drawn (renderer max_tris
  800), <= 14 KB scene memory (jx_3d bytes: 12/vertex, 8/triangle, 32/mesh, 52/object + strings), <= 64 objects
  incl. spawn slots, scripts: one main.luac + up to 8 modules, total bytecode <= 24 KB.
- game.json: {"name","author","version":1,"start":"<scene>","script":"main.luac","scenes":["<scene>",...],
  "files":{"main.luac":"<crc32 hex8>","<scene>.j3d":"<crc32 hex8>",...}}. zlib CRC-32. The runtime refuses a game
  whose files are missing or whose CRC does not match ("This game is damaged: send it again from JANUS Link").
- .j3d: exactly the v1 format in jx_3d.h. Identical meshes are written once and shared (dedupe by content).
  Rotation: the editor's yaw/pitch/roll degrees -> quaternion with the same order as jx_3d's quat_euler.

## Rules for every builder
Never use the serial port COM7, never flash, never run tools/jx.py / link tools against a port. No sound. Work
only in C:\Janus. Do not commit. Do not edit other builders' files; the lead wires main.cpp. Device build:
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/fw.ps1 build studio` (log UTF-16; retry if the log
is locked - another builder may be building). Keep core_test and the existing simulator scripts passing.
