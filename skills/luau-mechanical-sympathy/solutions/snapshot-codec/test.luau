--!strict
-- Round trips: positions within half a step per axis (clamped outside the area),
-- yaws within half a step of 1/256 turn, sizes and ranges as documented, and
-- unit vectors within the octahedral error.

local SnapshotCodec = require("./SnapshotCodec")

local seed = 99
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local origin, size = vector.create(-512, -50, -512), 1024
local codec = SnapshotCodec.new(origin, size)
local step = size / 65535

local N = 300
local ids, positions, yaws = table.create(N, 0), table.create(N, vector.zero), table.create(N, 0)
for i = 1, N do
	ids[i] = (i * 211) % 65536
	positions[i] = origin + vector.create(random(), random(), random()) * size
	yaws[i] = random() * 2 * math.pi
end
positions[7] = vector.create(10000, -10000, 0) -- outside: clamped

local data = codec:encode(ids, positions, yaws, 11, 110)
assert(buffer.len(data) == SnapshotCodec.size(100), "size")
local outIds, outPositions, outYaws = {}, {}, {}
local count = codec:decode(data, outIds, outPositions, outYaws)
assert(count == 100)
local worstPosition, worstYaw = 0, 0
for k = 1, count do
	local i = k + 10
	assert(outIds[k] == ids[i], "id")
	local d = vector.abs(outPositions[k] - positions[i])
	worstPosition = math.max(worstPosition, d.X, d.Y, d.Z)
	local turn = math.abs(outYaws[k] - yaws[i]) % (2 * math.pi)
	worstYaw = math.max(worstYaw, math.min(turn, 2 * math.pi - turn))
end
-- Half a step, plus the 32-bit float rounding of positions near 512 studs (about 3e-5).
assert(worstPosition <= step / 2 + 1e-4, "position error")
assert(worstYaw <= math.pi / 256 + 1e-9, "yaw error")

-- Clamping, and an empty range.
data = codec:encode(ids, positions, yaws, 7, 7)
codec:decode(data, outIds, outPositions, outYaws)
assert(math.abs(outPositions[1].X - (origin.X + size)) < 1e-3 and math.abs(outPositions[1].Y - origin.Y) < 1e-3, "clamped")
assert(codec:decode(codec:encode(ids, positions, yaws, 5, 4), outIds, outPositions, outYaws) == 0)
assert(SnapshotCodec.fit(900) == 99 and SnapshotCodec.size(SnapshotCodec.fit(900)) <= 900, "fit")

-- Directions, including the axes and the folded lower hemisphere.
local worstAngle = 0
local directions = { vector.create(0, 1, 0), vector.create(0, -1, 0), vector.create(1, 0, 0), vector.create(0, 0, -1) }
for _ = 1, 2000 do
	directions[#directions + 1] = vector.normalize(vector.create(random() - 0.5, random() - 0.5, random() - 0.5))
end
for _, d in directions do
	local a, b = SnapshotCodec.encodeDirection(d)
	assert(a >= 0 and a <= 65535 and b >= 0 and b <= 65535 and a % 1 == 0 and b % 1 == 0, "two u16")
	local back = SnapshotCodec.decodeDirection(a, b)
	assert(math.abs(vector.magnitude(back) - 1) < 1e-5, "unit length")
	-- The angle from the chord: acos of a 32-bit dot product cannot resolve angles this small.
	worstAngle = math.max(worstAngle, 2 * math.asin(vector.magnitude(back - d) / 2))
end
assert(math.deg(worstAngle) < 0.01, "direction error " .. math.deg(worstAngle))
