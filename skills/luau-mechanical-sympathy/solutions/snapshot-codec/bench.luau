--!strict
-- 100 entities encoded into one snapshot and decoded again, 20 times per second
-- of network ticks. lms score bench.luau --per 200

local SnapshotCodec = require("./SnapshotCodec")

local N = 100
local codec = SnapshotCodec.new(vector.create(-512, -50, -512), 1024)
local ids, positions, yaws = table.create(N, 0), table.create(N, vector.zero), table.create(N, 0)
for i = 1, N do
	ids[i] = i
	positions[i] = vector.create(i * 7 % 900 - 450, i % 40, i * 13 % 900 - 450)
	yaws[i] = i * 0.37
end

local outIds, outPositions, outYaws = table.create(N, 0), table.create(N, vector.zero), table.create(N, 0)
local total = 0
for tick = 1, 200 do
	local data = codec:encode(ids, positions, yaws, 1, N)
	total += codec:decode(data, outIds, outPositions, outYaws)
end
assert(total == N * 200)
