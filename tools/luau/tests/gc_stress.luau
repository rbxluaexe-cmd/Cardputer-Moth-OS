--@expect status=ok print=gc done
-- GC stress: 20,000 short-lived tables, closures and strings. Must stay inside the 48 KB budget because the
-- collector keeps up (Luau has no emergency GC: if it falls behind, the budget is hit).
local keep = {}
local total = 0
for i = 1, 20000 do
    local t = { x = i, y = i * 2, name = "obj" .. i }
    local f = function()
        return t.x + t.y
    end
    total += f()
    if i % 1000 == 0 then
        keep[#keep + 1] = t.name -- a few survivors
    end
end
print("gc done", 20000, "total", total, "kept", #keep, "heap KB", math.floor(gcinfo()))
