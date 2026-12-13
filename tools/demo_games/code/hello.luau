-- STUDIO Code sample: copy hello.luac to /janus/code/ on the card.
print("Hello from Luau on the Cardputer!")
local primes = {}
for n = 2, 60 do
	local p = true
	for d = 2, math.floor(math.sqrt(n)) do
		if n % d == 0 then
			p = false
			break
		end
	end
	if p then
		table.insert(primes, n)
	end
end
print("primes: " .. table.concat(primes, " "))
local t = os.clock()
local s = 0
for i = 1, 200000 do
	s += i % 7
end
print(string.format("sum %d in %.0f ms", s, (os.clock() - t) * 1000))
print(`{#primes} primes below 60`)
