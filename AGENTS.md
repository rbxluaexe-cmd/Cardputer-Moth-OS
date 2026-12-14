# Moth OS (working name JANUS): handoff for an AI (or person) continuing the work

Custom firmware (dual boot, or the one-system Lite edition) for the M5Stack **Cardputer ADV** (ESP32-S3FN8, 8 MB flash, **no PSRAM**) plus a PC
companion app, **Moth Link** (Tauri: Rust + TypeScript).

## Read in this order
1. This file, then `MOTH.md`: the owner's plan to release this as **Moth OS** (open source, a single-system Lite
   edition first). It decides what to work on next.
2. `docs/dev/PROGRESS.md`: the detailed log. What is done, measured numbers, traps already hit.
3. `docs/ARCHITECTURE.md`: the design. `docs/GAME_API.md`: the Luau API for games.
4. `README.md`: the user-facing description. `docs/dev/PHASE*_BRIEF.md`: what each phase asked for.
   `CONTRIBUTING.md`: rules for outside contributors.

## Layout
| Path | What it is |
|---|---|
| `firmware/apps/menu` | boot menu (factory slot) and the custom routing bootloader |
| `firmware/apps/school` | SCHOOL system |
| `firmware/apps/studio` | STUDIO system: media, files, lab, games, code, 3D |
| `firmware/apps/moth` | Moth OS Lite: one system with the SCHOOL and STUDIO apps |
| `firmware/components/jx_*` | shared code: hal, core, ui, gfx, shell, sysapps, lab, luau, 3d, assets, boot, common |
| `pc/` | Moth Link (`src/` TypeScript, `src-tauri/` Rust) |
| `tools/` | build, flash, device console, simulator, tests |
| `tools/sim` | PC simulator: run and screenshot the UI without the device |
| `site/` | the website, with the browser installer for Moth OS Lite |

## The owner's rules (keep them)
- **Never format the microSD card or delete files on it without asking.**
- **Never burn eFuses; never enable secure boot or flash encryption.**
- Download mode, only if flashing cannot connect: ask the owner to switch the device off, hold G0, plug in USB.
- It is a tiny chip: if something cannot work or will be slow, say so and offer the closest real version.
  Do not fake features. Say which PC systems were actually tested.
- Commit after each working step and say what to check on the device.

## Set up (Windows)
- ESP-IDF v5.5.6 in `C:\Espressif\esp-idf-v5.5.6` (or set `IDF_PATH` / `IDF_TOOLS_PATH`).
- Python 3 with `esptool` and `pyserial`; Node 24; Rust; Visual Studio 2022 Build Tools.
- Luau is not in this repository. From the project folder:

```powershell
git clone https://github.com/luau-lang/luau ref/luau
```

```powershell
git -C ref/luau checkout d87dca357ec377579c12e68651356f7d08fbedfb
```

## Build, test, flash
Build (PowerShell; logs go to `%TEMP%\janus_build_<app>.log`, UTF-16):

```powershell
powershell -ExecutionPolicy Bypass -File tools\fw.ps1 build menu school studio
```

Moth OS Lite is `tools\fw.ps1 build moth` (and `flash moth`).

Tests that need no device. Run the first one first: it builds the Luau compiler the game tests use.

```powershell
powershell -ExecutionPolicy Bypass -File tools\luau\build.ps1 -Test
```

```powershell
powershell -ExecutionPolicy Bypass -File tools\sim\core_test.ps1
```

```powershell
powershell -ExecutionPolicy Bypass -File tools\sim\games.ps1
```

```powershell
powershell -ExecutionPolicy Bypass -File tools\sim\gfx3d.ps1
```

PC app: in `pc/`, run `npm install`, `npm test`, `npx tsc --noEmit`, and `cargo test` in `pc/src-tauri`.
`npm run dev` shows the UI in a browser with a mock device; `npm run tauri build` makes the installer.
The AppImage is built in WSL with `tools/build_appimage.sh`.

