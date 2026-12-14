# JANUS progress log

Read this first in a new session. Design: docs/ARCHITECTURE.md.

## Rules from the user (do not break)
- Only the lead session uses the serial port (COM7) and flashes the device.
- Never format the microSD card or delete the user's files without asking.
- Never burn eFuses, never enable secure boot or flash encryption.
- If download mode is needed: ask the user to switch the device OFF, hold G0, and plug USB back in.
- Wait for the user's OK after phase 1. After that, keep going, commit after each working step, and report what to check at the end of each phase.
- Be honest about anything that cannot work or will be slow.

## Device
- Cardputer **ADV** (TCA8418 0x34, ES8311 0x18, BMI270 0x69 on I2C G8/G9), ESP32-S3FN8 rev v0.2, 8 MB flash, no PSRAM.
- COM7 = native USB-Serial-JTAG (303A:1001). esptool auto-reset works.
- Long esptool reads stall on this USB link ("serial data stream stopped"), so read in 512 KB chunks.

## Backup (DONE 2026-12-12)
- `backup/cardputer-original-full-flash-2026-12-12.bin` is the full 8 MB image, verified on-chip with `esptool verify-flash` (digest matched).
- SHA256 B4059C7802FB775A24541CF1F4700D0EFBAF8FE8F9A58B8DE12842797A120BE0
- Original firmware: "Pocket Full 0.3.0", a Bruce derivative built with Arduino on IDF v5.5.4 (15 Jul 2026). Layout: nvs 0x9000, factory 0x10000 (4.9 MB), spiffs 0x4F0000 (3 MB), coredump 0x7F0000. No source available.
- Restore:
  `esptool --port COM7 --chip esp32s3 write-flash 0x0 C:\Janus\backup\cardputer-original-full-flash-2026-12-12.bin`

## Toolchain
- ESP-IDF v5.5.6 at C:\Espressif\esp-idf-v5.5.6 (tools in %USERPROFILE%\.espressif)
- Reference sources (not ours): C:\Janus\ref\M5Unified, C:\Janus\ref\M5GFX

