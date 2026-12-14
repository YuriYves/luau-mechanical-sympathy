--!strict
-- 1,000 agents in a 512 x 512 area: each frame every agent moves a little and
-- looks for neighbours within 8 studs. lms score bench.luau --per 20

local SpatialGrid = require("./SpatialGrid")

local N = 1000
local grid = SpatialGrid.new(8, N)
local xs, zs = table.create(N, 0), table.create(N, 0)
local vx, vz = table.create(N, 0), table.create(N, 0)
local out = table.create(64, 0)

local seed = 42
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

for id = 1, N do
	xs[id], zs[id] = random() * 512, random() * 512
	vx[id], vz[id] = random() - 0.5, random() - 0.5
	grid:insert(id, xs[id], zs[id])
end

local neighbours = 0
for frame = 1, 20 do
	for id = 1, N do
		local x, z = xs[id] + vx[id], zs[id] + vz[id]
		xs[id], zs[id] = x, z
		grid:move(id, x, z)
	end
	for id = 1, N do
		neighbours += grid:queryRadius(xs[id], zs[id], 8, out)
	end
end
assert(neighbours > 0)
