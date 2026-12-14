# Moth OS

<img src="brand/moth-clean.jpg" alt="Moth OS logo" width="360">

Free, open-source firmware for the M5Stack Cardputer ADV, plus a PC companion app, Moth Link. Its working name was
JANUS: you will still see it in the code (`jx_*` components) and in the card folder `/sd/janus/`, which keeps that
name so files already on people's cards stay where they are.

It comes in two editions built from the same apps:

- **Moth OS Lite** (`firmware/apps/moth`): one system with every app below on one home screen, in the Moth look
  (charcoal and ember orange). Flash it with `tools\fw.ps1 build moth` and `tools\fw.ps1 flash moth`.
- **Dual boot**: two separate systems behind a boot menu:
  - **SCHOOL**: calm and quiet. Paper look, thin line icons, soft motion, silent keys by default.
  - **STUDIO**: bold. Workbench look, chunky icons, snappy motion, for experiments, media, games and code.

Both editions keep their settings and notes in the same places, so you can flash one over the other with
`tools\fw.ps1` without losing them. A release `.bin` keeps your notes but resets the settings (`docs/RELEASE.md`). Lite has about 10 KB less free memory than STUDIO (measured: every game and the Bluetooth scanner still run);
USB drive mode exists only in the dual-boot edition for now.

Status: **all 7 phases run on the device** (dual boot, school apps, file transfer, media player, hardware
experiments, 3D engine and Luau games, and phase 7: simple Scratch projects and micro:bit MicroPython programs
converted by Moth Link). See "Not done yet" for what is missing.

## Boot menu and system basics (phase 1)

