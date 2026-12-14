# Release notes

Each release has a `## <version>` section; the release workflow copies the section for its tag into the GitHub
release (see `docs/RELEASE.md`).

## 0.3.0

First public release of Moth OS: free, open-source firmware for the M5Stack Cardputer ADV, and its PC companion app,
Moth Link. All seven phases run on the device.

**Files**

- `moth-os-lite-0.3.0.bin`: **Moth OS Lite**, one system with every app on one home screen.
- `moth-os-dualboot-0.3.0.bin`: **dual boot**, a boot menu in front of two systems, SCHOOL (calm, quiet) and STUDIO
  (bold: media, games, code, experiments). USB drive mode exists only in this edition, and is hidden for now.
- `Moth-Link-setup-0.3.0.exe` (Windows, installs for your user only, no admin needed) and `Moth-Link-0.3.0.AppImage`
  (Linux: `chmod +x`, then run it; your user needs to be in the `dialout` group for the serial port).

Flash a `.bin` with `esptool --chip esp32s3 --port <port> write-flash 0x0 <file>.bin`. It never touches the microSD
card. It keeps your notes, timetable and reminders but resets settings (Wi-Fi networks, alarms, time zone) to
their defaults; details in `docs/RELEASE.md`.

**What is in it**

- Phase 1, boot menu and basics: both systems on one boot screen, auto-start after 5 s, switching in about 1 s.
  Clock and battery on every screen, up to 8 alarms that ring in both systems, deep sleep that wakes for alarms,
  night clock, settings (Wi-Fi, date and time, display, sound, power, startup).
- Phase 2, SCHOOL apps: Notes (autosave, about 850 KB of internal storage), Calculator (whole expressions,
  fractions, history), Timer (countdown, stopwatch, Pomodoro), Timetable, Reminders.
- Phase 3, Moth Link: connect over USB, browse and transfer files with CRC checks (upload about 70 KB/s, download
  about 130 KB/s), set the time, take screenshots, write or import ringtones, convert music to MP3s sized for the
  Cardputer.
- Phase 4, media player (STUDIO): MP3 and WAV from the microSD card, tags, seeking, shuffle and repeat, music keeps
  playing in the background.
- Phase 5, Lab and Files (STUDIO): Wi-Fi scanner, Bluetooth LE scanner, IR remote (Samsung, LG, Sony TVs and your own
  codes), motion sensor, Grove pins, I2C scan; a file browser for the card and internal storage.
- Phase 6, games, 3D and code (STUDIO): low-poly 3D games with Luau scripts, a 3D village to fly around (about 42
  fps), compiled Luau scripts; Moth Link has a scene editor, script editor and Send to device.
- Phase 7: Moth Link converts simple Scratch projects and micro:bit MicroPython programs to run on the device.

**Tested on**: a Cardputer ADV (ESP32-S3FN8, 8 MB flash) and Windows 11 Pro. The Linux AppImage was built and
started only in WSL Ubuntu 24.04 on a virtual display, not on a real Linux desktop. Windows 10 and macOS: not tested.

**Not done yet**

- USB drive mode: leaving it did not give the serial port back without switching the Cardputer off and on, and one
  large copy was cut short. It is hidden until it passes on the device; use Moth Link's Files tab.
- Lab Sound meter: the microphone input reads only noise-floor dither at every gain setting, so the meter is hidden.
- Phase 7 has real limits: Scratch clones, the pen, touching a colour and extensions cannot be converted, backdrops
  are one colour, and only small programs fit in memory (`docs/SCRATCH.md`, `docs/MICROBIT.md`).
- The Windows installer was built and Send to device was clicked in the real window; the Linux AppImage has not been
  tried on a real Linux desktop.
