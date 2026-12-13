-- Binding overhead: empty loop vs calling a Lua function vs calling the C function draw_pixel.
local n = ...
local fns = { pixel = function(x, y, c) end } -- in a table so -O2 cannot inline it
local lua_pixel = fns.pixel
local draw_pixel = draw_pixel
local t0 = os.clock()
for i = 1, n do
end
local t1 = os.clock()
for i = 1, n do
    lua_pixel(i % 240, i % 135, i)
end
local t2 = os.clock()
for i = 1, n do
    draw_pixel(i % 240, i % 135, i)
end
local t3 = os.clock()
return draw_pixel_count(), t1 - t0, t2 - t1, t3 - t2
