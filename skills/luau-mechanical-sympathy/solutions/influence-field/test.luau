--!strict
-- Splats checked cell by cell against the formula, the strongest push winning,
-- decay clearing cells and the active list matching the non-zero cells.

local InfluenceField = require("./InfluenceField")

local field = InfluenceField.new(-10, 20, 0.5, 40, 30) -- 20 x 15 studs

local function expected(sources: { { number } }, cx: number, cz: number): (number, number, number)
	local best, px, pz = 0, 0, 0
	for _, s in sources do
		local dx, dz = cx - s[1], cz - s[2]
		local d = math.sqrt(dx * dx + dz * dz)
		local push = s[4] - d * s[4] / s[3]
		if push > best then
			best = push
			px, pz = if d > 0 then dx / d * push else 0, if d > 0 then dz / d * push else 0
		end
	end
	return best, px, pz
end

local function checkActive()
	local count = 0
	for cell = 1, 40 * 30 do
		if field.Strength[cell] ~= 0 then
			count += 1
			assert(field.Active[field.Slot[cell]] == cell, "active cell is listed")
		else
			assert(field.Slot[cell] == 0 and field.PushX[cell] == 0 and field.PushZ[cell] == 0, "empty cell is clear")
		end
	end
	assert(count == field.ActiveCount, "active count")
end

-- Two overlapping sources, one partly outside the field, one exactly on a cell centre.
local sources = { { -8.3, 21.1, 3, 1 }, { -6.25, 22.75, 2, 2 }, { 9.5, 34.9, 4, 1 } }
for _, s in sources do
	field:splat(s[1], s[2], s[3], s[4])
end
for cz = 0, 29 do
	for cx = 0, 39 do
		local x, z = -10 + (cx + 0.5) * 0.5, 20 + (cz + 0.5) * 0.5
		local cell = field:cellAt(x, z)
		assert(cell == cz * 40 + cx + 1, "cell numbering")
		local s, px, pz = expected(sources, x, z)
		assert(math.abs(field.Strength[cell] - s) < 1e-9, "strength")
		local fx, fz = field:sample(x, z)
		assert(math.abs(fx - px) < 1e-9 and math.abs(fz - pz) < 1e-9, "push")
	end
end
checkActive()

assert(field:cellAt(-10.01, 25) == 0 and field:cellAt(10, 25) == 0, "outside is cell 0")
local ox, oz = field:sample(100, 100)
assert(ox == 0 and oz == 0, "outside samples nothing")

-- Decay: values shrink together and cells below the threshold are cleared.
local before = field.ActiveCount
for _ = 1, 10 do
	field:decay(0.8, 0.05)
	checkActive()
end
assert(field.ActiveCount < before, "some cells were cleared")
for _ = 1, 100 do
	field:decay(0.8, 0.05)
end
assert(field.ActiveCount == 0, "the field fades out completely")
checkActive()
