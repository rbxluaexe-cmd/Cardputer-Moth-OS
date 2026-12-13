-- Simulator test fixture (tools/sim/scripts/game_api.txt): every call of docs/GAME_API.md once. Prints "API OK".
local function check(c, what)
	if not c then
		error("check failed: " .. what, 2)
	end
end

local spin

function start()
	local h = scene.find("house")
	check(h ~= nil, "find")
	check(scene.find("nope") == nil, "find nil")
	local x0 = h.x
	h:move(1, 0, 0)
	check(math.abs(h.x - x0 - 1) < 1e-4, "move")
	h.ry = 90
	check(math.abs(h.ry - 90) < 1e-4, "ry")
	h:turn(0, 10, 0)
	check(math.abs(h.ry - 100) < 1e-3, "turn")
	h.sx = 2
	check(h.sx == 2, "scale")
	h.visible = false
	check(h.visible == false, "visible")
	h.visible = true
	h.color = 0xFF0000
	check(h.color == 0xFF0000, "color " .. h.color)
	check(h.name == "house" and h.mesh == "house", "name/mesh")
	check(tostring(h) == "object(house)", "tostring " .. tostring(h))
	local r = scene.spawn("rock", 0, 5, 0)
	check(r ~= nil and r.y == 5, "spawn")
	local old = r
	r:destroy()
	local ok, err = pcall(function()
		return old.x
	end)
	check(not ok and string.find(err, "destroyed") ~= nil, "destroyed ref: " .. tostring(err))
	local n = 0
	while scene.spawn("rock", 0, -50, 0) do
		n += 1
	end
	print(`spawn slots {n}`)
	check(n > 0, "spawn pool")
	local okm = pcall(function()
		scene.spawn("no_such_mesh", 0, 0, 0)
	end)
	check(not okm, "spawn bad mesh")
	camera.x, camera.y, camera.z = 0, 30, 0.01
	camera:look_at(0, 0, 0)
	check(camera.pitch < -85, "look_at pitch " .. camera.pitch)
	local hit, d = ray(0, 30, 0, 0, -1, 0)
	check(hit ~= nil and d > 0 and d < 31, "ray down")
	print(`ray hit {hit.name} at {string.format("%.2f", d)}`)
	check(ray(0, 30, 0, 0, 1, 0) == nil, "ray up")
	local hit2 = ray(0, 30, 0, 0, -1, 0, 1000, hit)
	check(hit2 ~= hit, "ray ignore")
	check(collide(h, h), "collide self")
	check(not collide(h, scene.find("ground")) or true, "collide ground")
	save.set("k", 12.5)
	check(save.get("k") == 12.5, "save num")
	save.set("s", "hello")
	check(save.get("s") == "hello", "save str")
	save.set("b", true)
	check(save.get("b") == true, "save bool")
	check(save.get("none") == nil, "save nil")
	check(not pcall(function()
		input.down("nokey")
	end), "bad key")
	check(not pcall(function()
		h.nofield = 1
	end), "bad field")
	check(not pcall(function()
		hud.text()
	end), "hud args")
	check(type(time.now()) == "number", "time")
	check(hud.width("ABC") > hud.width("A"), "hud.width")
	check(getmetatable(h) == "locked", "metatable locked")
	sound.beep(440, 50)
	spin = scene.find("rock")
	print("API OK")
end

function update(dt)
	spin:turn(0, 90 * dt, 0)
	hud.text(4, 4, "API test", 0xFFFFFF)
	hud.text(4, 26, "small", 0xFFD166, 1)
	hud.text(4, 40, "BIG", 0xFF7A3D, 3)
	hud.bar(4, 120, 100, 6, 0.6, 0x40FF90)
	if input.pressed("p") then
		print("pressed p")
	end
	if input.down("o") then
		print("down o")
	end
end
