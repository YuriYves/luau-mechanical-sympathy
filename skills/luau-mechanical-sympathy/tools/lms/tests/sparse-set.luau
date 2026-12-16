-- Random adds and removes, checked against a plain table after every step.
local seed = 12345
local function nextInt(n: number): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed % n + 1
end

local dense, sparse, count = table.create(100, 0), table.create(100, 0), 0
local payload = table.create(100, 0) -- a parallel array moved with the members
local reference: { [number]: boolean } = {}
for _ = 1, 3000 do
	local id = nextInt(100)
	if nextInt(3) == 1 then
		if sparse[id] ~= 0 then
			payload[sparse[id]] = payload[count]
		end
		count = REMOVE(dense, sparse, count, id)
		reference[id] = nil
	else
		count = ADD(dense, sparse, count, id)
		if not reference[id] then
			payload[count] = id * 10
		end
		reference[id] = true
	end

	local expected = 0
	for _ in reference do
		expected += 1
	end
	assert(count == expected, "count")
	for i = 1, count do
		local member = dense[i]
		assert(reference[member], "dense holds a non-member")
		assert(sparse[member] == i, "sparse position")
		assert(payload[i] == member * 10, "payload followed its member")
	end
	assert((sparse[id] ~= 0) == (reference[id] == true), "membership")
end
