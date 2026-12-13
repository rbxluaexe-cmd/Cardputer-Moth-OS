-- (e) closures + many small tables; 1% survive, then half the survivors are dropped.
local n = ...
local keep = {}
local sum = 0
for i = 1, n do
    local t = { i, i + 1, x = i }
    local f = function()
        return t[1] + t.x
    end
    sum += f()
    if i % 100 == 0 then
        keep[#keep + 1] = t
    end
end
for i = 1, #keep, 2 do
    keep[i] = false
end
return sum + #keep
