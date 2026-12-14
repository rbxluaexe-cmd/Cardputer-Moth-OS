# micro:bit programs on Moth OS

Moth Link can turn a small MicroPython program written for the BBC micro:bit into a Moth OS game. The program runs on
the Cardputer with a 5×5 LED board drawn on the screen. In Moth Link, choose **Games → New micro:bit project**, write
`scripts/main.py`, then use **Send to device**.

This is a converter plus a small native runtime. It is not MicroPython. Most beginner programs work as they are, but
some do not, and the limits below are real.

## How it works

- On the PC, `main.py` is translated to Luau, one line for each Python line. An error on the device therefore names
  the same line as your Python file.
- The micro:bit functions (`display`, `Image`, `button_a`, `music` and the rest) are written in C inside the firmware.
  The program creates only the names it uses, because every name costs memory.
- `sleep()`, `display.scroll()` and `music.play()` wait the same way they do on a micro:bit. The rest of the screen
  keeps drawing while they wait.

## Keys

| micro:bit | Cardputer |
| --- | --- |
| button A | `A` or `,` (left) |
| button B | `B` or `/` (right) |
| both buttons | press both |
| shake / tilt | move the Cardputer (needs the motion sensor; without one it reads "flat, face up") |
| Esc | pause menu (quit the program) |

## What works

- Python: `if`/`elif`/`else`, `while`, `for ... in range(...)`, `for x in list`, `for i, x in enumerate(...)`,
  `break`, `continue`, `def` with default arguments, `global`, `return`, `pass`.
- Values: numbers, strings, f-strings without format specs, `True`/`False`/`None`, lists (indexed from 0 like
  Python), dicts, `a, b = b, a`.
- List methods: `append`, `extend`, `pop`, `insert`, `index`, `remove`, `count`, `clear`, `reverse`, `sort`, `copy`.
- Built-ins: `print`, `len`, `range`, `str`, `int`, `float`, `bool`, `abs`, `round`, `min`, `max`, `sum`.
- `from microbit import *`, `import random`, `import music`, `import math`, `import time` / `utime`
  (`sleep`, `sleep_ms`, `ticks_ms`, `ticks_diff`, `time`).
- `display`: `show` (number, text, image, list of images; `delay`, `wait`, `loop`, `clear`), `scroll`, `clear`,
  `set_pixel`, `get_pixel`, `on`, `off`, `is_on`, `read_light_level` (always 0).
- `Image`: `Image("09090:...")`, `Image(w, h)`, `Image(w, h, buffer)`, the 36 built-in images (`Image.HEART`,
  `Image.HAPPY`, ...), `width`, `height`, `get_pixel`, `set_pixel`, `fill`, `copy`, `invert`, `shift_left`, `shift_right`,
  `shift_up`, `shift_down`.
- Buttons: `is_pressed`, `was_pressed`, `get_presses`.
- `accelerometer`: `get_x`, `get_y`, `get_z`, `get_values`, `current_gesture`, `is_gesture`, `was_gesture`
  (`up`, `down`, `left`, `right`, `face up`, `face down`, `shake`, `freefall`).
- `music`: `play` (note strings such as `"c4:4"` and the built-in tunes `BA_DING`, `POWER_UP`, `POWER_DOWN`,
  `JUMP_UP`, `JUMP_DOWN`, `WAWAWAWAA`, `PRELUDE`, `BIRTHDAY`), `pitch`, `stop`, `set_tempo`, `reset`.
- `random`: `randint`, `randrange`, `random`, `uniform`, `choice`, `seed`.
- `running_time()`, `temperature()` (the chip's temperature, not the room's), `panic()`, `reset()`.

## What does not work

- Classes, `try`/`except`, `with`, `lambda`, generators, slices (`a[1:3]`), list comprehensions, sets, `*args`,
  bit operators, functions inside functions.
- `radio`, `speech`, `compass` (no magnetometer: `compass.heading()` stops the program with an error), pins and the
  edge connector, the microphone, the speaker on/off switch, the file system, `microbit.i2c`/`spi`/`uart`.
- Integer division with `/` gives a float like Python 3, but very large integers lose precision (numbers are
  64-bit floats).

The converter stops at the first thing it cannot translate and names the line, for example
`line 12: classes are not supported (use functions and lists)`.

## Size limits

The Cardputer has no PSRAM, so a game's script gets about 55 KB on Moth OS Lite (about 63 KB on the full Moth OS).
An empty micro:bit program already uses about 33 KB of that. A program of **about 60 lines** fits on Lite (more on the full Moth OS). A much
longer program stops with `Out of script memory (... KB for this game)`. In that case, shorten long lists of images or
strings, and reuse functions instead of copying code.

Measured on the device (Moth OS Lite, 80,212 bytes free at the start of a game): the converter's test programs of 23,
64 and 53 lines peak at 43 KB, 51 KB and 52 KB of the 55 KB budget.
