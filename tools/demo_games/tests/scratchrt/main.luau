-- Scratch runtime edge cases (hand-written against the firmware's `scratch` library, not converted by Moth Link).
-- Prints "SCRATCH RT OK" when every check passes, else the first failure.
local R = scratch.open("sprite hat broadcast broadcastwait wait yield rand listtext start_project update")
local A = R.sprite({name = "A", stage = false, x = 0, y = 0, dir = 90, size = 100, size0 = 100, visible = false,
  style = "all around", costume = 1, costumes = {}})
local fail = nil
local function check(ok, what) if not ok and not fail then fail = what end end

-- A script that broadcasts its own message restarts itself (Scratch does that). The old run then waits; it must
-- simply stop, not end the game with "waiting works only inside a Scratch script".
local again, loop = 0, 0
R.hat(A, "msg", "again", function(S)
  again += 1
  if again < 3 then
    R.broadcast("again")
    R.wait(0.05)
  end
end)
R.hat(A, "msg", "loop", function(S)
  loop += 1
  if loop < 3 then R.broadcastwait("loop") end
end)

R.hat(A, "flag", nil, function(S)
  -- pick random over a range wider than 32 bits
  local r = R.rand(0, 4294967295)
  check(r >= 0 and r <= 4294967295 and r == math.floor(r), "rand(0, 2^32-1)")
  r = R.rand(-1e300, 1e300)
  check(r >= -1e300 and r <= 1e300, "rand(-1e300, 1e300)")
  check(R.rand(3, 3) == 3, "rand(3, 3)")
  check(R.listtext({"a", "b", "c"}) == "abc", "listtext single letters")
  check(R.listtext({"ab", 1, true}) == "ab 1 true", "listtext words")
  R.broadcast("again")
  R.broadcast("loop")
  R.wait(0.5)
  check(again == 3, "self-restart by broadcast: " .. again)
  check(loop == 3, "self-restart by broadcast and wait: " .. loop)
  print(fail or "SCRATCH RT OK")
end)

function start() R.start_project() end
function update(dt) R.update(dt) end
