-- Points jumping around, negative coordinates included; every query is compared with a brute-force scan.
local seed = 777
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local N = 300
local heads, next = {}, {}
local xs, zs, out = table.create(N, 0), table.create(N, 0), {}
for round = 1, 60 do
	for id = 1, N do
		xs[id], zs[id] = (random() - 0.5) * 400, (random() - 0.5) * 400
	end
	BUILD(heads, next, xs, zs, 1 / 8)
	for query = 1, 10 do
		local x, z, radius = (random() - 0.5) * 400, (random() - 0.5) * 400, if query == 10 then 1000 else random() * 40
		local found = FIND(heads, next, xs, zs, 1 / 8, x, z, radius, out)
		local seen = {}
		for k = 1, found do
			assert(not seen[out[k]], "an id was reported twice")
			seen[out[k]] = true
		end
		for id = 1, N do
			local dx, dz = xs[id] - x, zs[id] - z
			assert((seen[id] == true) == (dx * dx + dz * dz <= radius * radius), "matches the scan")
		end
	end
end

-- Fewer points than before: the old ones are gone.
xs, zs = { 0 }, { 0 }
BUILD(heads, next, xs, zs, 1 / 8)
assert(FIND(heads, next, xs, zs, 1 / 8, 0, 0, 1000, out) == 1, "rebuilding forgets")
