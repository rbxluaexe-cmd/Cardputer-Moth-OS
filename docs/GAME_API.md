# Moth OS game API

This file is the single source of truth: the Games tab in Moth Link shows it as is, and the device runtime (STUDIO
"Games", `firmware/apps/studio/main/game_*.cpp`) implements exactly this. Everything below runs in the PC simulator
(`tools/sim/games.ps1`); the speed and memory figures marked *(simulator)* have not been measured on the device yet.

Games are written in **Luau** (Lua with types, `continue`, `+=` and string interpolation). The script is compiled on the
PC (`tools/luau/bin/luau-compile --binary -O1 -g1`, `-g1` keeps the line numbers for error messages) and runs on the
Cardputer. Script numbers are Luau numbers; positions, rotations and scales are stored as single-precision floats.
Colours are `0xRRGGBB`.

## A game on the card

```
/janus/games/<folder>/game.json      name, start scene, CRC-32 of every file
/janus/games/<folder>/main.luac      the script (compiled)
/janus/games/<folder>/<scene>.j3d    the scene (Moth OS 3D format, made by the editor or a tool)
/janus/games/<folder>/<module>.luac  optional modules for require()
/janus/games/<folder>/save.dat       written by the game (save.set)
/janus/games/<folder>/<sheet>.jsp    optional sprite sheet for hud.sprite (game.json "sprites")
```

```json
{
  "name": "Glowmaze", "author": "Moth OS demo", "version": 1,
  "start": "level1", "script": "main.luac", "scenes": ["level1"],
  "files": { "main.luac": "a81fea21", "maze.luac": "fd61e2c0", "level1.j3d": "8e34fbc6" }
}
```

`files` lists every file with its CRC-32 (zlib, 8 hex digits). A game whose files are missing or do not match is shown as
damaged and does not start. `tools/demo_games/build.ps1` writes `game.json` for the demo games.

Optional keys turn on parts that cost memory or power, so a game only pays for what it uses:

| Key | What it turns on |
|-----|------------------|
| `"sprites": "sprites.jsp"` | a sprite sheet for `hud.sprite` (up to 128 sprites, 40 KB of pixels; Moth Link makes it from PNG images) |
| `"sensors": true` | the motion sensor (`sensor.accel`, `sensor.temp`); the Cardputer needs a BMI270 (Cardputer ADV) |
| `"coroutines": true` | the Luau `coroutine` library |
| `"microbit": true` | the micro:bit runtime for programs converted from Python (see [MICROBIT.md](MICROBIT.md)) |

## Script shape

```lua
function start()
  -- called once when the game starts (after the top-level code of main.luau)
end

function update(dt)
  -- called every frame; dt = seconds since the last frame (at most 0.1, also after a slow frame)
end
```

Both are optional. If a script errors, the game stops and the device shows the file, line and message
(`main.luau:12: attempt to index nil with 'x'`) with **OK** = restart and **ESC** = quit; the device keeps running. One
call of `update()` may run for **250 ms** (the top-level code and `start()` for 3 s); a call that takes longer is stopped
the same way, so never write `while true do end`.

Available libraries: `math`, `string`, `table` and the Luau basics (`print`, `pairs`, `ipairs`, `pcall`, `error`,
`tostring`, `tonumber`, `type`, `typeof`, `select`, `unpack`, `setmetatable`, ...). `coroutine` is loaded when
game.json has `"coroutines": true`; `bit32`, `vector`, `os`, `utf8`, `buffer` and `debug` are not loaded in games
(they cost memory). `print(...)` writes to the device log.

## scene

| Call | What it does |
|------|--------------|
| `scene.find(name)` | the object called `name` in the scene, or `nil` |
| `scene.spawn(meshName, x, y, z)` | a new object that uses the mesh `meshName` of the scene; `nil` when the pool is full |
| `obj:destroy()` | removes an object (spawned or from the scene) |

The scene holds at most **64 objects**; spawning uses the free places (64 minus the objects of the scene file). A mesh
that no object in the file uses can still be spawned. Using an object after `destroy()` is an error
("object was destroyed"), never a different object.

## objects

| Field / call | What it does |
|--------------|--------------|
| `obj.x`, `obj.y`, `obj.z` | position (+Y is up, units are metres) |
| `obj.rx`, `obj.ry`, `obj.rz` | rotation in degrees (applied as yaw `ry`, then pitch `rx`, then roll `rz`) |
| `obj.sx`, `obj.sy`, `obj.sz` | scale |
| `obj.visible` | `true` / `false` |
| `obj.color` | tint colour, `0xRRGGBB`: multiplies the face colours; `0xFFFFFF` (or `nil`) = the mesh's own colours |
| `obj.name`, `obj.mesh` | the object's and its mesh's names (read only) |
| `obj:move(dx, dy, dz)` | adds to the position |
| `obj:turn(dx, dy, dz)` | adds to the rotation (degrees) |

Unknown fields are an error. Objects can be stored in tables and compared with `==`.

## camera

| Field / call | What it does |
|--------------|--------------|
| `camera.x`, `camera.y`, `camera.z` | position |
| `camera.yaw`, `camera.pitch` | direction in degrees (yaw 0 looks along -Z, positive yaw turns left; pitch is kept within ±89.9) |
| `camera.fov` | vertical field of view in degrees (10 to 160) |
| `camera:look_at(x, y, z)` | turns the camera towards a point |

## input

