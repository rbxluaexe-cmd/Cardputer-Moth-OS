--@expect status=ticks ticks=100000 time=0 message=tick limit
-- The tick limit (VM safepoints: loop back-edges, calls, returns) as an alternative to wall time.
local i = 0
repeat
    i += 1
until false
