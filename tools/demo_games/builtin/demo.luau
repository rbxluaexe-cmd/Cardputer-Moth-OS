-- STUDIO "3D": the built-in demo (bench scene). The camera circles the village on its own; any arrow key takes over.
-- Keys: up / down (; .) fly forward / back, left / right (, /) turn, a / z up / down, q / e look up / down,
-- space = back to the tour. ESC = pause menu.
local fly = false
local yaw, pitch = 0, -24
local frames, acc, fps = 0, 0, 0
local trees = {}

function start()
	camera.fov = 60
	-- a few trees sway (the scene has many objects called "crown")
end

local function tour(t)
	local a = t * 0.25
	camera.x = math.sin(a) * 13
	camera.z = math.cos(a) * 13
	camera.y = 6 + math.sin(t * 0.4) * 1.5
	camera:look_at(0, 0.5, 0)
end

function update(dt)
	local t = time.now()
	for _, k in { "up", "down", "left", "right", "a", "z", "q", "e" } do
		if input.down(k) then
			if not fly then
				fly = true
				yaw, pitch = camera.yaw, camera.pitch
			end
		end
	end
	if input.pressed("space") then
		fly = false
	end
	if fly then
		if input.down("left") then yaw += 90 * dt end
		if input.down("right") then yaw -= 90 * dt end
		if input.down("q") then pitch = math.min(80, pitch + 60 * dt) end
		if input.down("e") then pitch = math.max(-80, pitch - 60 * dt) end
		local h = math.rad(yaw)
		local sp = 0
		if input.down("up") then sp = 6 end
		if input.down("down") then sp = -6 end
		camera.x += -math.sin(h) * sp * dt
		camera.z += -math.cos(h) * sp * dt
		if input.down("a") then camera.y += 4 * dt end
		if input.down("z") then camera.y = math.max(0.5, camera.y - 4 * dt) end
		camera.yaw, camera.pitch = yaw, pitch
	else
		tour(t)
	end

	frames += 1
	acc += dt
	if acc >= 0.5 then
		fps = frames / acc
		frames, acc = 0, 0
	end
	hud.text(4, 2, "3D DEMO", 0xFFFFFF)
	hud.text(4, 22, string.format("%d fps", math.floor(fps + 0.5)), 0xB8F28C, 1)
	hud.text(4, 120, fly and "space: tour" or "arrows: fly", 0xD0D8E8, 1)
end
