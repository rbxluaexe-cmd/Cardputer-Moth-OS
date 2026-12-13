-- (d') same frame with {x,y,z} tables mutated in place (numbers are doubles here).
local n, frames = ...
local pos = table.create(n)
local vel = table.create(n)
for i = 1, n do
    pos[i] = { x = i, y = i * 0.5, z = -i }
    vel[i] = { x = 1, y = 0.5, z = 0.25 }
end
local dt = 1 / 60
for f = 1, frames do
    local a = f * 0.01
    local c, s = math.cos(a), math.sin(a)
    for i = 1, n do
        local p, v = pos[i], vel[i]
        local x = p.x * c - p.z * s
        local z = p.x * s + p.z * c
        p.x = x + v.x * dt
        p.y = p.y + v.y * dt
        p.z = z + v.z * dt
    end
end
local sum = 0
for i = 1, n do
    local p = pos[i]
    sum += p.x + p.y + p.z
end
return sum
