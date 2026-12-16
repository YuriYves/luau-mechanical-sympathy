-- A stand-in mesh that applies BatchSetValues as EditableMesh does and rejects arrays of different lengths; after batches of every size it must hold exactly the Lua positions.
local calls = 0
local stored: { [number]: vector } = {}
local mesh = {}
function mesh.BatchSetValues(_, ids: { number }, values: { vector })
	assert(#ids == #values, "both arrays have the same length")
	calls += 1
	for i, id in ids do
		stored[id] = values[i]
	end
end

local N = 200
local ids, positions, dirty = table.create(N, 0), table.create(N, vector.zero), {}
for i = 1, N do
	ids[i] = 1000 + i * 3 -- vertex ids are not indices
	positions[i] = vector.create(i, 0, 0)
	dirty[i] = i
end
FLUSH(mesh :: any, ids, positions, dirty, N)

for round = 1, 300 do
	local changed = if round % 50 == 0 then 0 else (round * 7) % 37 + 1
	for k = 1, changed do
		dirty[k] = (round * 13 + k * 5) % N + 1
		positions[dirty[k]] = vector.create(k, round, 0)
	end
	local before = calls
	FLUSH(mesh :: any, ids, positions, dirty, changed)
	assert(calls == before + math.sign(changed), "one call, none when nothing changed")
	for i = 1, N do
		assert(stored[ids[i]] == positions[i], "the mesh holds the Lua positions")
	end
end
