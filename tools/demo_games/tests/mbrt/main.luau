-- micro:bit runtime edge cases (hand-written against the firmware's `mb` library, not converted by Moth Link).
-- Prints "MB RT OK" when every check passes, else the first failure.
require("microbit"); mb.open("__list __mul __print __get __set len range str Image")
__start(function()
  local fail = nil
  local function check(ok, what) if not ok and not fail then fail = what end end

  -- str() of a list longer than Luau's 512-byte string buffer, with a nested list, a dict and two 25 x 25
  -- images inside: the buffer's stack slot must stay where Luau expects it
  local big = __list({}, 0)
  for i = 0, 29 do big:append(i) end
  big:append(__list({[0] = "x", "y"}, 2))
  big:append({k = 1})
  big:append(Image(25, 25))
  big:append(Image(25, 25))   -- the buffer grows again after the first image
  local t = str(big)
  check(string.sub(t, 1, 10) == "[0, 1, 2, ", "str(list) start")
  check(string.find(t, "29, ['x', 'y'], table", 1, true) ~= nil, "str(list) nested")
  check(string.sub(t, -3) == "')]" and #t > 1400, "str(list) end")
  t = nil
  big = nil

  -- an Image whose fields the program changed must not reach past its pixels
  local bad = Image(5, 5)
  bad.w = 25; bad.h = 25
  check(not pcall(function() bad:set_pixel(24, 24, 9) end), "Image with a wrong size")
  bad = Image(5, 5)
  bad.s = nil
  check(not pcall(function() bad:get_pixel(0, 0) end), "Image without pixels")

  -- sizes from numbers that do not fit an int
  check(not pcall(function() return range(0 / 0) end), "range(nan)")
  check(not pcall(function() return __mul(__list({[0] = 1, 2, 3}, 3), 1e9) end), "list * 1e9")
  check(not pcall(function() return __mul("ab", 2147483648) end), "str * 2^31")
  check(len(__mul(__list({[0] = 1, 2}, 2), 3)) == 6, "list * 3")
  check(__mul("", 1e9) == "" and len(__mul(__list({}, 0), 1e9)) == 0, "empty * 1e9")

  __print(fail or "MB RT OK")
end, false)