With a device on USB (the port is `COM7` unless the `MOTH_PORT` environment variable says otherwise; `fw.ps1`
also takes `-Port`, `jx.py` and `linkcp.py` take `--port`):

```powershell
powershell -ExecutionPolicy Bypass -File tools\fw.ps1 flash menu school studio
```

`python -I tools/jx.py cmd stat`, `shot x.png --x3`, `keys ENTER DOWN` drive the running device;
`tools/linkcp.py` copies files to the card.

## Status (2026-12-13)
All 7 phases run on the device: dual boot, school apps, file transfer, media player, lab tools, the 3D engine
with Luau games, and phase 7 (micro:bit MicroPython and simple Scratch projects converted by Moth Link, with
native runtimes in `game_mb.cpp` / `game_scratch.cpp`: Luau versions of them did not fit in memory).

Open work, most useful first:
1. Publish the 0.3.0 installers as a GitHub release once the owner says so (Windows NSIS built and its Send to device
   clicked in the real window; the AppImage built in WSL and stays running on a virtual display, untested on a desktop).
2. Microphone: readings drift between runs; the Sound meter is hidden until it can be trusted.
3. USB drive mode: hidden. **Read the docs/dev/PROGRESS.md notes before touching it**: a wrong exit leaves the USB port
   dead until the owner power-cycles the device. Never write `RTC_CNTL_USB_CONF` blindly.
4. Phase 7 limits worth lifting: Scratch clones and rotation (sprites only flip left/right); bigger programs (memory).
5. Not tested: real Linux (only WSL), Windows 10, macOS, IR reception (no receiver on board).
6. Remote app (universal IR remote, `docs/REMOTE.md`): never tried on a real TV. Run its "To check on the device"
   list. IR codes come only from CC0 Flipper-IRDB via `tools/ir/gen_irdb.py`; keep other code databases out.

## Website
`site/` is the project website: plain HTML and CSS, no build step, no trackers, no external fonts. Colours are
`theme_moth` from `firmware/components/jx_ui/themes.cpp`. The Install page uses ESP Web Tools (pinned in
`site/install.html`, loaded from unpkg.com) with `site/flash/manifest.json`.

`.github/workflows/pages.yml` builds Moth OS Lite (like CI), then writes two files into `site/flash/`:
`moth-lite-boot.bin` (bootloader + partition table, `merge_bin` of `flash_args` without the app line, at 0x0)
and `moth-lite-app.bin` (at 0x10000), plus `build.txt` (commit and checksums). It is deliberately **not** one
merged image from 0x0: that would fill 0x9000-0xFFFF with 0xFF and wipe the NVS settings on every install.
The manifest sets `new_install_prompt_erase: true` on purpose: with `false`, ESP Web Tools **erases the whole
flash** on a device without Improv (like ours) without asking; with `true` it asks, and the box starts unticked.
Pull requests build and upload the site as an artifact; pushes to `main` (and manual runs) also deploy it.
Never commit the `.bin` files (`site/flash/.gitignore`).

Preview locally: `python -m http.server` in `site/` (the installer needs HTTPS or localhost, and a manifest with
real files next to it). **Once, the owner must set Settings -> Pages -> Source to "GitHub Actions"**, or the
deploy job fails. Not yet done: the site is not live, and installing through it has not been tried on a device.

## Traps
- `idf.py` silently does nothing under Git Bash (`MSYSTEM`); use `tools\fw.ps1`.
- Never pass `--flash-mode qio` to esptool (boot loop).
- Games borrow the 64.8 KB framebuffer as their memory; about 90 KB of heap is free in STUDIO. Measure before
  adding anything that allocates.
- Wi-Fi and Bluetooth never run together, and Wi-Fi refuses to start below 64 KB free.
- Restore device settings after testing: `set sleep_s 120`, `set dim_s 30`. Use `volcap 1` for silent tests.
- With Git Bash, set `MSYS_NO_PATHCONV=1` before passing `/sd/...` paths to the tools.
