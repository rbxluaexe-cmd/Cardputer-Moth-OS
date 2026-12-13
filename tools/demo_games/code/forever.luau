-- STUDIO Code sample: runs until ESC (tests stopping a script).
local i = 0
while true do
	i += 1
	if i % 1000000 == 0 then
		print("still running " .. i)
	end
end
