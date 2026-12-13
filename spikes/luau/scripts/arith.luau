-- Per-op cost: a double multiply-add loop vs a float vector multiply-add loop.
local n = ...
local t0 = os.clock()
local s = 0
for i = 1, n do
    s += i * 0.5
end
local t1 = os.clock()
local v = vector.zero
local d = vector.create(0.5, 0.25, 0.125)
for i = 1, n do
    v += d * 1.5
end
local t2 = os.clock()
local e = 0
for i = 1, n do
end
local t3 = os.clock()
return s + v.x, t1 - t0, t2 - t1, t3 - t2
