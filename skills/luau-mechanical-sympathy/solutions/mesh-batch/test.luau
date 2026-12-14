--!strict
-- A stand-in mesh that applies BatchSetValues the way EditableMesh does (and
-- rejects arrays of different lengths); after random sets and flushes, the
-- mesh must hold exactly the Lua positions.

local MeshBatch = require("./MeshBatch")

local calls = 0
local stored: { [number]: vector } = {}
local fake = {}
function fake.BatchSetValues(_, ids: { number }, values: { vector })
	assert(#ids == #values, "BatchSetValues: ids and values arrays must be the same length")
	calls += 1
	for i, id in ids do
		stored[id] = values[i]
	end
end

local N = 200
local ids, positions = table.create(N, 0), table.create(N, vector.zero)
for i = 1, N do
	ids[i] = 1000 + i * 3 -- vertex ids are not indices
	positions[i] = vector.create(i, 0, 0)
end

local batch = MeshBatch.new(fake :: any, ids, positions)
batch:flushAll()
assert(calls == 1)

local seed = 21
for round = 1, 300 do
	local changes = if round % 50 == 0 then 0 else (round * 7) % 37 + 1 -- batches of varying size, some empty
	for _ = 1, changes do
		seed = (seed * 1103515245 + 12345) % 2147483648
		local index = seed % N + 1
		batch:set(index, vector.create(index, round, seed % 100))
	end
	local before = calls
	local sent = batch:flush()
	assert(sent <= changes, "duplicates are sent once")
	assert(calls == before + (if sent > 0 then 1 else 0), "one call per flush, none when nothing changed")
	for i = 1, N do
		assert(stored[ids[i]] == positions[i], "mesh matches the Lua positions")
	end
end

-- flushAll after some sets clears the marks.
batch:set(5, vector.create(1, 2, 3))
batch:flushAll()
assert(batch:flush() == 0)
assert(stored[ids[5]] == vector.create(1, 2, 3))
