-- Simulator fixture (tools/sim/scripts/game_sprites.txt): hud.sprite / hud.rect with the sheet sprites.jsp
-- (made by tools/demo_games/gen_fixtures.ts: sprite 0 = 16 x 16 ring, sprite 1 = 24 x 12 arrow). Prints "SPRITES OK".
local x = 0

function start()
	local w, h = hud.sprite_size(0)
	assert(w == 16 and h == 16, "size 0: " .. tostring(w) .. " " .. tostring(h))
	w, h = hud.sprite_size(1)
	assert(w == 24 and h == 12, "size 1")
	assert(hud.sprite_size(2) == nil, "sprite 2 must not exist")
	assert(not pcall(sensor.accel), "sensor needs sensors: true")
	print("SPRITES OK")
end

function update(dt)
	x = (x + 60 * dt) % 200
	hud.rect(0, 100, 240, 35, 0x203040)
	hud.sprite(0, math.floor(x), 60)
	hud.sprite(1, 120, 20)
	hud.sprite(1, 150, 20, true)
	hud.sprite(0, 230, 128) -- partly off screen
end
