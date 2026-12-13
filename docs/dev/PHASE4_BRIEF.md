# Phase 4 brief: media player (lead: Claude, 2026-12-13)

Project `C:\Janus`. Read `docs/dev/PROGRESS.md` (rules!) and `docs/ARCHITECTURE.md` first. Device: Cardputer ADV (ESP32-S3,
no PSRAM, 240x135 screen, ~117 KB free heap in STUDIO). **Builders never use the serial port (COM7), never flash,
never run tools/jx.py / replay.py / stress.py / link_test.py --port.** Only the lead does. Never play sound through
the PC speakers in tests (use silent unit tests; mock audio output).

## What the phase delivers
1. STUDIO **Media** app: browse the microSD card, play MP3 and WAV, pause, seek, next/previous, volume, shuffle,
   repeat, keeps playing while you use the rest of STUDIO, resumes where you stopped.
2. PC app **Media converter** tab: any common audio file -> MP3 sized for the Cardputer, with tags, sent to
   `/sd/music`.

## Core API (lead, already declared in firmware/components/jx_core/include/jx_core.h)
`jx::sound::music_play(path, start_ms, vol)`, `music_pause(bool)`, `music_seek(ms)`, `music_set_volume(v)`,
`music_info()` -> `MusicInfo {state Idle|Loading|Playing|Paused|Ended|Error, pos_ms, len_ms (0 = unknown yet),
rate, kbps, channels, path}`; `sound::stop()` stops it. An alarm/ringtone replaces the music (state goes Idle).
`jx::media::read_tags(path, &Tags)` (title/artist/album/track, UTF-8; ID3v2/v1, WAV INFO) and
`media::is_audio(name)`, implemented in `jx_core/media.cpp` (platform-free: the simulator compiles it as is).
The lead implements the music API on the device (sound.cpp, mp3_decoder.cpp).

## Task M (Sonnet): STUDIO Media app
Files: `firmware/apps/studio/main/media_*.cpp/.h` (namespace `studio`, entry `jx::ui::Screen *make_media();`),
plus simulator support. Do not edit jx_core sound.cpp/mp3_decoder.cpp/media.cpp or apps/studio/main/main.cpp
(the lead wires the carousel entry). Look at the SCHOOL apps (apps/school/main/notes_*.cpp, timer_*.cpp) and
jx_ui / jx_widgets for the house style: STUDIO theme is bold (theme_studio), square-ish, animated, no flicker.
- Library: start in `/sd/music` if it exists, else `/sd` with a one-line hint "Tip: keep music in a folder named
  music". Folders first, then .mp3/.wav files, sorted case-insensitively by name; ESC goes up a folder (at the start
  folder ESC leaves the app; the music keeps playing). Show file names without extension (tags are read only for the
  track that plays: reading tags of every file over SPI is too slow for long lists). Handle 300+ entries without
  allocating per-entry heap beyond what is needed (names up to 255 bytes; keep a compact pool, cap the list at 500
  and say "first 500 shown"). No card: a clear message ("No microSD card" / "Card cannot be read") like notes does.
- Now playing (ENTER on a file): title (tag, else file name), artist, album, a progress bar with elapsed / total
  (m:ss, h:mm:ss when long; "--:--" while len_ms is 0), state, volume, shuffle/repeat icons. The queue is the
  audio files of that folder, in list order (shuffle: a shuffled order, no repeats until all played).
  Keys: ENTER or space = play/pause; left/right (`,` `/` on the Cardputer, Fn+arrows arrive as arrows) = seek
  -10 s / +10 s; `;` `.` (up/down) = volume +/-5 (show it big for a moment); n = next, p = previous (previous within
  the first 3 s goes to the previous track, else restarts this one); s = shuffle on/off; r = repeat off/all/one;
  ESC = back to the library (music continues; the library shows a now-playing strip at the bottom).
  On `Ended`: next track by the queue/repeat rules; at the end of the queue with repeat off, stop.
  On `Error`: show "Cannot play this file" for 2 s, then skip to the next one (stop after 3 errors in a row).
