--!strict
-- 8,192 grass blades in a 128 x 128 stud area and 32 players walking through it.
-- Each frame the players splat a 3-stud push into a 1-stud field, the field
-- decays, and every blade reads its cell. lms score bench.luau --per 30

local InfluenceField = require("./InfluenceField")

local BLADES, PLAYERS = 8192, 32
local field = InfluenceField.new(0, 0, 1, 128, 128)

local seed = 9
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

-- Blades never move, so each one's cell is computed once.
local bladeCell = table.create(BLADES, 0)
local bendX, bendZ = table.create(BLADES, 0), table.create(BLADES, 0)
for i = 1, BLADES do
	bladeCell[i] = field:cellAt(random() * 128, random() * 128)
end

local px, pz = table.create(PLAYERS, 0), table.create(PLAYERS, 0)
local vx, vz = table.create(PLAYERS, 0), table.create(PLAYERS, 0)
for p = 1, PLAYERS do
	px[p], pz[p] = random() * 128, random() * 128
	vx[p], vz[p] = (random() - 0.5) * 0.5, (random() - 0.5) * 0.5
end

for frame = 1, 30 do
	for p = 1, PLAYERS do
		px[p] = (px[p] + vx[p]) % 128
		pz[p] = (pz[p] + vz[p]) % 128
		field:splat(px[p], pz[p], 3, 1)
	end
	field:decay(0.9, 0.01)
	local pushX, pushZ = field.PushX, field.PushZ
	for i, cell in bladeCell do
		bendX[i] = pushX[cell]
		bendZ[i] = pushZ[cell]
	end
end
