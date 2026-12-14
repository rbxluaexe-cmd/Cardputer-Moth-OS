# Scratch projects on Moth OS

Moth Link can turn a simple Scratch 3 project (`.sb3`, from **File → Save to your computer** in Scratch) into a
Moth OS game. In Moth Link, choose **Games → Import Scratch**, then **Send to device**.

The conversion goes one way. Your blocks become Luau in `scripts/main.luau`, one function for each Scratch script.
You can edit that file afterwards like any other Moth OS game. The firmware's Scratch runtime (`game_scratch.cpp`,
switched on by `"scratch": true` in game.json) moves the sprites, runs the scripts and draws the stage.

## What works

- Hats: when green flag clicked, when key pressed, when I receive, when backdrop switches to.
- Motion: move, turn, go to (x, y / random / a sprite), glide, point in direction, point towards, change/set x and y,
  if on edge bounce, set rotation style, x position, y position, direction.
- Looks: say / think (with or without seconds), set / change size, switch / next costume, switch / next backdrop, show, hide, go to
  front / back, go forward / backward layers, costume number or name, backdrop number or name, size.
- Events: broadcast, broadcast and wait.
- Control: wait, repeat, forever, if, if-else, wait until, repeat until, stop (all / this script / other scripts).
- Sensing: key pressed, touching a sprite or the edge, distance to, timer, reset timer, "x position of Sprite" and the
  other "of" properties.
- Operators: all of them (+ − × ÷, random, comparisons, and / or / not, join, letter of, length, contains, mod,
  round, the maths functions).
- Variables and lists (for all sprites and for one sprite), including show / hide variable and list on the stage.
- My Blocks (custom blocks with inputs).

## Keys

| Scratch | Cardputer |
| --- | --- |
| arrow keys | `;` up, `.` down, `,` left, `/` right (the arrow labels on the keys) |
| space, enter, letters, digits | the same keys |
| Esc | pause menu (quit the game) |

## What is different on the Cardputer

- The stage (480 × 360) is drawn at 180 × 135 pixels in the middle of the screen, with dark bars left and right.
- **Backdrops are one colour each** (the average colour of the picture). A full-screen picture would need 48 KB, more
  than a game can have.
- Sprites do not turn on screen: "left-right" rotation flips them, and the direction still steers `move`.
- Costumes are drawn once, at the sprite's starting size. "Set size" and "change size" work, but a sprite made
  bigger than it started looks blocky (its pixels are scaled up).
- If all the costumes together do not fit in the device's 40 KB for pictures, they are drawn smaller to fit, and
  Moth Link says so.
- Sounds are not played. Graphic effects (colour, ghost and the rest) are ignored.
- There is no mouse, so "when this sprite clicked" never runs, "mouse down?" is false and mouse x / y are 0.
- Loudness, the date and time blocks and "days since 2000" give 0; username is empty. "When loudness / timer >"
  never runs.

## What cannot be converted

Moth Link stops and lists the sprite and the reason for each of these:

- clones (create clone, when I start as a clone, delete this clone)
- the pen
- ask and wait / answer
- touching a colour
- extensions (music, video sensing, text to speech, translate, micro:bit and the rest)

## Size limits

A Scratch game gets the same script memory as any game: about 55 KB on Moth OS Lite and about 63 KB on the full
Moth OS. The VM and the Scratch runtime use about 33 KB of that. The rest holds your blocks, sprites and
variables, and each running script also needs its own small stack. Measured on the device (Moth OS Lite): the test project with 2 sprites, 6 scripts and a custom block
peaks at 52 KB of the 55 KB budget. **Only small projects fit: on Lite, a couple of sprites and about five short scripts; the full Moth OS has about
8 KB more.** A project
that is too big stops with `Out of script memory`.
