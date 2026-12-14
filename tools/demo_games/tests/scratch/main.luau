-- Scratch test: converted from Scratch by Moth Link. You can edit it as Luau; R is the firmware's Scratch runtime.
local R = scratch.open("backdrop bounce broadcastwait costume dir go hat key move n s say sprite start_project touch update wait yield")
local V, L, n, s = R.vars, R.lists, R.n, R.s
R.backdrops = {{"sky", 0x285aa0}, {"night", 0x0a0a28}}
R.backdrop(1)
V["score"] = 0
V["hits"] = 0
L["log"] = {}

-- Stage
local STAGE = R.sprite({name = "Stage", stage = true, x = 0, y = 0, dir = 90, size = 100, size0 = 100, visible = false, style = "all around", costume = 1, costumes = {}})
R.stage = STAGE
R.hat(STAGE, "flag", nil, function(S)
  V["score"] = 0
  table.clear((L["log"] or {}))
  while true do
    R.wait(1)
    V["score"] = n(V["score"]) + 1
    R.yield()
  end
end)

-- Ball
local S1 = R.sprite({name = "Ball", stage = false, x = 0, y = 0, dir = 90, size = 100, size0 = 100, visible = true, style = "all around", costume = 1, costumes = {{"red", 15, 15, 7.5, 7.5, 0}, {"blue", 15, 15, 7.5, 7.5, 1}}})
S1.v["speed"] = 6
local P1
P1 = function(S, a1)
  R.go(S, a1, 40)
end
R.hat(S1, "flag", nil, function(S)
  P1(S, -50)
  R.dir(S, 45)
  while true do
    R.move(S, S.v["speed"])
    R.bounce(S)
    if R.touch(S, "Paddle") then
      R.broadcastwait("hit")
    end
    R.costume(S, "next costume")
    R.yield()
  end
end)
R.hat(S1, "msg", "hit", function(S)
  V["hits"] = n(V["hits"]) + 1
  table.insert((L["log"] or {}), (s("hit ") .. s(V["hits"])))
  R.dir(S, S.dir + 180)
  R.say(S, "Hit!")
  R.wait(0.3)
  R.say(S, "")
end)

-- Paddle
local S2 = R.sprite({name = "Paddle", stage = false, x = 0, y = -150, dir = 90, size = 100, size0 = 100, visible = true, style = "left-right", costume = 1, costumes = {{"bar", 45, 6, 22.5, 3, 2}}})
R.hat(S2, "key", "up arrow", function(S)
  S.size = 200
end)
R.hat(S2, "flag", nil, function(S)
  while true do
    if R.key("left arrow") then
      R.go(S, S.x + -8, S.y)
    else
      if R.key("right arrow") then
        R.go(S, S.x + 8, S.y)
      end
    end
    R.yield()
  end
end)
R.hat(S2, "key", "space", function(S)
  R.backdrop("next backdrop")
end)

R.monitors = {{name = "score", label = "score", x = 32, y = 2, on = true}, {name = "hits", label = "hits", x = 32, y = 13, on = true}}
function start() R.start_project() end
function update(dt) R.update(dt) end
