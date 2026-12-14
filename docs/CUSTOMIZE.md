# Customizing Moth OS

Moth OS keeps its user settings in plain text files on the microSD card, the way a Linux system keeps them in `/etc`.
You can edit them in any text editor, in Moth Link (Customize tab), or change the same things on the device in
**Settings > Customize**.

| File | What it is |
|---|---|
| `/sd/janus/moth.conf` | Settings: boot screen, status light, display, sound, clock, startup |
| `/sd/janus/themes/NAME.theme` | A colour theme (one file per theme) |
| `/sd/janus/moth-export.conf` | Written by Settings > Customize > Save settings to card: your current settings in moth.conf form |

Moth OS never deletes or rewrites `moth.conf` or your themes. The export goes to its own file.

## moth.conf

One `key = value` per line. `#` starts a comment, except a `#` that begins a colour (`led.sd = #2050FF`).
Unknown keys and bad values are skipped and reported; the rest still applies.

When it applies:

- at boot, **if the file changed** since it was last applied (the device keeps a checksum);
- right away from Settings > Customize > Apply moth.conf, from Moth Link (Save and apply), or the console (`conf apply`).

A setting you change on the device afterwards stays until the file changes again, so the file and the Settings app
never fight. Delete a line to leave that setting alone.

| Key | Values | Meaning |
|---|---|---|
| `boot.screen` | `logo`, `log`, `off` | Moth logo splash, the boot messages scrolling by, or nothing (fastest) |
| `led.mode` | `status`, `off` | Use the RGB LED next to the USB-C port as a status light |
| `led.brightness` | 1..100 | Percent; the LED is very bright, 20 is the default |
| `led.charging` | on/off | Show charging (and charged) while on USB |
| `led.sd`, `led.link`, `led.ir`, `led.error` | colour | microSD activity, Moth Link over USB, IR code sent, errors |
| `led.charge_colour`, `led.full`, `led.low` | colour | Charging, charged, low battery blink |
| `display.brightness` | 10..100 | Percent |
| `display.dim_after`, `power.sleep_after` | seconds | 0 = never |
| `sound.volume` | 0..100 | Percent |
| `sound.key_sounds` | on/off | |
| `clock.24h` | on/off | |
| `clock.timezone` | POSIX TZ | e.g. `CET-1CEST,M3.5.0,M10.5.0/3` |
| `theme` | name or `default` | A file in `/sd/janus/themes` without `.theme` |
| `startup.app` | app name or `home` | Moth OS Lite: open this app after boot (`notes`, `files`, `night clock`, ...) |
| `startup.system` | `last`, `school`, `studio` | Dual boot: the system the menu starts |
| `startup.menu_wait` | 0..10 | Dual boot: seconds the menu waits (0 = until a key) |

Colours: `#RRGGBB`, `RRGGBB`, `0xRRGGBB`, `#RGB`, or a name: off, white, red, green, blue, cyan, magenta, purple,
yellow, orange, pink, ember, amber.

## Themes

A theme changes the colours of every screen; fonts, sizes and animations stay built in. Keys (all optional, a missing
one keeps the built-in colour): `name`, `bg`, `bg2`, `surface`, `surface2`, `text`, `text_dim`, `line`, `accent`,
`accent2`, `on_accent`, `ok`, `warn`, `danger`, `radius` (corner radius 0..12), `pattern` (`dots` or `none`).

```ini
name = Ocean Night
bg = #0B1320
bg2 = #1A2A44
surface = #12203A
surface2 = #1C2E50
text = #EAF2FF
text_dim = #8095B5
line = #20314F
accent = #00D0FF
accent2 = #7CF2C8
on_accent = #0B1320
radius = 8
pattern = dots
```

Pick a theme in Settings > Customize > Theme (left/right), with `theme = ocean-night` in moth.conf, or in Moth Link
(Customize > Theme maker, which shows a preview and sends the file). The chosen theme is copied to the device's
internal settings, so it shows from the first frame even before the card is read.

## Status light

| Light | Meaning |
|---|---|
| short blink, `led.sd` (blue) | a file on the card was opened through the system's file layer: loading a game, the Files viewer, saving settings files (music playback streams without blinking) |
| short blink, `led.link` (cyan) | Moth Link sent a command; it keeps blinking through an upload |
| blink, `led.ir` (purple) | an IR code went out |
| three blinks, `led.error` (red) | something failed (card error at boot, problems in moth.conf) |
| steady, dim, `led.charge_colour` (orange) | charging on USB |
| steady, dim, `led.full` (green) | charged, still on USB |
| a short red blink every 4 s | battery at 5 % or less |

Alarms and timers still breathe the LED while they ring. The light is off in deep sleep.

"On USB" means a computer (a USB host) is connected: the board has no charge-status pin, so a phone charger or a
power bank is not seen, and "charging" is a guess from the battery voltage (below 4.15 V).

On the device, Settings > Customize > Status light shows each colour as a chip and lights the LED in the colour of
the highlighted row. ENTER opens the colour editor: preset chips, or R, G and B from 0 to 255 (Left/Right, hold to
go faster, or type the number). Every change shows on the LED at once; ESC puts the old colour back.

## Charging screen

When a computer is plugged in while the home screen shows, a charging screen opens: the battery level, a glowing
bolt while charging, "Charged" when full. Any key closes it, and it closes by itself when USB is unplugged. Switch it
off in Settings > Customize > Charging screen. The percentage comes from the battery voltage, which reads a little
high while charging. Console: `charge` opens it.

## Boot screen

`logo` shows the Moth logo with its wings opening and a progress line while the system starts (about 1.3 s; any
key skips the rest). `log` shows the start-up steps as `[ OK ]` lines and the system's own log messages. `off`
starts straight into the home screen. It shows on a cold start only: not when a system wakes for an alarm, and
not when the dual-boot menu hands over to SCHOOL or STUDIO (the menu already showed it).

## Console

Over USB (`tools/jx.py cmd ...`): `conf apply`, `conf check` (applies only if the file changed), `conf export`,
`conf theme <name|default>`, `conf themes`.
