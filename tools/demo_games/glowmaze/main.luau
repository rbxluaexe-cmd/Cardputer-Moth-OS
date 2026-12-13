-- Glowmaze: roll the orb through a neon maze, pick up every gem, then reach the portal. Best time is saved.
-- Keys: up / down (; .) roll forward / back, left / right (, /) turn, space = dash. ESC = pause menu.
local M = require("maze")

local S, N, ORG = M.size, M.n, M.origin
local R = 0.4 -- orb radius
local HALF = S / 2

local ball, portal, beacon
local ROWS = M.rows -- the maze as strings: no table of 169 cells (memory is precious)
local gems = {}
local state = "play"
local got = 0
local t_start = 0
local elapsed = 0
local best = nil
local new_best = false
local heading = 180 -- degrees, the camera convention: 0 looks along -Z, positive turns left
local cam_yaw = 180
local vx, vz = 0, 0
local roll = 0
local dash = 1
local msg, msg_t = "", 0
local open = false

local function is_wall(i, j)
	if i < 0 or j < 0 or i >= N or j >= N then
		return true
	end
	return string.byte(ROWS[j + 1], i + 1) == 35 -- '#'
end

local function say(text, secs)
	msg, msg_t = text, secs
end

local function reset()
	for _, g in gems do
		if g.obj then
			g.obj:destroy()
		end
	end
	gems = {}
	for k, p in M.gems do
		gems[k] = { obj = scene.spawn("gem", p[1], 0.6, p[2]), phase = k * 0.8 }
	end
	ball.x, ball.y, ball.z = M.start[1], R, M.start[2]
	heading, cam_yaw = M.start_heading, M.start_heading
	vx, vz, roll, dash = 0, 0, 0, 1
	got, elapsed, new_best = 0, 0, false
	t_start = time.now()
	state = "play"
	open = false
	portal.color = 0xFF4060
	beacon.color = 0xFF4060
	say(`FIND {#gems} GEMS`, 2.5)
end

function start()
	ball = scene.find("ball")
	portal = scene.find("portal")
	beacon = scene.find("beacon")
	best = save.get("best")
	reset()
end

-- push the orb out of the wall blocks around it; returns which axes were hit
local function collide_walls(x, z)
	local ci = math.floor((x - ORG) / S + 0.5)
	local cj = math.floor((z - ORG) / S + 0.5)
	local hx, hz = false, false
	for j = cj - 1, cj + 1 do
		for i = ci - 1, ci + 1 do
			if is_wall(i, j) then
				local bx, bz = ORG + i * S, ORG + j * S
				local px = math.clamp(x, bx - HALF, bx + HALF)
				local pz = math.clamp(z, bz - HALF, bz + HALF)
				local dx, dz = x - px, z - pz
				local d2 = dx * dx + dz * dz
				if d2 < R * R and d2 > 1e-9 then
					local d = math.sqrt(d2)
					local push = (R - d) / d
					x += dx * push
					z += dz * push
					if math.abs(dx) > math.abs(dz) then
						hx = true
					else
						hz = true
					end
				end
			end
		end
	end
	return x, z, hx, hz
end

local function physics(dt)
	local h = math.rad(heading)
	local fx, fz = -math.sin(h), -math.cos(h)
	local acc = 0
	if input.down("up") or input.down("w") then
		acc = 9
	elseif input.down("down") or input.down("s") then
		acc = -6
	end
	vx += fx * acc * dt
	vz += fz * acc * dt
	if input.pressed("space") and dash >= 1 then
		vx += fx * 6
		vz += fz * 6
		dash = 0
		sound.beep(300, 60)
	end
	dash = math.min(1, dash + dt / 2.5)
	local drag = math.exp(-1.6 * dt) -- rolling friction
	vx *= drag
	vz *= drag
	local sp = math.sqrt(vx * vx + vz * vz)
	if sp > 9 then
		vx, vz = vx * 9 / sp, vz * 9 / sp
	end
	-- substeps: never move more than a quarter of the radius at once (no tunnelling through corners)
	local steps = math.max(1, math.ceil(sp * dt / (R * 0.25)))
	local sdt = dt / steps
	local x, z = ball.x, ball.z
	for _ = 1, steps do
		x += vx * sdt
		z += vz * sdt
		local hx, hz
		x, z, hx, hz = collide_walls(x, z)
		if hx then
			vx = -vx * 0.35
		end
		if hz then
			vz = -vz * 0.35
		end
	end
	local moved = math.sqrt((x - ball.x) ^ 2 + (z - ball.z) ^ 2)
	ball.x, ball.z = x, z
	-- roll: the orb turns about the axis across its motion
	if sp > 0.05 then
		ball.ry = math.deg(math.atan2(-vx, -vz))
		roll -= math.deg(moved / R)
		ball.rx = roll % 360
	end
