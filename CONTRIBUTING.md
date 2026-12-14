# Contributing to Moth OS

Thanks for helping. Moth OS is firmware for the M5Stack Cardputer ADV (ESP32-S3, 8 MB flash, **no PSRAM**) plus a
PC companion app. Everything is AGPL-3.0: by sending a change you agree to license it under the same terms.

## Before you start
- Read `docs/ARCHITECTURE.md` (the design) and, for games, `docs/GAME_API.md`.
- `AGENTS.md` has the build and test commands and the traps already hit; `docs/dev/PROGRESS.md` is the detailed
  development log with measured numbers.
- Open an issue first for anything big, so nobody builds the same thing twice.

## Ground rules
- **Memory is the hard limit.** About 80-110 KB of heap is free (Lite has the least). Measure (`python -I tools/jx.py cmd stat`) before
  and after anything that allocates, and say the numbers in the pull request.
- **Be honest about limits.** If something cannot work on this chip, or only slowly, say so; do not fake a feature.
- **Never** format the SD card or delete user files without asking, burn eFuses, or enable secure boot / flash
  encryption in any tool or default.
- Say which device and which PC systems you actually tested on.

## What we will not merge
Moth OS is for learning and for experimenting on hardware and networks you own or are allowed to test. Jammers,
deauthentication or other attacks on other people's devices, credential phishing pages and similar tools are out of
scope, whatever the edition.

## Workflow
1. Fork, make a branch, keep each pull request to one topic.
2. Run the tests that need no device (see `AGENTS.md`): `tools\luau\build.ps1 -Test`, `tools\sim\core_test.ps1`,
   `tools\tests\calc_test.ps1`, and in `pc/` `npm test`, `npx tsc --noEmit`, `cargo test` in `pc/src-tauri`.
   CI runs these plus a firmware build on every pull request.
3. For UI changes, add a simulator screenshot (`tools\sim\build.ps1`) and, if you can, one from the device
   (`python -I tools/jx.py shot out.png --x3`).
4. Describe what you tested on the device and what you could not test.

## Style
C++17 in the firmware (no exceptions, no RTTI), TypeScript + Rust in the PC app. Match the style of the file you
edit; keep comments about *why*, with measured numbers where they matter.