## How to build / flash / test (lead)
- Build from PowerShell only (idf.py refuses Git Bash): `powershell -ExecutionPolicy Bypass -File tools\fw.ps1 build menu school studio`
- Flash: `tools\fw.ps1 flash menu` (menu = bootloader + partition table + factory app), `flash school` (0x190000), `flash studio` (0x390000)
- Device tool: `python -I tools/jx.py log 5 --reset | cmd stat | shot out.png --x3 | keys ENTER DOWN | type text`
- Device replay of a simulator script: `python -I tools/replay.py tools/sim/scripts/calc_basic.txt shots/x --app 2`
- PC simulator (UI without the device): `powershell -ExecutionPolicy Bypass -File tools\sim\build.ps1` -> tools/sim/out/*.png
- Never pass --flash-mode qio to esptool: the S3 ROM must load the bootloader in DIO (boot loop otherwise). fw.ps1 uses the build's flash_args.

## Components
- jx_boot (mailbox) + apps/menu/bootloader_components (routing bootloader): DONE, verified (power-on -> menu,
  switch -> target, deep-sleep wake -> the system that slept)
- jx_hal: DONE, verified (display, keys, SD at 20 MHz, battery, audio codec, LED, deep sleep)
- jx_gfx (renderer) + jx_assets (OFL fonts): DONE. Polygon fill rewritten by lead (analytic coverage, 4x faster)
- jx_ui: screen stack/transitions/status bar/themes (lead) + widgets & 39 vector icons (subagent, reviewed).
  Screens are deleted deferred (next step) so a screen may pop itself from key()/update().
- jx_core: settings, clock, Wi-Fi/SNTP, sound (JRT synth, WAV, MP3 via minimp3, 10 original ringtones), alarms,
  console (subagent, reviewed; lead fixed alarm double-ring, saved-network reconnect)
- jx_shell: run loop + frame pacing, power policy (dim -> deep sleep; USB only blanks), alarm ring, night clock,
  power menu (G0 long), fps/prof/bench console commands
- jx_sysapps: Alarms (list + editor + ringtone preview), Settings (Wi-Fi, date/time, display, sound, power, startup,
  about), busy screen (worker task + spinner), "coming in phase N" placeholders
- apps: menu (boot selector), school + studio (carousel homes)
- spikes/luau: Luau 0.750 VM builds for the S3 (~250 KB flash, 38 KB state with 1/2 KB GC pages). Not yet run on
  the device. Decision: Luau (report in spikes/luau/README.md).

## Measured limits (device)
- Heap after boot ~96 KB free (largest block 80 KB). Wi-Fi needs ~50 KB while on; after the first use ESP-IDF keeps
  ~12 KB and the largest free block drops to ~36 KB (driver leftovers, not a leak: repeated scans are stable).
  => allocate big buffers (3D depth buffer, media) BEFORE using Wi-Fi in that session.
- Display push of a full frame = 13.5 ms (SPI 40 MHz, the panel/pins limit). Menus run 43-52 fps full-screen.
- Renderer: polygon 60x60 = 0.56 ms (analytic coverage), AA line 60 px = 0.29 ms, full fill = 0.1 ms.
- Deep sleep timekeeping: internal RC (no 32 kHz crystal on the board), ~0.4% drift measured (3 s / 7.5 min).

## Phase status
- Phase 1 (backup, dual boot, menus, clock, battery, sleep, alarms): DONE (user said "Start Phase 2")
  (verified on device: boot menu 194 ms to first frame, alarm ring + snooze, deep sleep with alarm wake, Wi-Fi scan,
  10-min stress test - see shots/stress_phase1.log). Needs the user to check: keyboard wake from deep sleep,
  speaker sound/volume, night clock brightness, real Wi-Fi join with their password.
- Phase 2 SCHOOL apps: CODE DONE, simulator-tested, ON THE DEVICE (verification in progress, see below).
  - The device "vanishing from USB" was never the user: it deep-sleeps when it thinks no PC is there. While testing,
    ALWAYS `jx.py cmd "set sleep_s 0"` first (and restore 120 + dim_s 30 when done). Console `usb` counts link drops.
  - Device fixes so far (commit ccac601): FAT WL sector 512 + max_files 4 (heap 50 KB -> 111 KB SCHOOL / 117 KB
    STUDIO), one reminders buffer, shell feeds every queued key then draws once (was 1 key/frame -> lost keys),
    key queue 64, reminders set in the past show overdue instead of ringing.
  - tools/replay.py <script> <outdir> --app N replays a simulator script on the device (flow-controlled).
  - Core (lead): /data internal FAT (sys partition is now data/fat, formatted on first mount), jx::timer (+Pomodoro,
    count in core), jx::reminders, next_wake(), RingScreen for alarm/timer/reminder, console `timer`, `rem`, `fs`.
  - Apps (Sonnet builders, reviewed): apps/school/main/{notes,calc,timer,timetable,reminders}_*.cpp.
  - Tests: tools/sim/core_test.ps1 (72 checks), tools/tests/calc_test.ps1 (219 cases), simulator scripts
    tools/sim/scripts/<app>_*.txt via tools/sim/app.ps1 -App <app> -Script <file>.
  - Verified on the device (2026-12-12): heap 111 KB SCHOOL / 117 KB STUDIO, /data mounted (872 KB), calculator
    (incl. 2^40, fractions, sqrt autoclose), notes typing/editing + note survives a reboot (SD janus/notes), timer
    ring, reminder ring, deep sleep -> wake for a reminder straight into SCHOOL, 180/180 injected keys delivered.
  - Idle policy: one "no PC" reading no longer deep-sleeps; the PC must be gone 10 s (power.cpp pc_connected).
    Measured: 6 min idle with sleep_s 15 on USB -> stays awake, 0 glitches. Root cause of the two earlier sleeps
    was not caught (no drop seen in 10 min of watching); the debounce makes a short glitch harmless either way.
  - 10-min stress (4606 random keys, 4 switches): PASS, no crash, heap returns to 110/117 KB (min 57 KB = Wi-Fi scan).
  - Test data was cleared from /data afterwards (console `fs ls`/`fs rm`, rm restricted to /data/ and /sd/janus/).
    Alarm slot 0 (07:00 weekdays, no label) was kept: origin unknown, the user decides. Two stress-made copies removed.
  - Not checked on the device: Pomodoro next phase (25-min phases; covered by core_test + simulator).

- Phase 2 SCHOOL apps: DONE (device-verified, commit bc17af8; user said "ok go start" for phase 3).
- Phase 3 (PC app, file transfer, ringtones, USB drive mode): IN PROGRESS. Plan + protocol: docs/dev/PHASE3_BRIEF.md.
  - DONE + verified: JXL1 link on the device (link_test 84/84 on COM7: put 71 KB/s, get 130 KB/s; linksim 86/86),
    JANUS Link PC app (Rust tests 30 pass, npm 16/16, tsc clean), ringtone editor (commit c7d90d8), Windows NSIS
    installer + Linux AppImage in dist/ (AppImage built in WSL Ubuntu-24.04, smoke-run under xvfb-run only;
    WSLg does not run on this PC). T430 was off: no real-Linux test yet. The Windows installer was
    built but never installed/run.
  - USB drive mode (commit 77ada92): NOT WORKING YET, hidden from the menus (JX_DRIVE_MODE_VISIBLE 0 in jx_boot.h);
    only the link command `drive` / `drive test <s>` opens it. What happened on 2026-12-12/13:
    1. Enumerates fine (D: "JANUS Cardputer SD", FAT32 28.2 GB, write ~857 KB/s, read ~490 KB/s), START HERE ok.
    2. COM7 never came back after leaving: PHY routed back + esp_restart -> no; + 1 s deep sleep -> no. Only a power
       cycle (user switches it off/on) helps. RTC_CNTL_USB_CONF lives in the RTC domain, which both keep.
    3. Writing RTC_CNTL_USB_CONF = 0 at every menu boot KILLED COM7 after a plain esptool flash (the flash reset
       leaves that register non-zero). Removed: boot now touches it only if SW_HW_USB_PHY_SEL && SW_USB_PHY_SEL.
    4. After an eject, Windows sent LOAD and the medium came back -> AutoPlay popped up again and again (the user
       could not type). Fixed: the eject is sticky until drive mode ends.
    5. JANUS-Link-setup.exe copied in drive mode had bytes 1185792..end = 0xFF on the card (read back over the link:
       first 1.18 MB right). Copy-Item had said OK. With retries + CONFIG_TINYUSB_MSC_ASYNC_IO the next copy failed
       after 2.1 s with "The wrong diskette is in the drive" (Windows saw the volume change). Cause unknown.
       Counters drv_wr/drv_wretry/drv_werr/drv_rretry/drv_rerr/drv_elast were saved to NVS at the last ESC:
       read them first (`jx.py cmd "set drv_werr"` etc.).
    6. New exit, BUILT, NOT FLASHED, NOT TESTED: hard_hop() = save clock (NVS clk_hop) + target (NVS hop_to) +
       counters, tud_disconnect, RTC watchdog stage action RESET_RTC (resets the RTC domain like a power cycle).
       The menu boots (bootloader counts it as a crash), finish_hop() clears that and switches to SCHOOL/STUDIO;
       clock::init() puts the time back (+1.2 s) only on RESET_REASON_SYS_RTC_WDT.
    2026-12-13 00:35: user power-cycled; new firmware flashed (boot no longer touches the USB register: COM7 came
    back 1 s after the flash). Counters from the failed copy: drv_wr=12 drv_wretry=6 drv_werr=2 drv_rretry=34690
    drv_rerr=11563 drv_elast=263 (0x107 timeout) -> the card got stuck after a failed multi-block write (sdspi does
    not send Stop Tran on a mid-write error). Fix in 1eda8b7 (lock + Stop Tran + re-init + retry), NOT flashed/tested
    yet: the menu build with it is waiting for the drive-mode test, which is to be the LAST device test of a session
    (if the exit fails, COM7 is gone until the user power-cycles).
  - Installers on the card (JANUS/PC app/): setup.exe replaced over the link and read back IDENTICAL (00:40).
    The AppImage there is an old wrong-size copy; first link upload of it died after 9 min (see 12b4941: a lost ack
    + binary data parsed as console commands restarted the device). Re-upload with the fix running 00:54.
  - Windows installer: silent install for the current user + app start verified (window "JANUS Link", 31 MB), left
    installed (%LOCALAPPDATA%\JANUS Link). tools/test_installer.ps1 (run it outside the sandbox).
- Phase 4 (media player): DONE on the device 2026-12-13 (commits 450b7a6, 8a0909d, 49bea6a). Brief: docs/dev/PHASE4_BRIEF.md.
  - Lead: music API in sound.cpp + mp3_decoder.cpp (pause, seek, length from Xing/VBRI/bitrate, live volume, underrun
    counter), media.cpp tags, console `music play|pause|resume|seek|vol|stop|stat|tags`, shell Config::on_frame
    (STUDIO runs the Media queue from every screen).
  - Builder M (Sonnet): STUDIO Media app (library, now playing, queue, shuffle, repeat, resume offer, power hold) +
    simulator (`tools/sim/app.ps1 -App media -Script tools/sim/scripts/media_*.txt`, 14 scripts) + core_test 126.
  - Builder C (Sonnet): PC Media converter tab (symphonia decode, LAME encode, ID3 tags) - 17bf34e.
  - Device-verified (test files in /sd/janus/test, made by tools/testmedia/make.sh in WSL): lengths exact for CBR,
    VBR+Xing, no-Xing CBR, mono 32 kHz, WAV; tags; seek; pause holds position; 10.55 s of position per 10.55 s wall;
    end -> ended; broken file -> error; next track starts by itself with Media closed (bug found + fixed: an Idle
    between two music voices made the app think an alarm took over); home subtitle "Playing: <title>"; 40-cycle
    play/seek/pause/stop: heap identical (104676); 0 underruns while playing with the UI moving at 128k, 320k/48 kHz
    CBR, V0 VBR (2 at the start of the 48 kHz VBR file). ~58-62 KB heap free while an MP3 plays.
  - Settings on the device: m_vol=1 (quiet tests at night). The user may want it higher: it's the Media volume.
  - The menu now on the device (flashed 01:10) already has the card lock/recovery + hard-hop drive exit; they only
    run in drive mode, which is still untested and hidden.
  - JANUS Link 0.2.0 (with the converter): dist/JANUS-Link-setup.exe (installed over 0.1.0 and run OK 03:22 via
    tools/test_installer.ps1) and dist/JANUS-Link.AppImage (tools/build_appimage.sh in WSL). Uploading both to
    /sd/JANUS/PC app/ over the link 03:25.
  - STUDIO Files app (builder, Sonnet; cad8db9): places, browse, text viewer, play, delete/rename/mkdir behind a
    question. Device: opens, lists, plays through Media (smoke-tested in Media's folder screens).
- Phase 5 (Lab): DONE 2026-12-13 except the Sound meter (commits 2d31c39, 013a2e5). Brief docs/dev/PHASE5_BRIEF.md.
  - jx_lab (STUDIO only): IMU BMI270, mic, IR TX, BLE scanner (NimBLE observer), Grove GPIO/ADC/PWM/I2C. Console
    `lab imu|imuoff|mic|miccheck|ir|irfree|ble start|stop|list|grove|i2c`.
  - Device results: IMU a=(-0.02,-0.01,1.00) g at rest, 24.7 C. BLE 8 devices in 8 s, 53 KB heap while on, all back
    after stop (2 cycles identical). Wi-Fi scan 9 networks in the app. IR frames: NEC 68 ms, NEC+2 rep 281 ms,
    Samsung 61, Sony12 x3 109, Sony20 120, RC5 24 ms (no receiver on board: reception unverified - phone camera
    can show the LED). Grove out read-back OK; ADC on a free pin 3135 mV (port pull-ups).
  - Heap: idle STUDIO 104.7 KB before BT -> 69.8 KB with BT -> 92.7 KB after BT_CTRL_RUN_IN_FLASH_ONLY + scanner-only
    controller + lazy I2S RX. First Wi-Fi use costs ~9.5 KB once (82 KB after, largest block 32 KB, stable over 4
    scans + 2 BLE cycles). Music after Wi-Fi/BLE OK (320 kbps, 40 KB free while playing).
  - MIC NOT WORKING: with an RX-only master channel the data are stable but only +-1 LSB at every PGA gain
    (0..30 dB), left and right slot alike; full duplex gave misframed data (0/-1 or bit-shifted with DC).
    Tried: M5Unified's register set, esp-codec-dev's (reset, REG10/11 references, 16-bit ADC SDP), both slots.
    `lab miccheck <hz> <vol> <gain>` (needs JANUS_MIC_DUPLEX=1 to play the tone) and register dump are there.
    04:20 with RX-only + M5Unified's exact register set (now the default; JANUS_MIC_INIT_FULL=1 = esp-codec-dev set):
    the level follows the PGA gain on a fresh boot (0 dB -100 dBFS ... 30 dB -27 dBFS) but drifts between runs
    (0 dB later read -40 dBFS, 6 dB jumps at a fixed gain, DC offsets of 100-350 despite DC cancel). A silent room
    should not read -40 dBFS at 0 dB: probably not acoustic. Needs a controlled sound (someone talking / a phone
    playing a tone next to it) and maybe a spectrum (50 Hz hum?) before the Sound meter can be trusted.
    Next idea: check the ADV schematic for the mic wiring (MIC1P/N vs MIC2, bias, an enable pin on the TCA8418?).
    Sound meter hidden on the device (lab_common.cpp, JANUS_LAB_SOUND); simulator keeps it.
  - IDF's app size check used the smallest app slot (menu 1.5 MB): jx_boot/project_include.cmake now checks each
    app against its own slot (JANUS_APP_SUBTYPE set in apps/<app>/CMakeLists.txt). STUDIO 1.47 MB of 3.5 MB.
  - Two esptool flashes of STUDIO died mid-way ("No more data to read from the serial port"); the bootloader fell
    back to SCHOOL, a plain retry worked both times.
- Phase 6 (3D engine, Luau, editor): STARTED 04:20. Brief docs/dev/PHASE6_BRIEF.md. Luau cloned to ref/luau @ d87dca3.
  Task A (Opus) Luau fit test, Task B (Opus) 3D engine core, running in parallel.
  - 2026-12-13 night: the PC was switched off at ~05:00 with sleep_s=0 set for tests: the Cardputer ran flat and lost
    the clock. Settings restored 10:53. Builders resumed from their transcripts.
  - Task A DONE (d60945c): components/jx_luau = Luau VM (ref/luau, gitignored: the build prints the clone command).
    lmem.cpp is copied at build time with 512 B/1 KB/128 B pages (stock 16/32 KB pages cost 254 KB per state);
    jx_luau.cpp reaches into lstate.h/lgc.h to pace the GC from the allocator (no emergency GC in Luau).
    Device: `luau mem` open 30.8 KB (base, coroutine, table, string, math, bit32, vector); fib(25) 609 ms;
    gc_stress 939 ms peak 39.5 KB; tables test peak 47.5 KB of 48; errors with file:line; time limit and OOM clean;
    leak 0; native stack peak 5.1 of 12 KB. STUDIO +317 KB flash (1.85 MB of 3.5). Bytecode is trusted input:
    the game package needs a CRC. PC compiler: tools/luau/build.ps1 (cmake from ESP-IDF + VS 2022 Build Tools).
    Verdict: Luau fits (no Lua fallback needed), but scripts get ~17 KB of their own at a 48 KB budget.
  - Task B DONE: components/jx_3d (banded 16-bit depth, flat shading, fog, near clip, .j3d v1 with CRC, fuzzed
    loader). Device `g3d bench`: 675 of 1252 triangles drawn in 11.6 ms (86 fps render only; geometry 2.8, raster
    8.8 ms), band_h 14 + max_tris 800: 12.8 ms, renderer 23.6 KB + scene 10.2 KB. Display push of a full frame is
    ~13 ms (40 MHz SPI, one framebuffer): Task C adds a per-band push hook so pushing overlaps rendering.
    STUDIO 1.83 MB of 3.5 MB with Luau + 3D.
  - Task D (PC editor) committed: Games tab (three.js scene editor, CodeMirror script editor, Luau compiler in
    build.rs from ref/luau, projects in Documents/JANUS Games, send). .j3d export in progress (same builder).
  - Task C DONE (game runtime): STUDIO Games / Code / 3D. The framebuffer (64.8 KB) is borrowed as the game arena
    (the session runs under the frame lock, nothing else draws), 9-row bands pushed from ping-pong buffers.
    Device: Glowmaze 43 fps (33 KB heap left), 3D demo 708 tris 42 fps, editor starter game 62 fps; leak 0 on
    quit/error; error screen with file:line; endless update() caught at 250 ms; Code app: ESC stops a script;
    "Stop the music?" dialog; pause menu shows clock + battery. tools/games/e2e_package.ts = editor packaging path.
  - Task D DONE: .j3d export (Rust, checked by the C++ loader), fixed device limits, game.json with CRCs.
  - NEXT (not done): JANUS Link 0.3.0 version bumped but installers NOT rebuilt (npm run tauri build;
    tools/build_appimage.sh in WSL), README phase 6 section, test the real Tauri app's Send button on the device,
    then phase 7 (Scratch, micro:bit). Drive-mode test still pending (last, risky). Settings restored 10:53.
- 2026-12-14 (night): PHASE 7 DONE on branch claude/phase7 (on top of the rename).
  - micro:bit: pc/src/convert/python.ts + microbit.ts (Python -> Luau, one line per line); runtime in C
    (game_mb.cpp, game.json "microbit"): a Luau runtime was 8-9 KB of bytecode = out of memory. mb.open makes only
    the names a program uses. Device (Lite, 80,212 B free): the 3 test programs peak at 43 / 51 / 52 KB of 55 KB.
  - Scratch: pc/src/convert/scratch.ts + zip.ts + raster.ts (costumes drawn by WebView2 at 3/8 scale into a .jsp);
    runtime in C (game_scratch.cpp, "scratch"): the Luau version was 15 KB of bytecode = ~45 KB. Test project
    58 fps on the device, peak 52 of 55 KB. Clones/pen/ask/touching colour/extensions are refused by name.
  - Luau LUAI_MAXSMALLSIZE 128 -> 48: ~3 KB lower peaks for every game.
  - console `shot` no longer hangs the console while a game holds the frame lock (1.5 s timeout).
  - Moth Link 0.3.0 Windows installer built; Send to device clicked in the real window over CDP
    (WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--remote-debugging-port=9333 + Playwright connect_over_cdp): a micro:bit
    project and an imported .sb3 were sent and ran on the Cardputer.
  - NOT done: AppImage rebuild, mic meter, USB drive test (waits for the owner).
  - Mic re-check (Lite, 2026-12-14 00:40, nobody in the room): three reads in a row gave -29.5, -32.8, -32.8 dBFS
    (dc -336/+244), a minute later -91.6 dBFS (dc 0). A 1 kHz PC beep gave -79 / -76 dBFS. Still drifting between
    runs; meter stays hidden. Needs the owner present for a controlled sound test.
- 2026-12-14: UI SMOOTHNESS + ICONS (branch claude/project-thread-n6snud, on top of PR 5). Built and checked in the
  Linux simulator gallery only; NOT yet run on the device.
  - Animation jump fixed: the shell fed a key and then stepped the UI by the whole idle gap (up to 1 s), so a push,
    pop or carousel move started after a pause finished in its first frame. ui::advance() now spends the idle time
    before the key is fed. The simulator never showed it (it steps keys with dt 0).
  - display_push_changed(): per-row hash (540 B); only changed rows go over SPI (full push every 2 s, and after
    any display_push_rows / display_push_buf, e.g. a game). Device check: `fps` push_us on a list move and idle.
  - Icons: strokes on whole pixels (width-aware snapping, also for the solid style; solid strokes at least 2 px from
    12 px up). Status bar alarm / timer indicators use the icon set instead of hand-drawn blobs.
  - Gallery also renders the Moth (Lite) theme: tools/sim/out/gallery_moth_*.png.
- 2026-12-14 (cloud, no device): REMOTE app (universal IR remote), stacked on the PR 5 polish branch.
  - jx_lab: ir_encode.cpp (platform-free) adds NECext, NEC42(ext), RC5X, RC6, Kaseikyo, RCA, Pioneer to the old six,
    with Flipper .ir address/command meaning; ir.cpp sends any length (heap symbol buffer, 15-bit RMT durations
    split) and ir_send_signal() handles raw buttons and held presses (RC5/RC6 toggle kept). IrProto only appended:
    the Lab IR screen stores its index in settings.
  - Code database: tools/ir/gen_irdb.py -> ir_db_data.cpp from Flipper-IRDB (CC0) commit 677dcea: 280 brands, 775
    models, 7345 codes, ~620 KB flash. Fans/ACs left out (raw-heavy, stateful); they load from /sd/janus/remotes.
  - ir_file.cpp: streaming Flipper .ir reader (BOM, CRLF, 8192 raw timings / 80 buttons max, read only).
  - Remote app (apps/studio/main/remote_*.cpp; on the Lite and STUDIO home screens): My remotes (NVS rm0..rm7),
    Find my TV, Pick a brand, Universal, From microSD, 4-page pad with shortcuts and "TV arrows".
  - Tested: tools/ir/ir_test.cpp 40 checks (hand-worked frames + every DB code encodes); 650 of 652 IRDB TV /
    projector / soundbar files load (2 are malformed); simulator scripts remote_basic/scan/universal/card and all
    lab_* scripts pass (on Linux with small Windows shims, not committed). Firmware not built here (ESP-IDF registry
    blocked): CI builds it. NOT tested on a TV: range, codes, timing all need the device.
  - Follow-up (same branch, PR 7): Roku over Wi-Fi (jx_lab net.cpp: SSDP + one-shot HTTP on lwIP sockets;
    net_util.cpp platform-free parsing / URL encoding / ECP key table, host-tested) and macros (/data/remote/
    macro<N>.txt, recorded from a pad in REC mode). Simulator: remote_roku / remote_macro scripts with a fake LAN
    (lab_stub "roku add", "wifi net ok"). ir_test 52 checks. Not tried on a real Roku.
- 2026-12-14: RAM and CPU savings (branch claude/project-thread-2pl4vz, on top of the polish PR). Built in the cloud
  with ESP-IDF v5.5.6 (menu with esp_tinyusb 3.0.1 from GitHub: the component registry was blocked there).
  NOTHING here has run on a device yet.
  - Static internal RAM (DIRAM = IRAM code + .data + .bss; on the S3 whatever is left becomes heap), from
    `idf.py size`, before -> after:
    | image  | before    | after     | freed    |
    |--------|-----------|-----------|----------|
    | Lite   | 186,855 B | 146,815 B | 40,040 B |
    | STUDIO | 184,935 B | 144,895 B | 40,040 B |
    | SCHOOL | 169,535 B | 137,359 B | 32,176 B |
    | menu   | 172,143 B | 139,975 B | 32,168 B |
    Images grow ~1.5-2 KB of flash each (the code moved out of IRAM).
  - Where it comes from (Lite): Wi-Fi IRAM options off 18.2 KB (libpp + net80211; Wi-Fi only scans and syncs the
    clock), FreeRTOS non-ISR functions in flash 12.4 KB, ring buffer non-ISR functions in flash 1.5 KB, statics only
    the console used (lab mic buffers 2 KB, `lab ble` list 2.5 KB) now heap for the length of the command 4.5 KB,
    BLE device table 2.5 KB now allocated by ble_start() and freed by ble_stop(), alarms load/save share one blob
    (0.75 KB).
  - CPU: the keyboard task woke every 15 ms forever; G0 now has an interrupt too, so it sleeps until a key, the
    autorepeat time, a held G0, or a 250 ms safety poll. power::tick() read dim_s/sleep_s from NVS every frame
    (two flash reads per frame, each stalls both cores): now once a second. CPU: 240 MHz when busy, 80 MHz when both
    cores idle (esp_pm DFS; no light sleep; APB stays 80 MHz) instead of 240 MHz always.
  - New console command `tasks`: bytes of stack each task never used. Use it to right-size stacks (none changed:
    shrinking without device numbers would be a guess).
  - Device checks still to do: `stat` heap after boot (expect ~40 KB more than 80-111 KB), Wi-Fi scan + time sync,
    BLE scan start/stop twice (heap back to the same value), keys: typing, autorepeat, G0 short and long press,
    wake from a dimmed screen, music while using the UI, a game's fps (FreeRTOS calls now run from flash), night
    clock open/close, `tasks` after using music, Lab and a game.
