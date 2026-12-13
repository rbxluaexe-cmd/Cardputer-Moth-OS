-- (b) table.insert N numbers, read them back, update in place, plus a hash part of N/10 keys.
local n = ...
local t = {}
for i = 1, n do
    table.insert(t, i * 0.5)
end
local s = 0
for i = 1, n do
    s += t[i]
end
for i = 1, #t do
    t[i] = t[i] + 1
end
for i = 1, n do
    s += t[i]
end
local h = {}
local m = n // 10
for i = 1, m do
    h[i * 7919] = i
end
for i = 1, m do
    s += h[i * 7919]
end
return s
