--@expect status=memory after=alive message=not enough memory
-- Growing data until the budget is hit: a clean "not enough memory" error, and the VM stays usable (the test
-- runner calls alive() in the same VM afterwards).
function alive()
    return 1
end

local hoard = {}
local i = 0
while true do
    i += 1
    hoard[i] = { i, i, i, i }
end
