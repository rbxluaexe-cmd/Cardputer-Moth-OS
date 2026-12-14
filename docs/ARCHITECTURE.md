# Moth OS architecture

Moth OS is a pocket OS for the **M5Stack Cardputer ADV**. The full edition has two faces: **SCHOOL** (calm) and
**STUDIO** (bold), plus a tiny boot menu that shows both. (Its working name was JANUS, after the two-faced Roman
god; that name is still in the code: `jx_*` components, `JANUS_*` options and the SD card's `janus/` folder.)
Moth OS Lite is one app (`moth`) with both faces' features and no boot menu.

## Hardware (verified 2026-12-12)

Identified from the live device and checked against
https://docs.m5stack.com/en/core/Cardputer-Adv:

* ESP32-S3FN8 (QFN56, rev v0.2) on a Stamp-S3A, 8 MB embedded GD flash (quad),
  **no PSRAM**, 40 MHz crystal.
* An I2C scan on SDA=G8 / SCL=G9 finds 0x18 (ES8311 codec), 0x34 (TCA8418
  keyboard), 0x69 (BMI270 IMU). Only the ADV has these chips, so this is an ADV,
  not an original or v1.1 (those drive a 74HC138 on G8/G9/G11).

| Function | Pins |
|---|---|
| LCD ST7789V2 240x135 | DAT(MOSI) G35, SCK G36, RS(DC) G34, CS G37, RST G33, BL G38 |
| microSD (SPI) | CLK G40, MISO G39, MOSI G14, CS G12 |
| Keyboard TCA8418 | I2C G8/G9 @0x34, INT G11 (active low) |
| Codec ES8311 | I2C @0x18; I2S SCLK G41, LRCK G43, DSDIN (to codec) G42, ASDOUT (from codec) G46; no MCLK pin |
| Amp NS4150B | muted automatically by the 3.5 mm jack |
| IMU BMI270 | I2C @0x69 |
| IR emitter | G44 |
| Battery ADC | G10 |
| Grove (PORT.CUSTOM) | G2 (yellow), G1 (white) |
| EXT 14-pin | G3 G4 G6 G40 G14 G39 G5 G8 G9 G13 G15 |
| G0 button | G0 (also strapping pin for download mode) |

There is no RTC chip. Timekeeping in deep sleep uses the ESP32-S3 RTC timer,
so the clock drifts (measured about 0.4 %, a few minutes per day of sleep) and must be
resynced over Wi-Fi or from the PC app. If the battery runs completely flat,
the time is lost.

## Flash layout (8 MB)

| Name | Type | Offset | Size | Contents |
|---|---|---|---|---|
| bootloader | — | 0x0 | <0x8000 | **custom** 2nd-stage bootloader (boot routing) |
| partition table | — | 0x8000 | 0x1000 | |
| nvs | data/nvs | 0x9000 | 0x5000 | settings, alarms, Wi-Fi (shared by all three apps) |
| otadata | data/ota | 0xE000 | 0x2000 | kept for esp_ota APIs; routing does not use it |
| menu | app/factory | 0x10000 | 1.5 MB | boot menu, USB drive mode, recovery |
| school | app/ota_0 | 0x190000 | 2 MB | SCHOOL system |
| studio | app/ota_1 | 0x390000 | 3.5 MB | STUDIO system |
| sys | data/fat | 0x710000 | 896 KB | internal storage `/data` (FAT + wear levelling): notes, timetable, reminders, calculator; formatted automatically on first use |
| coredump | data/coredump | 0x7F0000 | 64 KB | last crash, shown in the menu |

## Moth OS Lite: one system

`firmware/apps/moth` is the single-system edition: every SCHOOL and STUDIO app in one image, the Moth theme
(charcoal and ember orange, from the logo), and no boot menu. Its `main/CMakeLists.txt` compiles the app files
straight from `apps/school/main` and `apps/studio/main`, so both editions always run the same app code.

- Flash (`firmware/partitions_lite.csv`): `nvs` 0x9000, one 7 MB `factory` app at 0x10000, `sys` (/data) 0x710000,
  coredump 0x7F0000. `nvs` and `sys` are at the same offsets as in the dual-boot layout, so moving between the
  editions keeps settings, notes, timetable and reminders. The standard ESP-IDF bootloader starts the one app;
  deep-sleep wake and restarts land in it too. The boot mailbox still works (`JX_APP_MOTH`).
- Flash with `tools\fw.ps1 flash moth` (bootloader + table + app). To go back to dual boot, flash
  `menu school studio` again.
- Memory (measured 2026-12-13): image 2.0 MB of 7 MB; static RAM +2 KB over STUDIO plus 4 KB more main stack for
  the calculator. Idle heap 82 KB (largest block 69 KB), about 10 KB below STUDIO. Glowmaze 42.7 fps with 26 KB
  left, the editor's starter game 62 fps, Bluetooth scan with 28 KB left, a 128 kbps MP3 with 31 KB left after a
  Wi-Fi scan. No leak after games, Bluetooth or Wi-Fi.
- Not in Lite yet: USB drive mode (it lives in the menu app; the link command `drive` answers `err unsupported` in Lite).

## Dual boot: how a system is chosen

A small mailbox lives in RTC fast memory reserved for this purpose
(`CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC`). It survives software resets and
deep sleep but not power loss. The custom bootloader reads it:

| Reset reason | Boots |
|---|---|
| Power on / brown-out | menu |
| Software reset with a valid `request` | the requested app (request is consumed) |
| Wake from deep sleep | the app recorded in `sleeper` |
| Panic / watchdog | menu, with `crashed = <app that was running>` |
| Anything invalid | menu (fail-safe) |

No flash writes are needed to switch systems, so switching is fast and does
not wear the flash. If a system is broken, the menu still comes up.

## Software layers (ESP-IDF v5.5.6, C++17)

```
firmware/
  components/
    jx_boot   mailbox struct shared with the bootloader (header + tiny API)
    jx_hal    board init, I2C, display (esp_lcd ST7789 + DMA), keyboard
              (TCA8418), audio (I2S + ES8311), battery, backlight, LED, SD,
              power/sleep primitives
    jx_gfx    RGB565 framebuffer canvas: primitives, alpha, 4-bpp AA fonts,
              icons, dirty-rect tracking, screenshot export
    jx_ui     app/screen stack, themes, status bar, widgets, tweens
    jx_core   settings, clock + SNTP, alarms, ringtones, Wi-Fi manager,
              serial console, power manager (idle dim / sleep / night clock)
    jx_shell  start-up, UI loop, alarm checks, idle power, ring screen, night
              clock, power menu
    jx_sysapps  Settings, Alarms and Wi-Fi apps (in every system)
    jx_lab    Lab hardware: IMU, mic, IR, Bluetooth LE, Grove
    jx_luau   Luau VM;  jx_3d  3D engine;  jx_assets  fonts;  jx_common  key codes
  apps/menu     factory app
    bootloader_components/   custom partition selection (built with apps/menu)
  apps/school   ota_0
  apps/studio   ota_1
  apps/moth     Moth OS Lite (its own partition table, standard bootloader)
tools/          PC-side dev tools (screenshot, key injection, asset generators)
```

All the apps link the same components, so the clock, alarms, status bar and
sleep behave the same everywhere; only the theme and the app list differ.

### Rendering

One 240x135 RGB565 framebuffer (64,800 bytes, internal DMA-capable RAM).
Every frame is drawn into it and only the dirty rectangle is pushed to the
panel over SPI at 40 MHz with DMA (a full frame takes about 13 ms). Nothing is
ever drawn straight to the panel, so there is no flicker. A screen that has not
changed pushes nothing. Animations run at 60 fps, and the target is never
below 30 fps.

### Input

The TCA8418 scans the matrix in hardware and queues events in its FIFO. INT
(G11) wakes the keyboard task, so key response does not depend on a polling
rate. Conventions (same as the Cardputer's printed arrows):
`;` up, `.` down, `,` left, `/` right, Enter select, `` ` `` back/escape,
Fn combos for extras. The serial console can inject keys for automated tests.

### Power

* Idle: dim after N s, then sleep after M s (configurable).
* Deep sleep: display, backlight, radios and codec off. Wake sources: RTC timer
  at `jx::next_wake()` (the earliest alarm, countdown timer or reminder), G0 and keyboard INT G11 (both ext1, any low). The TCA8418 stays
  powered and configured, so any key wakes the device.
* Night clock: a separate screen with the backlight at its minimum PWM. It
  redraws once a minute, runs the CPU at 80 MHz with automatic light sleep, and
  keeps radios off.

### Things that ring (phase 2)

Alarms, the countdown timer and reminders all live in jx_core, so both SCHOOL and STUDIO ring them, and the
deep-sleep wake-up is programmed for whichever comes first (`jx::next_wake()`).

* `jx::alarms`: NVS slots + RTC-kept fired/snooze state.
* `jx::timer`: one countdown (or Pomodoro) stored in NVS as an absolute end time; survives app switches,
  restarts and sleep; `clock::set` shifts it so a clock change keeps the remaining time.
* `jx::reminders`: up to 48, in `/data/school/reminders.bin` (written atomically). One-offs that rang stay
  "overdue" until ticked off; repeats (daily, weekdays, weekly, monthly anchored to the original day) move on.
  Anything missed by more than 12 h (device off, flat battery) is not rung late.
* The shell checks once a second (the timer every frame) and opens one `RingScreen` at a time; each source is
  marked as rung before its screen opens, so nothing rings twice.

### Storage

`jx::storage` mounts the internal FAT partition at `/data` (never depends on the microSD card) and gives every
app `write_atomic` (write `.tmp`, then rename; a half-written file is recovered on the next read), `read_all`,
`list_dir`. The microSD card stays at `/sd` and is never formatted.

### PC simulator

`tools/sim` builds jx_gfx + jx_ui + the platform-free parts of jx_core on Windows (MSVC) with stubs for the
device-only parts and a fake clock. `app.ps1 -App <name> -Script <file>` drives a SCHOOL app with a key script
and saves screenshots; `core_test.ps1` runs the timer/reminder/storage tests.

## Look

The Bruce firmware inspired the big-icon carousel and the always-visible status
bar. Everything else (palette, type, icons, motion) is Moth OS's own.

* **Menu** shows both faces at once, split by a diagonal: paper on the left,
  neon on the right. The selected face slides wider.
* **SCHOOL**: paper background, ink-blue text, sage accent, thin 1-px line
  icons, soft rounded cards, calm 180 ms ease-out slides, silent by default.
* **STUDIO**: near-black with a faint grid, hot orange and acid lime accents,
  chunky filled icons in tilted "cartridge" cards, overshoot (back-out) motion,
  sound on.
