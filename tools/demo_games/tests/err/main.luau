-- Simulator test fixture: a runtime error on frame 10 (the device must show main.luau:12 and keep running).
local n = 0

function update(dt)
	n += 1
	hud.text(4, 4, "frame " .. n, 0xFFFFFF)
	if n == 10 then
		print("about to fail")
		local t = nil
		local function boom()
			return t.field
		end
		return boom()
	end
end