- Remember in settings (jx::settings, keys <= 15 chars): media volume, shuffle, repeat, last folder, last track and
  position (saved every 5 s while playing and on leaving). Opening Media with nothing playing offers "Resume <title>
  at m:ss" as the first line of the library (ENTER resumes).
- While music plays: `jx::power::hold("music")` (released when stopped/paused for 5 minutes). The status bar is
  drawn by the shell; nothing to do there.
- Performance: redraw at 30+ fps only while something moves (progress bar every 250 ms is enough when idle).
- Simulator: extend tools/sim so a STUDIO app can be built and scripted (`-App media`, SIM_APPS media, sources from
  apps/studio/main/media_*.cpp, theme_studio). In tools/sim/core_stub.cpp implement the music API as a fake:
  Loading -> Playing after 1 frame, position advances with the simulated clock, len_ms from a table or 180000,
  Ended at the end, Error for files whose name contains "broken". media.cpp is compiled for real. Make simulator
  scripts in tools/sim/scripts/media_*.txt with a fake card folder (simfs_media/sd/music with small dummy .mp3 files
  that have ID3v2 tags you generate in a script, plus folders, a long name, a "broken" file, 0 files case, no-card
  case) and check the screenshots (tools/sim/out) look right at 240x135.
- Host test for media.cpp in tools/sim/core_test.cpp: ID3v2.3 Latin-1 + UTF-16, ID3v2.4 UTF-8, ID3v2.2, ID3v1,
  unsynchronised tag, WAV LIST/INFO, missing file, truncated tag. Build/run with tools/sim/core_test.ps1.
Done = builds for the device (`powershell -NoProfile -ExecutionPolicy Bypass -File tools/fw.ps1 build studio`),
simulator scripts pass with screenshots you looked at, core_test passes. Report: files, what you tested, limits.

## Task C (Sonnet): PC Media converter tab
Files: `pc/src-tauri/src/media.rs` (+ registration in commands.rs/lib.rs, crates in Cargo.toml) and
`pc/src/tabs/media.ts` (+ the tab entry in main.ts; the placeholder "phase 4" tab is replaced), tests.
- Input: one or many files (drag and drop + file picker): MP3, WAV, FLAC, OGG/Vorbis, M4A/AAC (whatever symphonia
  decodes; say clearly which failed and why).
- Output: MP3 via the `mp3lame-encoder` crate (builds LAME from source; must build on Windows MSVC and in WSL
  Ubuntu for the AppImage - check both: the lead's Linux build is `wsl -d Ubuntu-24.04`, copy of pc/ in
  ~/janus-pc, see docs/dev/PROGRESS.md / earlier AppImage notes; if LAME cannot build there, stop and report).
  Presets: "Small - mono 64 kbps 32 kHz" (default; the Cardputer has one small speaker), "Good - stereo 128 kbps
  44.1 kHz", "Keep as is" (MP3 input copied unchanged). Resample with rubato, downmix properly, no clipping
  (normalise only if the peak would clip). Keep title/artist/album/track as an ID3v2.3 tag (crate `id3`), from the
  input's tags or the file name.
- Show per file: input format, length, size before -> after, estimated upload time at 70 KB/s.
- "Send to Cardputer": uploads to `/sd/music/<artist or "Unsorted">/<title>.mp3` (safe names: no \ / : * ? " < > |,
  no trailing dot/space, <= 120 chars) through the existing put command with progress + cancel; "Save to PC"
  writes the MP3 next to the input or to a chosen folder. Never overwrite without asking.
- Tests: Rust unit tests on generated audio (sine -> each preset -> decode back with symphonia: length, rate,
  channels, tags; mono/stereo; 8/16/24-bit WAV, float WAV; a broken file errors cleanly). npm test for the TS name
  rules. No sound output in tests. `cargo test`, `npm test`, `npx tsc --noEmit` must pass.
Done = all tests pass, `npm run tauri build` (NSIS) works on Windows, and the WSL Linux build compiles. Report:
files, crates added (+ licences: LAME is LGPL; note it), sizes, limits.
