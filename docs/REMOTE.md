# Remote: the universal IR remote

The **Remote** app sends infrared codes from the Cardputer ADV's IR LED (GPIO 44, top edge). It sends only:
the board has **no IR receiver**, so it cannot learn a remote, and it cannot tell whether the TV reacted. Every
"did it work?" step is a question to you.

**Status: built and tested in the PC simulator and with host tests. Not tested on a real TV yet.** The range of
the LED has not been measured.

## Using it

Home menu:

| Entry | What it does |
|---|---|
| *My remotes* | Remotes you saved with `S` in a remote (up to 8). `D` removes one from the list (never a file). |
| Find my TV | Sends one code at a time, most common first. `ENTER` (or `RIGHT`) next code, `LEFT` back one, `R` again, `A` automatic (one code every 1.5 s, any key stops), `K` changes the test button (Power, Mute, Vol+, Ch+), `TAB` the device type. Press `Y` when the TV reacts: you get the remotes that use that code, fullest first. |
| Pick a brand | Device type, then brand (type a letter to jump), then the model. |
| Universal | Sends every known code of one button back to back (Power, Mute, Vol+, Vol-, Ch+, Ch-). Any key stops. |
| Macros | Button chains such as "TV power, 2 s, soundbar power, 1 s, TV input". See below. |
| Roku | Roku players and Roku TVs over Wi-Fi (no IR needed). See below. |
| From microSD | Flipper Zero `.ir` files in `/sd/janus/remotes/` and its folders. Read only. |
| About codes | Where the codes come from. |

The remote has four pages (`TAB`): **Main** (power, input, arrows and OK, menu, volume, channels, mute, home,
back, exit, info, guide), **123** (digits, last channel, teletext, colour keys, subtitles, settings), **Media**
(play, pause, stop, record, rewind, fast forward, previous, next, sleep, aspect, apps, Netflix, YouTube, Prime
Video, separate power on/off) and **All** (every button of the model by its own name). A crossed-out button is not
on that model.

Shortcuts that send at once: `P` power, `I` input, `M` mute, `=` / `-` volume, `]` / `[` channel, `H` home,
`B` back, `U` menu, `G` guide, `X` exit, `0`-`9`. `N` switches **TV arrows** on: the arrow keys, `ENTER` and
Backspace then go to the TV (`ESC` switches it off). Holding a key or `ENTER` keeps sending, like holding a button
on the real remote (volume keeps changing; RC5/RC6 keep their toggle bit so the TV sees one long press).

## Macros

