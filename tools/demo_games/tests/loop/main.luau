-- Simulator test fixture: update() never returns after 0.2 s (the time limit must stop it).
function update(dt)
	hud.text(4, 4, "about to hang", 0xFFFFFF)
	if time.now() > 0.2 then
		while true do
		end
	end
end