| Feature | Notes |
|---|---|
| Boot menu | Both faces on one screen, split by a diagonal. First frame about 0.2 s after power-on. Auto-starts the last used (or default) system after 5 s; any key stops the countdown. |
| Two systems | SCHOOL and STUDIO are separate firmware images. Switching restarts into the other one (about 1 s). |
| Clock + battery on every screen | Status bar: time, battery %, charging, alarm bell, Wi-Fi. |
| Alarms | Up to 8, each with time, repeat days, label, ringtone (10 built-in or files on the SD card, previewed as you scroll), snooze, volume, fade-in. They ring in both systems. |
| Deep sleep | Screen, radios and CPU off; only the clock keeps running. An alarm or a key press wakes it, straight back into the system that went to sleep. |
| Night clock | Big dim warm digits, very low backlight, slower CPU. Up/Down change brightness. |
| Settings | Wi-Fi (scan, join with password, saved networks), date and time (internet, manual, time zone, 12/24 h), display, sound, power, startup, customize (boot screen, theme, status light; see `docs/CUSTOMIZE.md`), about. |
| Console tools | `fs ls <dir>`, `fs rm <path>` (only inside Moth OS's own `/data/` and `/sd/janus/`), `timer`, `rem`, `usb`. |
| Time from the PC | Over USB: `python -I tools/jx.py cmd "time set <epoch>"`. Moth Link does this with one click (Device tab). |
| Safety | A missing SD card or Wi-Fi gives a clear message, never a freeze. Slow Wi-Fi work runs in the background with a spinner. A crash restarts into the boot menu with a notice. |

## SCHOOL apps (phase 2)

| App | What it does |
|---|---|
| Notes | Plain-text notes with word wrap, word-by-word moves (Ctrl+arrows), page up/down, autosave. Saved in internal storage (about 850 KB, room for hundreds of notes); a note can be moved to the SD card's `janus/notes/` folder. Your own files on the card are never touched. |
| Calculator | Type a whole expression (`sin(30)+2^3`), result preview as you type, fractions (`3/8 = 0.375 = 3/8`), powers of ten, DEG/RAD, history that survives restarts, a help page of functions. |
| Timer | Countdown with presets or typed time, stopwatch with laps, Pomodoro (focus/short/long break, count per day). It keeps running when you leave the app or switch systems, and rings even after deep sleep. |
| Timetable | A week of lessons with subjects, rooms and colours; "now" and "next" on the home screen. |
| Reminders | To-dos and dated reminders, repeats (daily, weekdays, weekly, monthly), overdue list, snooze. A time set in the past shows as overdue instead of ringing at once. |

Alarm, timer and reminder share one ring screen, and the device wakes from deep sleep for whichever is next.

## PC app: Moth Link (phase 3)

Released installers go on the project's GitHub Releases page; to build them yourself see `AGENTS.md`:
`Moth-Link-setup-<version>.exe` (Windows, installs for your user only, no admin needed) and
`Moth-Link-<version>.AppImage` (Linux: `chmod +x Moth-Link-<version>.AppImage`, then run it; your user needs to be in
the `dialout` group for the serial port). Each release also has both firmware editions as one `.bin` to flash at
`0x0`; how to flash them and what they keep is in `docs/RELEASE.md`.

- **Connect**: plug the Cardputer in, pick its port (only USB ports are listed) and Connect. Shows system, version,
  battery, storage and the time.
- **Files**: browse internal storage (`/data`) and the microSD card (`/sd`), upload, download, rename, new folder,
  delete (asks first). Every transfer is checked with a CRC; an interrupted upload never replaces the old file.
  Speed over USB: upload about 70 KB/s, download about 130 KB/s (the Cardputer's USB is 12 Mbit/s and the card is
  written over SPI, so a 3-minute MP3 takes about a minute to upload).
- **Device tab**: set the Cardputer's time and time zone from the PC, take a screenshot of its screen (save as PNG).
- **Ringtones**: write a melody on a piano roll (saved as a small `.jrt` file the Cardputer plays with its own
  synthesiser), or import a WAV/MP3/FLAC/OGG clip: trim it, it is converted to a 22 kHz mono WAV (max 30 s),
  normalised and faded. Preview on the PC, play on the Cardputer, send to `/sd/janus/ringtones`.

- **Media converter**: drop MP3, WAV, FLAC, OGG or M4A files; they become MP3s sized for the Cardputer ("Small":
  mono 64 kbps, about 0.5 MB a minute, about 7 s of upload per minute of music; "Good": stereo 128 kbps), keep
  their title/artist/album, and go to `/sd/music/<artist>/` on the card, or are saved on the PC.
  The MP3 encoder is LAME (LGPL, see `pc/THIRD_PARTY_NOTICES.md`).

**USB drive mode is not ready.** It shows the card as a normal USB drive, but leaving it did not give the serial
port back without switching the Cardputer off and on, and one large copy was cut short. It is hidden from the
menus until it passes on the device; see `docs/dev/PROGRESS.md`. Use the Files tab meanwhile.

## Media player (STUDIO, phase 4)

STUDIO -> **Media** plays MP3 and WAV files from the microSD card. Put music in a folder named `music` on the card
(the PC app's Media converter sends it there); without one, Media starts at the card's top folder.

- Library: folders first, then tracks; ENTER opens a folder or plays a track, ESC goes back up. The first line offers
  to resume the last track where you stopped.
- Now playing: title / artist / album from the file's tags, a progress bar, elapsed and total time.
  Keys: ENTER or space play/pause, `,` `/` seek 10 s back/forward, `;` `.` volume up/down, `n` next, `p` previous
  (restarts the track in its first 3 s), `s` shuffle, `r` repeat (off / all / one), ESC back to the library.
- The music keeps playing when you leave Media and use the rest of STUDIO; the home screen shows what plays, and
  the next track starts by itself. An alarm stops the music; open Media and press ENTER to carry on.
- The Cardputer does not deep-sleep while music plays (the screen still dims).
- Measured on the device: MP3 at 32-320 kbps (CBR and VBR), mono or stereo, up to 48 kHz; WAV PCM 8/16-bit, 8-48
  kHz. Track length is exact for VBR files with a Xing/Info header and for CBR files, an estimate for VBR files
  without one. Seeking jumps there in well under a second. About 58 KB of memory stays free while an MP3 plays.
- Limits: one small mono speaker (stereo files are mixed down), no FLAC/OGG/AAC on the device (convert them with
  the PC app), file paths up to 159 characters, folders show the first 500 entries.

## Remote (universal IR remote)

**Remote** (on the home screen of Moth OS Lite and STUDIO) turns the Cardputer into a TV remote. Point the top
edge at the device. Full guide: [docs/REMOTE.md](docs/REMOTE.md).
- **Pick a brand**: 280 brands and 775 remote models (TVs, projectors, soundbars, streaming boxes, AV receivers)
  from [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB). Type a letter to jump in the brand list.
- **Find my TV**: sends the TV codes one at a time, most common first (99 power codes); press **Y** when the TV
  reacts and pick your remote from the models that use that code. **A** steps through them on its own.
- **Universal**: sends every known code of one button (power, mute, volume, channel) back to back.
- **The remote**: power, input, volume, channels, arrows and OK, home, back, menu, numbers, colour keys, media keys,
  plus every other button of the model by name. Keyboard shortcuts: `P` power, `M` mute, `=`/`-` volume,
  `]`/`[` channel, `0`-`9`; `N` sends the arrow keys to the TV. Hold a key to keep sending. `S` saves it to
  **My remotes**.
- **Macros**: record a chain of buttons from your saved remotes ("TV on, soundbar on, HDMI 2") and set the pause
  after each; run it with one key.
- **Roku over Wi-Fi**: finds Roku players and Roku TVs on your network, sends keys and types text into search (no
  IR needed; uses a saved Wi-Fi network).
- **From microSD**: Flipper Zero `.ir` files in `/sd/janus/remotes/` (read only), so any remote of the whole
  Flipper-IRDB (air conditioners, fans, LED strips...) or one you recorded with a Flipper works.
- Protocols: NEC, NEC extended, NEC42, Samsung32, Sony SIRC 12/15/20, Philips RC5/RC5X/RC6, Panasonic Kaseikyo,
  RCA, Pioneer and raw recordings. The Cardputer has no IR receiver, so it cannot learn a remote or see whether the
  TV reacted. **Not tested on real TVs or a real Roku yet** (range unknown too).

## Lab and Files (STUDIO, phase 5)

STUDIO -> **Lab** has hardware experiments. Each one starts its hardware when you open it and switches it off again
when you leave.
- **Wi-Fi**: nearby networks with signal, channel and security; TAB shows a channel graph. `r` scans again.
- **Bluetooth**: Bluetooth LE devices nearby (name, maker, signal); ENTER shows details. The ESP32-S3 has Bluetooth
  LE only, so old classic-only devices do not show. Not available while music plays (not enough memory) and never at
  the same time as Wi-Fi.
- **IR remote**: Samsung, LG and Sony TV buttons plus your own codes in any protocol the Remote app knows. Point
  the top of the Cardputer at the TV. The Cardputer has no IR receiver, so it cannot learn remotes. For every
  brand, use the **Remote** app.
- **Motion**: tilt (bubble level), acceleration, rotation and chip temperature from the BMI270 sensor.
- **Grove pins**: G1/G2 as input, output, analog (mV) or PWM. **3.3 V only.** The port reads about 3.1 V with
  nothing connected.
- **I2C scan**: finds chips plugged into the Grove port and names the usual ones.
- The **Sound meter** is built but hidden: the microphone does not give a real signal yet (see "Not done yet").

STUDIO -> **Files** browses the microSD card and the internal storage: text viewer, play MP3/WAV, info card,
rename (`r`), new folder (`m`) and delete (`d`, always asks first; folders only when empty).

## Games, 3D and Code (STUDIO, phase 6)

- **Games**: runs games from `/sd/janus/games/<name>/` (a low-poly 3D scene plus Luau scripts). ESC pauses
  (Resume / Restart / Quit). The demo game is in `tools/demo_games/glowmaze`.
- **3D**: a built-in low-poly village to fly around (about 42 fps, 708 triangles).
- **Code**: runs compiled Luau scripts from `/sd/janus/code`; ESC stops one.
- **Moth Link -> Games**: scene editor, script editor and Send to device. Script API: `docs/GAME_API.md`.

## Controls

| Key | Action |
|---|---|
| `;` `.` `,` `/` (the printed arrows) | Up, down, left, right. Holding Fn works too. |
| Shift + arrow | Page up/down in lists |
| Enter | Open / select / confirm |
| `` ` `` or Backspace | Back |
| Left / Right on a setting | Change its value in place |
| 1-9 on a home screen | Jump to that app |
| G0 (side button), short | Home |
| G0, hold 0.8 s | Power menu: night clock, sleep now, switch system and boot menu (dual boot only), restart |
| Alarm ringing | Enter stops it, any other key snoozes |

## Build and flash (Windows)

Requirements: ESP-IDF v5.5 (v5.5.6 tested; the scripts look in `C:\Espressif\esp-idf-v5.5.6` unless `IDF_PATH` is
set), Python 3 with `esptool` and `pyserial`, and Luau checked out in `ref/luau` (the exact command is in
`AGENTS.md`). The scripts use the port `COM7`; set `MOTH_PORT` (for example `$env:MOTH_PORT = 'COM5'`) or pass
`-Port` to `fw.ps1` if yours is different.

```powershell
powershell -ExecutionPolicy Bypass -File tools\fw.ps1 build menu school studio
powershell -ExecutionPolicy Bypass -File tools\fw.ps1 flash menu school studio
```

`flash menu` writes the bootloader, partition table and boot menu. `school` and `studio` go to their own slots
(0x190000 and 0x390000), so you can update one system without touching the other.
If esptool cannot connect: switch the Cardputer off, hold G0, plug in USB, and try again.

Flash layout (8 MB): boot menu 1.5 MB, SCHOOL 2 MB, STUDIO 3.5 MB, system storage 896 KB, settings (NVS), crash dump.

## Restore the original firmware

Back up your own device before the first flash. A full 8 MB backup (read in 512 KB pieces, because long reads can
stall on the Cardputer's USB link) and a restore look like this:

```powershell
esptool --port COM7 --chip esp32s3 read-flash 0x0 0x800000 my-cardputer-backup.bin
```

```powershell
esptool --port COM7 --chip esp32s3 write-flash 0x0 my-cardputer-backup.bin
```

If the read stalls, read it in pieces (`read-flash 0x0 0x80000 part0.bin`, `read-flash 0x80000 0x80000 part1.bin`,
...) and join them. Restoring does not touch the microSD card. M5Stack's own firmware can also be put back with
M5Burner.

## Honest limits (measured on the device)

- **No clock chip on the board.** Time survives restarts and deep sleep, but not a fully empty battery; then the
  status bar shows `--:--` until you set it (Wi-Fi, PC or manually), and alarms wait for it.
- **Clock drift in deep sleep**: the chip times itself with an internal oscillator (no 32 kHz crystal), measured
  about 0.4 % (roughly 6 minutes a day if it slept all day). Syncing over Wi-Fi or from the PC fixes it.
- **Memory**: about 110 KB free in SCHOOL, about 92 KB in STUDIO, 82 KB in Lite. Wi-Fi uses about 50 KB while on and is switched off after each use.
- **Screen speed**: a full-screen redraw takes 13.5 ms to send to the panel, so animated screens run at 43-52 fps.
- **Deep sleep only on battery.** With USB connected it just turns the screen off, so the PC can still talk to it.

## Tested on

- Device: Cardputer ADV (ESP32-S3FN8 rev 0.2, 8 MB flash, no PSRAM).
- PC: Windows 11 Pro (build tools, flashing, test scripts, Moth Link: installer installed and started).
  Linux: the AppImage was built and started only in WSL Ubuntu 24.04 on a virtual display (xvfb), not on a real
  Linux desktop yet. Windows 10 and macOS: not tested.

## Not done yet

- USB drive mode (see above).
- Lab Sound meter: the ES8311 microphone level follows the gain setting, but it drifts between runs and reads loud
  in a silent room, so the meter is hidden on the device. Needs a test with someone making sound next to it.
- Phase 7 has real limits: Scratch clones, the pen, touching a colour and extensions cannot be converted, backdrops
  are one colour, and only small programs fit in memory (`docs/SCRATCH.md`, `docs/MICROBIT.md`).
- The Moth Link 0.3.0 Windows installer was built and Send to device was clicked in the real window (a micro:bit
  and a Scratch project arrived and ran). The Linux AppImage for 0.3.0 was built in WSL and starts on a
  virtual display; it has not been tried on a real Linux desktop.
See `docs/dev/PROGRESS.md` for the detailed state and `docs/ARCHITECTURE.md` for the design.

## Support the project

Moth OS is free and stays free: no paid features, no locked builds. If it is useful to you and you want to help it
grow (test hardware, the website, time), the **Sponsor** button on the GitHub page will show where (it appears once
the accounts exist, see `docs/FUNDING.md`). Reporting bugs, testing on
other PCs and writing games or apps helps just as much: see [CONTRIBUTING.md](CONTRIBUTING.md).

## Licences

Moth OS: Copyright (C) 2026 rbxluaexe-cmd. Licensed under the GNU Affero General Public License v3.0, see
[LICENSE](LICENSE). Third-party parts keep their own licences:


Fonts: Atkinson Hyperlegible, Chakra Petch and Space Mono (SIL Open Font License). MP3 decoding: minimp3 (CC0).
ESP-IDF and its NimBLE Bluetooth stack: Apache-2.0. BMI270 motion-sensor configuration: Bosch Sensortec SensorAPI
(BSD-3-Clause), taken from M5Unified (MIT), which is also the source of the ES8311 microphone and BMI270 start-up
register values. PC app: see pc/THIRD_PARTY_NOTICES.md (LAME is LGPL and statically linked).
Luau (phase 6): MIT.
IR codes: [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) by its contributors, CC0 1.0 (public domain),
converted by `tools/ir/gen_irdb.py`.
