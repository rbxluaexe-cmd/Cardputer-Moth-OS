--!nocheck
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
