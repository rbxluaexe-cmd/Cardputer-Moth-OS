--@expect status=stopped stop_after=200 time=0 message=script stopped
-- The stop flag (ESC on the device) ends a script with no time limit, even one that catches errors with pcall:
-- the stop is raised again at the next safepoint until the script is gone.
local caught = 0
while true do
    local ok = pcall(function()
        while true do
        end
    end)
    if not ok then
        caught += 1
    end
end
