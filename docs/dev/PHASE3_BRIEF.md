# Phase 3 brief: PC app, file transfer, ringtones, USB drive mode

Lead: the main session (architect, reviewer, the only one who touches the serial port and flashes the device).
Builders: read this whole file, then only your own section. Never open COM7 or run `fw.ps1 flash`, never run
`tools/jx.py`, `tools/replay.py` or `tools/stress.py` (they use the serial port). Never format, delete or overwrite
anything on the user's microSD card. Do not commit; the lead reviews and commits.

Project: `C:\Janus`. Read `docs/dev/PROGRESS.md`, `docs/ARCHITECTURE.md` first. Device: M5Stack Cardputer ADV (ESP32-S3,
8 MB flash, no PSRAM, ~110 KB free heap). ESP-IDF v5.5.6. Build firmware with
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/fw.ps1 build menu|school|studio` (logs are UTF-16:
read with `iconv -f UTF-16LE -t UTF-8`). Device GCC treats format-truncation as an error.

## What phase 3 delivers

1. **JANUS Link**: the PC app (Tauri v2: Rust + web UI). Windows NSIS installer `.exe` and a Linux AppImage.
   Device tab (info, set the time from the PC, screenshot, open USB drive mode), Files (browse internal storage and
   the SD card, upload, download, rename, new folder, delete with a confirm), Ringtones (editor + audio import),
   Media converter and Game editor tabs that honestly say "phase 4" / "phase 6".
2. **Link protocol** on the device (below), plus the PC simulator speaking the same protocol over TCP so the app can
   be developed and tested without the device.
3. **USB drive mode**: the Cardputer shows its SD card to the PC as a USB drive. The card holds `JANUS/START HERE.txt`
   and `JANUS/PC app/` with the installers.

Honest limits (tell the user, do not hide): over the link, transfers run at USB-serial speed (expect a few hundred
KB/s, measured later by the lead); big files go through USB drive mode instead. In drive mode the serial link is off
(the chip's one USB port is handed to the drive) and the device restarts when you leave it.

## Link protocol "JXL1" (device <-> PC)

Transport: the USB-Serial-JTAG port (a CDC serial port, VID 303A PID 1001, any baud). Text lines end with `\n`
(`\r` ignored). The existing console commands (`stat`, `shot`, `key`, ...) stay as they are.

**Tagged commands.** A protocol command starts with `#<tag> ` where tag is 1..99999 chosen by the PC. Every reply
line for it starts with the same `#<tag> `. That makes ESP-IDF log lines (`I (123) ...`) and other output harmless:
the PC ignores lines that do not start with a tag it is waiting for.

- Final reply: `#<tag> ok <json-or-text>` or `#<tag> err <code> <message>`.
- Data lines before the final reply: `#<tag> + <json>`.
- Error codes: `badarg notfound exists nospace io crc timeout busy nosd denied toolong unknown`.

**Arguments.** Separated by spaces. A path is always in double quotes, with `\"` and `\\` escapes:
`#7 mv "/sd/my notes/a.txt" "/sd/my notes/b.txt"`. Paths are absolute, UTF-8, FAT long names (LFN is on, max 255).
Allowed roots: `/data/...` (internal storage) and `/sd/...` (card). Reject `..` components, empty components and
anything else with `err denied`. Max line length 1024 bytes (`err toolong`).

**Binary frames.** Raw bytes, never base64. While a frame is being sent, nothing else may be printed: route ESP-IDF
log output (`esp_log_set_vprintf`) and `console::reply` through the same output mutex the frame holds, so a log line
waits instead of landing inside the data. Write binary with `usb_serial_jtag_write_bytes` (no newline translation).
CRC is CRC-32 (zlib/IEEE, as in `zlib.crc32`), lower-case hex, 8 digits.

### Commands

