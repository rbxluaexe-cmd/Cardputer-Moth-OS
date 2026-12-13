-- (c) string building: N formatted pieces joined with table.concat, then N single-char
-- appends with .. (quadratic copying on purpose: what naive game code does).
local n = ...
local parts = table.create(n)
for i = 1, n do
    parts[i] = "item" .. i
end
local joined = table.concat(parts, ",")
local s = ""
for i = 1, n do
    s ..= string.char(97 + i % 26)
end
local f = string.format("%d:%s:%s", #joined, s:sub(1, 8), string.upper(s:sub(-4)))
return #joined + #s + #f
