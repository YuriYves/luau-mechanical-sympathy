--!strict
-- 8,000 grass tips in a 128 x 128 area pushed out of 4 player capsules per frame.
-- lms score bench.luau --per 30

local Sdf = require("./Sdf")

local N = 8000
local seed = 11
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local rest = table.create(N, vector.zero)
local tips = table.create(N, vector.zero)
for i = 1, N do
	rest[i] = vector.create(random() * 128, 1, random() * 128)
end

local starts, ends, radii = table.create(4, vector.zero), table.create(4, vector.zero), table.create(4, 1)
local moved = 0
for frame = 1, 30 do
	for p = 1, 4 do
		local x, z = (p * 31 + frame * 0.5) % 128, (p * 57 + frame * 0.3) % 128
		starts[p] = vector.create(x, 0, z)
		ends[p] = vector.create(x, 5, z)
	end
	table.move(rest, 1, N, 1, tips)
	moved += Sdf.pushOutOfCapsules(tips, N, starts, ends, radii, 0.2)
end
assert(moved > 0)
