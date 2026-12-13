-- (a) recursive fib. Lua-to-Lua calls do not use native stack in Luau.
local n = ...
local function fib(k: number): number
    if k < 2 then
        return k
    end
    return fib(k - 1) + fib(k - 2)
end
return fib(n)