| Command | Reply |
|---|---|
| `#1 hello` | `#1 ok {"proto":1,"app":"SCHOOL","ver":"<git>","heap":N,"bat_mv":N,"bat_pct":N,"usb":1,"sd":1,"time":<epoch>,"time_valid":1,"tz":"<posix tz>"}` |
| `#2 ls "<dir>"` | one `#2 + {"n":"name","d":0or1,"s":size,"t":mtime}` per entry, then `#2 ok {"count":N}`. `ls "/"` lists the roots `data` and `sd` (sd only with a card). |
| `#3 df` | `#3 ok {"data":{"free":N,"total":N},"sd":{"free":N,"total":N}}` (`"sd":null` without a card) |
| `#4 get "<path>" <offset> <len>` | `#4 ok bin <n> <crc>` + `\n`, then exactly n raw bytes. n <= len, n <= 32768, n = 0 at end of file. |
| `#5 put "<path>" <size> <crc>` | `#5 ok ready 4096`. The PC then sends the file in chunks of at most 4096 raw bytes and waits for `#5 ack <bytes-so-far>` after each chunk. After the last chunk the device checks size and CRC and answers `#5 ok {"size":N}` or `#5 err crc ...`. Data goes to `<path>.part`, which replaces `<path>` only when complete and correct; a failed or abandoned upload leaves the old file untouched and removes the `.part`. No byte for 3 s: `#5 err timeout`. |
| `#6 rm "<path>"` | removes a file or an empty folder. `#6 ok` |
| `#7 mv "<from>" "<to>"` | rename/move within one root. `err exists` if `<to>` exists. |
| `#8 mkdir "<path>"` | creates the folder (and parents). `ok` also if it already exists. |
| `#9 time <epoch> ["<posix tz>"]` | sets the clock (and the time zone if given), like the console `time set` + `tz`. |
| `#10 play "<ringtone>"` / `#11 stop` | plays a ringtone once (`built-in:dawn` or a file path) / stops sound. |
| `#12 shot` | `#12 ok bin <n> <crc> 240 135` + `\n` + raw RGB565 little-endian, row by row. |
| `#13 drive` | `#13 ok` then the device restarts into USB drive mode (menu app, `JX_BOOTF_USB_DRIVE`). |
| `#14 ring list` | one `#14 + {"key":"built-in:dawn","name":"Dawn"}` per built-in ringtone, then `ok`. |

Concurrency: protocol commands run in the console reader task. File operations must not race the UI: wrap them in
`console::frame_lock()` / `frame_unlock()` per chunk (never across a whole transfer, the UI must keep drawing).

Flow control and speed: raise the USB-Serial-JTAG driver RX buffer to 8 KB (it is 1 KB now). The PC waits for each
`ack`, so at most one chunk is in flight.

## Task A (Opus): device link + simulator link server

Owns: `firmware/components/jx_core/link.cpp`, `link.h`, `link_io.h` (new), small edits to `console.cpp`
(tagged-line hook, quoted-argument tokenizer, RX buffer, log routing) and `jx_core/CMakeLists.txt`;
new `tools/sim/linksim/` (host build) and its CMake target; `tools/tests/link_test.py`.

- Write the protocol logic once in `link.cpp` against a tiny transport interface (`link_io.h`: read bytes with a
  timeout, write bytes, lock/unlock output), so the same code runs on the device (USB-Serial-JTAG) and in the PC
  simulator (a TCP socket on 127.0.0.1:7878, root folder `JX_SIM_ROOT` with `data/` and `sd/` subfolders mapped like
  `jx::storage` already does on the host).
- Use `jx::storage` for file work (it already maps paths on the host). Add what is missing there (directory remove,
  file open for streaming) without breaking existing callers. The 16 KB get/put buffers: static or one shared buffer,
  not per call on the stack (console task stack is 6 KB; raise it if you must, and say so).
- `tools/tests/link_test.py` (Python 3.11, standard library only): a protocol client that runs against linksim:
  hello, ls, df, mkdir, put (small, 0-byte, 300 KB, a name with spaces and accents), get back + compare, mv, rm,
  crc failure (sends a wrong crc: must leave the old file intact), abandoned upload (stops mid-way: old file intact,
  no `.part` left), path escapes (`/sd/../x`, `/etc`, empty) denied, interleaved log lines ignored. Make it accept
  `--port COM7` too, so the lead can run the same test against the device.
- Build all three firmware apps; they must still fit their slots. Report flash and RAM cost.

## Task B (Opus): USB drive mode (menu app)

Owns: `firmware/apps/menu/main/drive_*.cpp|h` (new), edits to `apps/menu/main/main.cpp`, `boot_screen.*`,
`apps/menu/main/CMakeLists.txt`, `apps/menu/main/idf_component.yml` (new), `apps/menu/sdkconfig.defaults`; a
"USB drive" entry for SCHOOL/STUDIO in the shell power menu (`jx_shell/system_screens.cpp`, one item that calls
`jx_boot_switch(JX_APP_MENU, JX_BOOTF_USB_DRIVE, 0)`).

- TinyUSB MSC (component `espressif/esp_tinyusb` via the IDF component manager, only in the menu app) exposing the
  whole microSD card, read and write, as one drive. Use `hal::sd_card_handle()` (sdmmc_card_t over SPI) with
  `sdmmc_read_sectors` / `sdmmc_write_sectors`, or esp_tinyusb's SD-MMC storage if it works with an SPI card.
  Unmount the card from the VFS (`/sd`) before the PC gets it, so the firmware never touches the FAT at the same
  time. Never format, never write anything the PC did not ask for, except the START HERE file below.
- The chip has one USB PHY: starting TinyUSB takes it from the USB-Serial-JTAG console. That is expected. Leaving
  drive mode = `esp_restart()` (which hands the PHY back to the console). Write down in the code what you rely on.
