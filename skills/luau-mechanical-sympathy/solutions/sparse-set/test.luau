--!strict
-- Random adds and removes, checked against a plain table after every step.

local SparseSet = require("./SparseSet")

local seed = 12345
local function nextInt(n: number): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed % n + 1
end

local set = SparseSet.new(64)
local reference: { [number]: boolean } = {}
local payload = table.create(64, 0) -- a parallel array moved with the members

for step = 1, 3000 do
	local id = nextInt(100) -- past the capacity too
	if nextInt(3) == 1 then
		local hole, last = set:remove(id)
		assert((hole ~= nil) == (reference[id] == true), "remove result")
		if hole and last then
			payload[hole] = payload[last]
			payload[last] = 0
		end
		reference[id] = nil
	else
		local position = set:add(id)
		assert((position ~= nil) == (reference[id] == nil), "add result")
		if position then
			payload[position] = id * 10
		end
		reference[id] = true
	end

	local count = 0
	for _ in reference do
		count += 1
	end
	assert(set.Count == count, "count")
	for i = 1, set.Count do
		local member = set.Dense[i]
		assert(reference[member], "dense holds a non-member")
		assert(set.Sparse[member] == i, "sparse position")
		assert(payload[i] == member * 10, "payload followed its member")
	end
	assert(set:has(id) == (reference[id] == true), "has")
end

set:clear()
assert(set.Count == 0)
for id = 1, 100 do
	assert(not set:has(id), "clear")
end
