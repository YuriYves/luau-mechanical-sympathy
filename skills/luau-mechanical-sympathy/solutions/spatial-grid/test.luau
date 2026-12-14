--!strict
-- Random inserts, moves and removes, including negative coordinates; every
-- query is compared with a brute-force scan.

local SpatialGrid = require("./SpatialGrid")

local seed = 777
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local N = 300
local grid = SpatialGrid.new(8, 200) -- ids past the capacity too
local present = table.create(N, false)
local xs, zs = table.create(N, 0), table.create(N, 0)
local out = {}

local function check(x: number, z: number, radius: number)
	local found = grid:queryRadius(x, z, radius, out)
	local seen = {}
	for i = 1, found do
		local id = out[i]
		assert(not seen[id], "an id was reported twice")
		seen[id] = true
		assert(present[id], "reported an absent id")
		local dx, dz = xs[id] - x, zs[id] - z
		assert(dx * dx + dz * dz <= radius * radius, "reported an id out of range")
	end
	local expected = 0
	for id = 1, N do
		if present[id] then
			local dx, dz = xs[id] - x, zs[id] - z
			if dx * dx + dz * dz <= radius * radius then
				expected += 1
				assert(seen[id], "missed an id in range")
			end
		end
	end
	assert(found == expected)
end

for step = 1, 4000 do
	local id = math.floor(random() * N) + 1
	local roll = random()
	if roll < 0.15 then
		grid:remove(id)
		present[id] = false
	elseif roll < 0.6 then
		local x, z = (random() - 0.5) * 400, (random() - 0.5) * 400
		grid:insert(id, x, z)
		present[id], xs[id], zs[id] = true, x, z
	elseif present[id] then
		local x, z = xs[id] + (random() - 0.5) * 20, zs[id] + (random() - 0.5) * 20
		grid:move(id, x, z)
		xs[id], zs[id] = x, z
	end
	if step % 10 == 0 then
		check((random() - 0.5) * 400, (random() - 0.5) * 400, random() * 40)
	end
end

local count = 0
for id = 1, N do
	if present[id] then
		count += 1
	end
end
assert(grid.Count == count, "count")
check(0, 0, 1000)
