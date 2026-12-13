--@expect status=error message=error.luau:12: attempt to index nil
-- A runtime error reports file and line (bytecode compiled with -g1, the luau-compile default).
local function find_player(name: string)
    if name == "me" then
        return { hp = 10 }
    end
    return nil
end

local function damage(name: string, amount: number)
    local p = find_player(name)
    p.hp -= amount -- line 12: p is nil for "you"
end

damage("me", 1)
print("first call ok")
damage("you", 1)
print("never printed")
