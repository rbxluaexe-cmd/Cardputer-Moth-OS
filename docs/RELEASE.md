# Releasing Moth OS

A release is a **draft** GitHub release made by `.github/workflows/release.yml`. The workflow never publishes:
the owner reviews the draft and presses Publish.

## What a release contains

| File | What it is |
|---|---|
| `moth-os-lite-<ver>.bin` | Moth OS Lite, full flash image for offset `0x0` |
| `moth-os-dualboot-<ver>.bin` | Dual boot (boot menu + SCHOOL + STUDIO), full flash image for offset `0x0` |
| `Moth-Link-setup-<ver>.exe` | Moth Link for Windows (NSIS installer, installs for the current user) |
| `Moth-Link-<ver>.AppImage` | Moth Link for Linux |
| `SHA256SUMS.txt` | SHA-256 of the four files above (`sha256sum -c SHA256SUMS.txt`) |

`<ver>` is the tag without the `v` (tag `v0.3.0` -> `0.3.0`).

What is in each image (offsets come from each build's `flasher_args.json` and from `firmware/partitions*.csv`;
`tools/release/make_images.py` checks they agree with each other and with `tools/fw.ps1`):

| Offset | Lite | Dual boot |
|---|---|---|
| `0x0` | standard ESP-IDF bootloader (moth build) | routing bootloader (menu build, `apps/menu/bootloader_components`) |
| `0x8000` | partition table (`partitions_lite.csv`) | partition table (`partitions.csv`) |
| `0xE000` | (0xFF) | `ota_data_initial.bin` (blank otadata, as `fw.ps1 flash menu` writes it) |
| `0x10000` | Moth OS Lite (factory, 7 MB slot) | boot menu (factory, 1.5 MB slot) |
| `0x190000` | (part of the Lite app) | SCHOOL (ota_0, 2 MB slot) |
| `0x390000` | (part of the Lite app) | STUDIO (ota_1, 3.5 MB slot) |

Both are written with flash mode `dio`, 80 MHz, 8 MB, as the builds set them (never `qio`: it boot-loops).
The workflow fails if any app image is bigger than its slot.

## Cut a release

1. **Set the version** in every file that holds it (all must match the tag; the workflow's first job checks them):
   - `pc/package.json` (`"version"`)
   - `pc/package-lock.json` (the top-level `"version"` and `packages[""].version`; `npm install` in `pc/` rewrites
     both from `package.json`)
   - `pc/src-tauri/tauri.conf.json` (`"version"`: this is what the installer and the AppImage are stamped with)
   - `pc/src-tauri/Cargo.toml` (`[package] version`)
   - `pc/src-tauri/Cargo.lock` (the `janus-link` entry; `cargo check` in `pc/src-tauri` updates it)
   - The firmware has no version file. Its version (Settings -> About, and Moth Link's Connect card) comes from
     ESP-IDF: the release workflow writes the tag's version into `firmware/apps/<app>/version.txt` before building;
     local builds without that file show `git describe` instead.
   - Prose that names the version, if it should change: `README.md` ("Not done yet"), `AGENTS.md` ("Status").
2. **Write the notes**: add a `## <ver>` section to `docs/RELEASE_NOTES.md` (for example `## 0.4.0`). The workflow
   uses that section as the release text; without one it uses a one-line stub and warns.
3. **Try it first (optional, recommended)**: Actions -> Release -> Run workflow, pick the branch, tag `v<ver>`,
   `dry_run` ticked. It builds everything from that branch and leaves the files as a workflow artifact
   (`moth-os-<ver>`, with `notes.md`); no tag and no release are made.
4. **Commit, tag, push** (from the commit you want to release):

   ```
   git tag -a v0.3.0 -m "Moth OS 0.3.0"
   git push origin main
   git push origin v0.3.0
   ```

   The tag push starts the workflow. If the tag already exists and a run failed, fix the cause and use Run workflow
   with that tag and `dry_run` unticked (it builds the tag, not the branch).
5. **Review the draft** on the Releases page: four files plus `SHA256SUMS.txt`, the notes, the title. Ideally flash
   both `.bin` files and install the Windows build once (see below). If the draft is wrong, delete it, fix, and run
   the workflow again (`gh release create` refuses a tag that already has a release, draft or not).
6. **Publish** the draft by hand. A tag like `v0.4.0-rc1` is marked as a pre-release.

## Flash a release image (for users)

You need Python 3 with esptool (`pip install esptool`) and a USB cable. Back up the device first if it still has
firmware you may want back (README, "Restore the original firmware").

```
esptool --chip esp32s3 --port COM7 write-flash 0x0 moth-os-lite-0.3.0.bin
```

(Linux: a port like `/dev/ttyACM0`. esptool 4.x spells the command `esptool.py ... write_flash 0x0 file.bin`.)
Use the dual-boot file the same way. If esptool cannot connect: switch the Cardputer off, hold G0, plug in USB, and
try again. Do not add `--flash-mode qio`.

**The microSD card is never touched**: esptool writes only the chip's internal flash.

### What survives a flash (and switching editions)

Both partition tables put the data partitions at the same place:

| Partition | `partitions.csv` (dual boot) | `partitions_lite.csv` (Lite) | Holds |
|---|---|---|---|
| `nvs` | `0x9000`, `0x5000` | `0x9000`, `0x5000` | settings: Wi-Fi networks, alarms, time zone, sound, display, power, last system |
| `sys` | `0x710000`, `0xE0000` | `0x710000`, `0xE0000` | `/data`: notes, timetable, reminders, calculator history |

The release images are made with `esptool merge-bin` **without** padding to the flash size, so:

- Each image ends right after its last app (well before `0x710000`), and **`sys` (`/data`) is not written**: notes,
  timetable, reminders and calculator history stay, also when you switch between Lite and dual boot.
- The gaps between the parts are filled with `0xFF` and written too. The partition table ends at `0x8C00` and the
  next part starts at `0xE000` (dual boot: blank otadata) or `0x10000` (Lite: the app), so the gap covers all of
  `nvs` (`0x9000`-`0xE000`): **flashing a release image erases the settings** (Wi-Fi networks, alarms, time zone and
  the rest go back to their defaults), whichever edition you flash.
- Flashing the parts separately, as `tools\fw.ps1 flash ...` does, writes only the parts and keeps the settings too.

A full 8 MB image (a backup read with `read-flash 0x0 0x800000`, or anything padded to 8 MB) overwrites everything,
`nvs` and `sys` included.

The first time Moth OS starts after other firmware, `/data` may be formatted if it cannot be mounted (internal flash
only, never the card).
