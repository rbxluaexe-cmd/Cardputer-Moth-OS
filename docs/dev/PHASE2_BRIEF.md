# Phase 2 brief for app builders (SCHOOL apps)

You are building one app of JANUS, a custom firmware for the M5Stack Cardputer ADV (ESP32-S3, 240x135 colour
screen, 56-key keyboard, no PSRAM, ~96 KB free heap). The lead integrates, builds for the device, flashes and
tests on hardware. **You never use the serial port, never flash, never run tools\fw.ps1, never commit to git.**

## What SCHOOL feels like
Calm, clean, quiet. Paper background, ink text, sage accent, soft rounded cards, gentle motion. Not generic:
it should look designed, with clear hierarchy and generous spacing on a tiny screen. All colours/fonts come from
`jx::ui::theme()` at draw time, so the same code must also look right in the bold STUDIO face (`face studio`
in the simulator): never hard-code colours, use theme fields (bg, surface, text, text_dim, line, accent,
accent2, on_accent, ok, warn, danger) and fonts (f_small, f_body, f_bold, f_title, f_clock, f_mono).

## Read first
- `firmware/apps/school/main/school_apps.h` (your factory + subtitle functions, data locations)
- `firmware/components/jx_ui/include/jx_ui.h`, `jx_widgets.h`, `jx_icons.h` (screens, list, dialogs, text input,
  pickers, helpers like draw_key_hints, draw_progress_bar, draw_switch)
- `firmware/components/jx_gfx/include/jx_gfx.h` (Canvas: AA shapes, text, textClip, fonts)
- `firmware/components/jx_core/include/jx_core.h` (settings, clock, storage, timer, reminders, sound)
- `firmware/components/jx_common/include/jx_keys.h` (KeyEvent, nav_of)
- Style references: `firmware/components/jx_sysapps/alarms_app.cpp` and `settings_app.cpp` (screens built from
  ListScreen + pickers + a custom editor), `jx_ui/widgets/*.cpp`.

## Files you own
Only `firmware/apps/school/main/<app>_*.cpp/.h` (replace the placeholder `<app>_app.cpp`) and
`tools/sim/scripts/<app>_*.txt`. Do not edit anything else (other apps are being written at the same time).
If you need a change in a shared component, describe it in your final report and work around it meanwhile.

## Rules
- Platform-free app code: do NOT include jx_hal.h, FreeRTOS or ESP-IDF headers. Animation time comes from
  `Screen::update(dt_ms)`, wall time from `jx::clock`, files through `jx::storage` (write_atomic, read_all,
  list_dir, ensure_dir, remove...) and plain stdio (fopen/fread) for streaming. No opendir: use list_dir.
- Device compiler is GCC with `-Wall -Wextra` and warnings as errors (format-truncation too): make snprintf
  buffers big enough or use `%.*s`; no unused variables/parameters; no MSVC-only functions in shared code.
- No exceptions, no RTTI, no iostream. Avoid heap churn: allocate in constructors, no allocation per frame.
  Keep an app's RAM under ~20 KB (notes text buffer may use up to 16 KB).
- Draw only inside the `area` rect, relative to area.x/area.y (the status bar is above it unless fullscreen()).
  A frame must draw in well under 8 ms on the device (software renderer: 60x60 AA polygon 0.56 ms, full-screen
  fill 0.1 ms, text is cheap). `animating()` true only while something actually moves; otherwise call
  `invalidate()` when content changes (e.g. once per second for a clock).
- Keys: in menus use `nav_of(e)`: the printed arrows `; . , /` move, Enter = OK, `` ` `` or Backspace = back.
  Where the user types text, use `nav_of(e, true)`: only Fn+arrows (K_UP/K_DOWN/K_LEFT/K_RIGHT) move, Esc
  (Fn+`` ` ``) leaves, Backspace deletes. Shift+arrows page. G0 (side button) is handled by the shell: it pops
  to the home screen, which DELETES your screens, so save in the destructor or leave(), never only on a key.
- Persistence: `storage::write_atomic` (safe against power loss), `storage::read_all`. Any failure (disk full,
  damaged file) shows a clear message; never crash, never lose the user's data silently.
- Empty states are designed screens with a hint of what to do, not a blank list saying "Empty".
- Clock may be invalid after a flat battery (`clock::valid()` false): show "Set the clock first" where time
  matters instead of nonsense dates.
- Strings in the UI: short, friendly, sentence case. Show key hints (draw_key_hints) where keys are not obvious.

## Testing (simulator)
```
powershell -ExecutionPolicy Bypass -File tools\sim\app.ps1 -App <app> -Script tools\sim\scripts\<app>_<name>.txt
```
Script commands are documented at the top of `tools/sim/app_sim.cpp` (open, key, type, wait, shot, face, time,
novalid, nosd, ls, cat, subtitle). Screenshots land in `tools/sim/out/app_<app>_<name>.png` and `_x3.png`;
look at the `_x3` ones with the Read tool and iterate until they look polished in BOTH faces. Cover: first use
(empty), normal use, long text, errors, persistence (leave and reopen with `key ESC` / `open`), studio face.
Fix every compiler warning the simulator build prints for your files.

## Final report (your last message)
Files written; features; key map; data format; what you tested (list scripts + what each shows); known limits;
anything you need from the lead (API changes, bugs found in shared code). Be honest about what is unfinished.
