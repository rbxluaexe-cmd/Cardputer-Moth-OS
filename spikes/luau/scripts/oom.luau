-- Unbounded allocation; the host caps the allocator, so this must end in a clean memory error.
local t = {}
local i = 0
while true do
    i += 1
    t[i] = { i, i }
end