- Before handing the card over (card still mounted): create `/sd/JANUS/` and `/sd/JANUS/PC app/` if missing, and
  write `/sd/JANUS/START HERE.txt` from text compiled into the firmware (the lead supplies it in
  `apps/menu/main/start_here.txt`; use a placeholder until then). Rewrite it only if missing or if its first line
  is the JANUS marker line (so a user's edited copy is left alone).
- Screen (menu app's own look): "USB drive" title, the card size, state (waiting for the PC / connected / reading /
  writing with a small activity light), and the rule "Eject the drive on the PC, then press ESC". ESC while the PC
  still has it mounted (not ejected) asks to confirm first. No card: a clear message and ESC goes back.
  Clock + battery in the status bar like every screen.
- Entry points: boot menu (a key and a visible hint), `JX_BOOTF_USB_DRIVE` at boot, the link `#13 drive` command
  (Task A does the command; you provide the boot path), and the power-menu item in both systems.
- Report: flash cost, what you could not verify without the device (everything USB), and the exact steps the lead
  should test.

## Task C (Sonnet): JANUS Link app (Tauri v2), everything except the Ringtones tab

Owns: `C:\Janus\pc\` (new), except the Ringtones files listed in Task D.

- Tauri v2, Rust backend, front end in TypeScript + Vite, no UI framework. Window about 1100x720, min 900x600.
  The app has its own look: JANUS is two-faced (SCHOOL calm paper, STUDIO bold dark); the PC app is the bridge:
  a clean neutral shell, the device's current system colours as accents. No generic admin-template look.
- Rust: transports `serialport` (auto-pick VID 303A/PID 1001, or a chosen port) and TCP (`sim:127.0.0.1:7878`).
  A reader thread splits lines and binary frames, routes tagged replies, ignores the rest. Commands exposed to the
  front end: list ports, connect, disconnect, hello, ls, df, get_file (device -> local path, progress events),
  put_file (local path -> device, progress events, cancel), rm, mv, mkdir, set_time, play, stop, shot (returns
  PNG bytes), drive, ring_list. Unit tests for the line/frame splitter and the client against a fake transport.
- Set time: one click. Send the PC's UTC epoch and its time zone as a POSIX TZ string: get the IANA name with the
  `iana-time-zone` crate, map it with an embedded IANA->POSIX table (e.g. the MIT-licensed posix_tz_db CSV; keep its
  licence file next to it).
- Tabs: Device, Files (two roots "Internal" and "SD card", breadcrumb, sort, drag & drop upload, progress + speed,
  confirm before delete or overwrite), Ringtones (mount point only: create
  `pc/src/ringtones/index.ts` exporting `mountRingtones(el: HTMLElement, api: DeviceApi)` as a placeholder and
  `pc/src-tauri/src/audio.rs` with `pub fn convert(input: &[u8], opts: &ConvertOpts) -> Result<Vec<u8>, String>`
  returning an error "not yet"; register a `convert_audio` command that calls it; add crates `symphonia` (features
  mp3, wav, flac, ogg/vorbis, pcm), `hound` and `rubato` to Cargo.toml now), Media (says phase 4), Games (phase 6).
  Not connected: a friendly "Plug in your Cardputer" state that lists ports, plus a "Simulator" choice.
- Packaging: `tauri.conf.json` with NSIS (per-user install, no admin) and AppImage targets, product name
  "JANUS Link", identifier `dev.janus.link`, icons generated with `tauri icon` from an SVG you draw (original).
- Must build on Windows with `npm run tauri build` (produces the NSIS installer). Report the exact commands, the
  output paths and sizes. Linux build is the lead's job (WSL), but avoid Windows-only code outside cfg blocks.
- Test against the simulator once `tools/sim/linksim` exists (Task A builds it in parallel); if it is not there yet,
  test against your fake transport and say so.

## Task D (Sonnet, after C): Ringtones tab

Owns: `pc/src/ringtones/**`, `pc/src-tauri/src/audio.rs`. Ask (in your report) for any change elsewhere.

- Device ringtones live in `/sd/janus/ringtones/` as `.jrt` (text, format in
  `firmware/components/jx_core/jrt.h`), `.wav` (PCM 8/16-bit, 8-48 kHz) or `.mp3`.
- JRT editor: a note grid (piano roll) and a text view kept in sync; tempo, wave, envelope, name; preview on the PC
  with WebAudio that copies the device synth (read `firmware/components/jx_core/sound.cpp`: oscillators, envelope
  presets, gain); "Play on device"; save/upload; open the built-in ones (from `jrt.cpp`) as starting points.
- Import audio: WAV/MP3/FLAC/OGG -> trim (waveform with handles), fade in/out, normalise -> mono 16-bit 22050 Hz WAV,
  max 30 s, in Rust (`audio.rs`: symphonia decode, rubato resample, hound encode). Unit tests in Rust.
- List, play on device, delete (with confirm) the files in the ringtones folder.