Keys are written as strings: letters (`"a"`..`"z"`), digits, `"up"`, `"down"`, `"left"`, `"right"`, `";"`, `"."`,
`","`, `"/"`, `"space"`, `"enter"`, `"backspace"`, `"tab"`, and the other single characters of the keyboard. `"up"` is the
same key as `";"` (with or without Fn), `"down"` = `"."`, `"left"` = `","`, `"right"` = `"/"`.

| Call | What it does |
|------|--------------|
| `input.down(key)` | `true` while the key is held |
| `input.pressed(key)` | `true` only in the frame the key went down |

ESC (the `` ` `` key) or G0 always opens the pause menu (Resume / Restart / Quit). While it is open, `update()` is not
called and `time.now()` stands still. The game also pauses by itself when the screen dims.

## hud

| Call | What it does |
|------|--------------|
| `hud.text(x, y, str, color [, size])` | draws text this frame; `size` 1 = small (12 px), 2 = normal (16 px, default), 3 = big (22 px) |
| `hud.bar(x, y, w, h, fraction, color [, back])` | a bar filled by `fraction` (0 to 1) over `back` (default dark grey) |
| `hud.width(str [, size])` | the width of `str` in pixels (to centre or right-align text) |
| `hud.rect(x, y, w, h [, color])` | a filled rectangle (default white) |
| `hud.sprite(i, x, y [, mirror [, scale]])` | sprite `i` (from 0) of the sprite sheet, top-left corner at `x, y`; `mirror` flips it left to right; `scale` (0.1 to 8, default 1) draws it bigger or smaller, pixel by pixel |
| `hud.sprite_size(i)` | the sprite's width and height, or nothing if there is no sprite `i` |

Screen pixels, 240 x 135, origin top-left, `y` is the top of the text. Text has a 1-pixel dark shadow so it reads on any
background. The HUD is cleared every frame: call it from `update`. At most 64 items and 640 characters of text per
frame (80 per call); more is dropped. Sprite pixels in magenta (0xF81F in RGB565) are transparent.

## sensor

Needs `"sensors": true` in game.json; without it the calls stop the game with an error that says so.

| Call | What it does |
|------|--------------|
| `sensor.accel()` | acceleration `x, y, z` in g (lying flat, face up: about `0, 0, 1`) |
| `sensor.temp()` | the sensor chip's temperature in °C (a few degrees above the room) |

Without a motion sensor both return zeros.

## sound

| Call | What it does |
|------|--------------|
| `sound.beep(freq, ms)` | a short tone (20 to 20000 Hz, `ms` default 80) |
| `sound.play(path)` | plays a sound file (WAV, MP3 or a Moth OS ringtone `.jrt`); the path is relative to the game folder (or `/sd/...`); returns `false` if it cannot |

`sound.play` replaces the music player's track. An MP3 needs about 30 KB of free memory while it plays.

## time and math

| Call | What it does |
|------|--------------|
| `time.now()` | seconds of play since the game started (stops while paused) |
| `math.*` | the standard Luau maths library (`math.sin`, `math.random`, `math.clamp`, ...) |

## collisions

| Call | What it does |
|------|--------------|
| `collide(a, b)` | `true` if the bounding boxes of two objects overlap (world axis-aligned boxes around each mesh) |
| `ray(x, y, z, dx, dy, dz [, max [, ignore]])` | the first visible object hit by a ray (its triangles) and the distance, or `nil`; `max` = longest distance (default 1000), `ignore` = an object to skip (e.g. the player) |

```lua
local hit, dist = ray(camera.x, camera.y, camera.z, 0, -1, 0)
```

`ray` tests the triangles of every object whose box it crosses: fine for a few rays per frame.

## save

A few values that stay on the card for this game (`save.dat` in the game folder).

| Call | What it does |
|------|--------------|
| `save.set(key, value)` | stores a number, string (one line, up to 47 bytes) or boolean; `nil` removes the key |
| `save.get(key)` | the stored value, or `nil` |

At most 16 keys of up to 23 characters (no spaces). Values are written to the card when the pause menu opens and when
the game ends.

## modules

`require("name")` runs `name.luac` from the game folder once and returns what it returns (names: letters, digits, `_`).
At most 24 KB per module.

## Memory and speed

A game runs in the memory the rest of the system leaves: the screen buffer is lent to the game (scene, renderer and
the frame bands live there) and the Luau VM gets the free heap minus a 12 KB reserve, up to 72 KB. With nothing else
running that is about **63 KB** for the script *(simulator)*: the VM itself takes about 27 KB, and a script costs about
**2.4 times its .luac size** once loaded (Glowmaze: 8.6 KB of bytecode = 21 KB); what is left is for the game's tables and
strings. If the music player holds memory, the device offers to stop it.

Scenes: at most 64 objects, 800 triangles drawn per frame (backfaces and objects outside the view do not count); if a
frame needs more, the farthest objects are dropped. The 3D image is drawn and sent to the screen in 15 bands of 9 rows
while the next band is drawn.

## Example

```lua
local ball

function start()
  ball = scene.find("ball")
end

function update(dt)
  if input.down("left") then ball:move(-3 * dt, 0, 0) end
  if input.down("right") then ball:move(3 * dt, 0, 0) end
  camera:look_at(ball.x, ball.y, ball.z)
  hud.text(4, 4, "x = " .. math.floor(ball.x), 0xFFFFFF)
end
```

A complete game: `tools/demo_games/glowmaze/main.luau` (roll the orb through a maze, collect the gems, reach the portal;
best time saved).
