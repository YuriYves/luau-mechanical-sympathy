-- Round trips within the quantization error, the clamp, an empty range and the packet size.
local seed = 99
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local N = 300
local ids, positions, yaws = table.create(N, 0), table.create(N, vector.zero), table.create(N, 0)
for i = 1, N do
	ids[i] = (i * 211) % 65536
	positions[i] = ORIGIN + vector.create(random(), random(), random()) * SIZE
	yaws[i] = (random() - 0.5) * 4 * math.pi
end
positions[7] = vector.create(10000, -10000, 0) -- outside: clamped

local data = ENCODE(ids, positions, yaws, 11, 110)
assert(buffer.len(data) == 900, "100 entities make 900 bytes")
local outIds, outPositions, outYaws = {}, {}, {}
assert(DECODE(data, outIds, outPositions, outYaws) == 100, "count")
for k = 1, 100 do
	local i = k + 10
	assert(outIds[k] == ids[i], "id")
	local d = vector.abs(outPositions[k] - positions[i])
	-- Half a step, plus the 32-bit float rounding of positions near 512 studs (about 3e-5).
	assert(math.max(d.X, d.Y, d.Z) <= SIZE / 65535 / 2 + 1e-4, "position error")
	local turn = math.abs(outYaws[k] - yaws[i]) % (2 * math.pi)
	assert(math.min(turn, 2 * math.pi - turn) <= math.pi / 256 + 1e-9, "yaw error")
end

DECODE(ENCODE(ids, positions, yaws, 7, 7), outIds, outPositions, outYaws)
assert(math.abs(outPositions[1].X - (ORIGIN.X + SIZE)) < 1e-3 and math.abs(outPositions[1].Y - ORIGIN.Y) < 1e-3, "clamped")
assert(DECODE(ENCODE(ids, positions, yaws, 5, 4), outIds, outPositions, outYaws) == 0, "empty range")