end

local function steer(dt)
	local turn = 0
	if input.down("left") or input.down("a") then
		turn += 1
	end
	if input.down("right") or input.down("d") then
		turn -= 1
	end
	heading = (heading + turn * 150 * dt) % 360
	-- the camera follows the heading smoothly (shortest way round)
	local diff = (heading - cam_yaw + 540) % 360 - 180
	cam_yaw = (cam_yaw + diff * math.min(1, dt * 7)) % 360
end

local function place_camera(dt, orbit)
	local yaw = orbit or cam_yaw
	local h = math.rad(yaw)
	local back, up = 3.8, 2.3
	local dx, dy, dz = math.sin(h) * back, up, math.cos(h) * back
	local len = math.sqrt(dx * dx + dy * dy + dz * dz)
	-- keep the orb in view: if a wall is between the orb and the camera, come closer
	local hit, d = ray(ball.x, ball.y + 0.3, ball.z, dx, dy, dz, len, ball)
	local k = 1
	if hit and d then
		k = math.max(0.35, (d - 0.3) / len)
	end
	camera.x = ball.x + dx * k
	camera.y = ball.y + 0.3 + dy * k
	camera.z = ball.z + dz * k
	camera:look_at(ball.x, ball.y + 0.35, ball.z)
end

local function centered(text, y, color, size)
	local w = hud.width(text, size)
	hud.text((240 - w) / 2, y, text, color, size)
end

function update(dt)
	local t = time.now()
	for k, g in gems do
		if g.obj then
			g.obj:turn(0, 140 * dt, 0)
			g.obj.y = 0.6 + 0.12 * math.sin(t * 3 + g.phase)
		end
	end
	beacon:turn(0, (open and 220 or 40) * dt, 0)

	if state == "play" then
		steer(dt)
		physics(dt)
		elapsed = t - t_start
		for _, g in gems do
			if g.obj and collide(ball, g.obj) then
				g.obj:destroy()
				g.obj = nil
				got += 1
				sound.beep(880 + got * 90, 70)
				if got == #gems then
					open = true
					portal.color = 0x40FF90
					beacon.color = 0x40FF90
					say("PORTAL OPEN!", 2.5)
					sound.beep(520, 250)
				else
					say(`{#gems - got} TO GO`, 1.0)
				end
			end
		end
		if open and collide(ball, portal) then
			state = "won"
			vx, vz = 0, 0
			if best == nil or elapsed < best then
				best = elapsed
				new_best = true
				save.set("best", best)
			end
			sound.beep(1320, 300)
		end
		place_camera(dt)
	else
		-- won: slow orbit around the orb
		place_camera(dt, (t * 25) % 360)
		if input.pressed("enter") or input.pressed("space") then
			reset()
		end
	end

	-- HUD
	hud.text(6, 4, `GEMS {got}/{#gems}`, 0x7CF7C9)
	local tt = string.format("%.1f", elapsed)
	hud.text(234 - hud.width(tt), 4, tt, 0xFFFFFF)
	if best then
		local b = string.format("BEST %.1f", best)
		hud.text(234 - hud.width(b, 1), 24, b, 0xFFD166, 1)
	end
	hud.text(6, 110, "DASH", dash >= 1 and 0xFFB347 or 0x8090A0, 1)
	hud.bar(6, 126, 48, 4, dash, dash >= 1 and 0xFFB347 or 0x8090A0)
	if state == "won" then
		centered("ESCAPED!", 36, 0x40FF90, 3)
		centered(string.format("%.1f s", elapsed), 64, 0xFFFFFF, 2)
		if new_best then
			centered("NEW BEST", 86, 0xFFD166, 1)
		end
		centered("ENTER play again", 104, 0xC0C8D8, 1)
	elseif msg_t > 0 then
		msg_t -= dt
		centered(msg, 44, 0xFFFFFF, 2)
	end
end
