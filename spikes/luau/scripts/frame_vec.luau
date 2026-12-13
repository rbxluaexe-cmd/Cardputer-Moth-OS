-- (d) game-like frame with the native vector type (3 x float, value type, no allocation):
-- n entities, rotate around Y and integrate velocity, for `frames` frames.
local n, frames = ...
local pos = table.create(n)
local vel = table.create(n)
for i = 1, n do
    pos[i] = vector.create(i, i * 0.5, -i)
    vel[i] = vector.create(1, 0.5, 0.25)
end
local dt = 1 / 60
for f = 1, frames do
    local a = f * 0.01
    local c, s = math.cos(a), math.sin(a)
    for i = 1, n do
        local p = pos[i]
        local x = p.x * c - p.z * s
        local z = p.x * s + p.z * c
        pos[i] = vector.create(x, p.y, z) + vel[i] * dt
    end
end
local sum = 0
for i = 1, n do
    local p = pos[i]
    sum += p.x + p.y + p.z
end
return sum
