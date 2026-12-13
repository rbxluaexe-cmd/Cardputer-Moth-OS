// microbit.luau: the game loop of a converted micro:bit program (see microbit.ts). Everything the program calls -
// display, Image, buttons, accelerometer, music, random, the Python built-ins and the converter's helpers - is native
// firmware code (firmware/apps/studio/main/game_mb.cpp, switched on by game.json "microbit": true): Luau functions
// cost about three times their bytecode in script memory, and a runtime written in Luau did not fit next to a program.
// The program runs as a coroutine: sleep(), a waiting display.show / scroll / music.play and every 64th loop pass
// give control back here, so the device never sees an endless update().
export const MICROBIT_PRELUDE = String.raw`--!nocheck
-- micro:bit game loop (Moth OS): resumes the program when what it waits for is done
local main, wake, ended = nil, 0, false
function __start(f)
  main = coroutine.create(f)
end
function update(dt)
  mb.tick(dt)
  if main and mb.due(wake) then
    local ok, w = coroutine.resume(main)
    if not ok then
      main = nil
      error(w, 0)
    end
    if coroutine.status(main) == "dead" then
      main = nil
      ended = true
    else
      wake = mb.wake(w)
    end
  end
  mb.draw(ended)
end
return true
`;
