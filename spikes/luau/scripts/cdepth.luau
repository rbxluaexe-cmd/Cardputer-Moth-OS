-- Worst-case native stack: __index metamethods recurse through C (luaV_gettable -> luaD_call ->
-- luau_execute) until LUAI_MAXCCALLS stops it with "C stack overflow". string.format at every
-- level puts a big C frame (str_format) on top as well.
local depth = 0
local mt = {}
mt.__index = function(t, k)
    depth = k
    local s = string.format("%d %s %5.2f", k, "lvl", k * 0.5)
    return setmetatable({}, mt)[k + #s - #s + 1]
end
local ok, err = pcall(function()
    return setmetatable({}, mt)[1]
end)
return depth, if ok then "no error" else tostring(err)
