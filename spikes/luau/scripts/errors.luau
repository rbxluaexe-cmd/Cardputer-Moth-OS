-- Error paths (longjmp): error(), a C argument error, runaway recursion, nil index.
local ok1 = pcall(function()
    error("boom")
end)
local ok2, e2 = pcall(function()
    return draw_pixel("not a number", 1, 2)
end)
local function rec(k)
    return rec(k + 1) + 1
end
local ok3, e3 = pcall(rec, 1)
local ok4 = pcall(function()
    local t = nil
    return t.x
end)
local mask = (if ok1 then 0 else 1) + (if ok2 then 0 else 2) + (if ok3 then 0 else 4) + (if ok4 then 0 else 8)
return mask, tostring(e2), tostring(e3)
