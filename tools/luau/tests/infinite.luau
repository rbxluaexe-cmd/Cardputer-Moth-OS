--@expect status=timeout time=300 message=time limit
-- An infinite loop must not hang the device: the time limit stops it.
local n = 0
while true do
    n += 1
end
