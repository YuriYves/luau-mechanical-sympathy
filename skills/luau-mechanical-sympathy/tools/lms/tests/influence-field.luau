-- Splats checked cell by cell against the formula, the strongest push winning; decay clears cells and the active list matches the non-zero cells.
local COLUMNS, ROWS = 40, 30
local push, strength, active, count = table.create(COLUMNS * ROWS, vector.zero), table.create(COLUMNS * ROWS, 0), {}, 0

local function checkActive()
	local listed = {}
	for k = 1, count do
		assert(not listed[active[k]], "a cell is listed once")
		listed[active[k]] = true
	end
	for cell = 1, COLUMNS * ROWS do
		assert((strength[cell] ~= 0) == (listed[cell] == true), "the list holds the non-zero cells")
		assert(listed[cell] or push[cell] == vector.zero, "empty cell is clear")
	end
end

-- Two overlapping sources, one partly outside the field, one exactly on a cell centre.
local sources = { { 3.4, 2.2, 6, 1 }, { 7.5, 5.5, 4, 2 }, { 39, 29.8, 8, 1 } }
for _, s in sources do
	count = SPLAT(push, strength, active, count, COLUMNS, ROWS, s[1], s[2], s[3], s[4])
end
for cellZ = 0, ROWS - 1 do
	for cellX = 0, COLUMNS - 1 do
		local best, expected = 0, vector.zero
		for _, s in sources do
			local away = vector.create(cellX + 0.5 - s[1], 0, cellZ + 0.5 - s[2])
			local distance = vector.magnitude(away)
			local power = s[4] - distance * s[4] / s[3]
			if power > best then
				best = power
				expected = if distance > 0 then away / distance * power else vector.zero
			end
		end
		local cell = cellZ * COLUMNS + cellX + 1
		assert(math.abs(strength[cell] - best) < 1e-5 and vector.magnitude(push[cell] - expected) < 1e-5, "push")
	end
end
checkActive()

local before = count
for _ = 1, 10 do
	count = DECAY(push, strength, active, count, 0.8, 0.05)
	checkActive()
end
assert(count > 0 and count < before, "some cells were cleared")
for _ = 1, 100 do
	count = DECAY(push, strength, active, count, 0.8, 0.05)
end
assert(count == 0, "the field fades out")
checkActive()
