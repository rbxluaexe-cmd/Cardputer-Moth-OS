--@expect status=ok print=13659
-- Tables, strings and closures: the everyday mix of a game script.

-- tables: array + hash, insert/remove, sort, ipairs/pairs
local list = {}
for i = 1, 200 do
    table.insert(list, (i * 37) % 101)
end
table.sort(list)
local sum = 0
for _, v in ipairs(list) do
    sum += v
end
local map = {}
for i = 1, 50 do
    map["k" .. i] = i * 2
end
local msum = 0
for k, v in pairs(map) do
    msum += v
end
table.remove(list, 1)

-- strings: format, concat, find/gsub, rep, upper, split
local parts = {}
for i = 1, 20 do
    parts[#parts + 1] = string.format("%02d:%s", i, string.char(64 + i))
end
local joined = table.concat(parts, ",")
local count = select(2, joined:gsub(",", ";"))
local words = ("alpha beta gamma delta"):split(" ")
local up = string.upper(words[3])
local found = string.find(joined, "10:J", 1, true)

-- closures: counters with upvalues, higher-order functions
local function counter(step)
    local n = 0
    return function()
        n += step
        return n
    end
end
local c1, c3 = counter(1), counter(3)
for _ = 1, 10 do
    c1()
    c3()
end
local function map_fn(t, f)
    local out = table.create(#t)
    for i, v in t do
        out[i] = f(v)
    end
    return out
end
local doubled = map_fn({ 1, 2, 3, 4 }, function(x)
    return x * 2
end)

-- vector type (native 3-float values, no table allocation)
local v = vector.create(1, 2, 3) * 2
local vlen = math.floor(vector.magnitude(v) * 100)

local checksum = sum + msum + count + #words + #up + (found or 0) + c1() + c3() + doubled[4] + #list + vlen
print("sum", sum, "msum", msum, "count", count, "found", found, "c1", c1(), "vlen", vlen)
print("checksum", checksum)
