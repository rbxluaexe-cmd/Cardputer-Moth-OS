--@expect status=ok print=fib(25) = 75025
-- Recursive Fibonacci: function-call speed. fib(25) = 242,785 calls. The host times the run.
local function fib(n: number): number
    if n < 2 then
        return n
    end
    return fib(n - 1) + fib(n - 2)
end

print(`fib(25) = {fib(25)}`)
