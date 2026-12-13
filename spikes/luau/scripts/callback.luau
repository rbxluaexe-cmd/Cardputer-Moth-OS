-- C -> Lua: returns an update(dt) function the host calls once per "entity tick".
local state = { t = 0, n = 0 }
return function(dt)
    state.t += dt
    state.n += 1
    return state.n
end