Up to 8 macros of up to 24 steps, stored in `/data/remote/macro<N>.txt` (internal storage; plain text: the name,
then `pause ms TAB button TAB remote` per line). **New macro** -> `A` -> pick one of **My remotes** (save one with
`S` first) -> press its buttons in order: each is sent and added (the pad shows `REC n`). `ESC` goes back to the
list of steps, where `LEFT` / `RIGHT` change the pause after a step (0.3 to 10 s), `D` deletes a step, `R` renames
and `G` runs. `A` again adds buttons from another remote. In the macro list, `ENTER` runs one (any key stops),
`E` edits, `D` deletes (only that macro's own file in `/data`).

## Roku over Wi-Fi

Roku's External Control Protocol: plain HTTP on port 8060, found with SSDP, no pairing. The finder starts Wi-Fi
(about 50 KB of memory, Bluetooth is switched off first), connects to a saved network (set one up in Settings ->
Wi-Fi) and lists the Rokus that answer, plus the last one used and "Type an IP address". The Roku remote has
power, home, back, arrows and OK, volume, channels, mute, rewind, play/pause, fast forward, replay and options, the
same shortcuts as the IR remote, `N` for arrows to the Roku, and `T` to type text into a search box (one `Lit_`
key per character, accents included). Volume, power and channel keys only do something on Roku TVs (or with a TV
that follows the Roku over HDMI). Newer Roku OS versions answer only with **Settings > System > Advanced system
settings > Control by mobile apps > Network access** set to Default or Permissive; if it is off, the remote says
"No answer". Wi-Fi switches off when you leave the Roku screens. **Not tried on a real Roku yet.**

## Where the codes come from

- [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB), **CC0 1.0** (public domain dedication), so it can ship
  inside an AGPL-3.0 firmware. `tools/ir/gen_irdb.py` turns its TVs, Projectors, SoundBars, Streaming_Devices and
  Audio_and_Video_Receivers folders into `firmware/components/jx_lab/ir_db_data.cpp` (flash only, about 620 KB):
  280 brands, 775 models after removing duplicates, 7345 distinct codes. The universal lists are every distinct
  code of a button in a device type, ordered by how many models use it.
- Air conditioners and fans are not built in: they are almost all raw recordings (about 1 MB more), and an AC
  remote sends its whole state (mode, temperature, fan) in every press, so single recorded buttons make a poor
  remote. Their `.ir` files work from the card.
- Not used on purpose: probonopd/irdb (its licence adds conditions the AGPL forbids), the TV-B-Gone tables
  (CC BY-SA 2.5, not GPL-compatible) and the LIRC remotes database (licence unclear). Files a user puts on their own
  card are their business.

To refresh the database:

```powershell
git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB ref/Flipper-IRDB
python tools/ir/gen_irdb.py ref/Flipper-IRDB
```

## Protocols

`firmware/components/jx_lab/ir_encode.cpp` (platform-free) encodes one frame; `ir.cpp` drives the RMT peripheral
(1 us ticks, carrier 33 % duty, any length, long pauses split). Address and command mean what they mean in a
Flipper `.ir` file.

| Protocol | Carrier | Notes |
|---|---|---|
| NEC, NEC ext, NEC42, NEC42 ext | 38 kHz | held: the 9000/2250 repeat burst every 110 ms |
| Samsung32 | 38 kHz | 4500/4500 leader |
| Sony SIRC 12/15/20 | 40 kHz | always 3 frames, 45 ms apart |
| RC5, RC5X | 36 kHz | toggle bit flips on every new press |
| RC6 (mode 0) | 36 kHz | toggle bit as RC5 |
| Kaseikyo (Panasonic and others) | 37 kHz | 48 bits with vendor parity and checksum |
| RCA | 38 kHz | as the Flipper sends it (real RCA remotes use 56 kHz) |
| Pioneer | 40 kHz | 2 frames |
| Raw | from the file | the recorded timings, up to 2048 per button |

`tools/ir/ir_test.cpp` checks the frames against timings worked out by hand from the protocol descriptions (and the
classic Panasonic power code), that every code in the database encodes, and the `.ir` reader. Run
`tools\ir\ir_test.ps1`. The simulator scripts are `tools/sim/scripts/remote_*.txt` (`tools\sim\app.ps1 -App remote`).

## To check on the device

1. Remote -> Pick a brand -> TV -> your TV's brand: does Power work, from how far, at what angle?
2. Find my TV on a TV whose brand you know: how many codes until it reacts?
3. Hold Vol+: does the volume keep rising smoothly?
4. A Philips (RC5/RC6), a Sony (SIRC) and a Panasonic (Kaseikyo) if one is around: these use the newer encoders.
5. A raw-only model (several Samsung and LG models have raw Power codes).
6. Universal Power on a few TVs: how long until it reaches theirs?
7. Roku: does the finder see it, do keys and typing work, how much memory is left with Wi-Fi on (`stat`)?
8. A macro across two devices (TV and soundbar): are the default 1 s pauses long enough?

## Ideas for later (researched, not built)

Most useful first. Nothing here is in the firmware yet.

1. **Learning with an add-on**: the M5Stack Unit IR (TX + 38 kHz receiver) on the Grove port (G1/G2) could record
   remotes into `.ir` files. Only show it when the unit is plugged in; a demodulating receiver cannot measure the
   carrier, so recordings would be saved at 38 kHz.
2. **Roku steps in macros** and a home-screen shortcut for one macro.
3. **Save card remotes and favourites** with your own button layout; export a remote as an `.ir` file.
4. **Wake-on-LAN** for TVs that support it.
5. **Samsung (Tizen) and LG (webOS) over Wi-Fi**: websocket remotes with a one-time approval on the TV; they need
   TLS (about 40-50 KB of RAM), so test memory first.
6. **Sony Bravia IRCC-IP** (HTTP with a pre-shared key set on the TV) and **Philips JointSpace**.
7. **AC remotes with real state** (mode, temperature, fan) using per-brand encoders, e.g. from IRremoteESP8266
   (LGPL-2.1, usable in AGPL code with its notices kept).

Never to be claimed: knowing whether the TV is on, "auto-detecting" the TV without your confirmation, HDMI-CEC (no
HDMI port), or a range nobody has measured.
