-- Random priority changes, additions and removals as the notes describe them; the heap is checked after each step and its top against a scan.
local seed = 4242
local function random(n: number): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed // 7 % n
end

local N = 120
local heap, position, priority = {}, table.create(N, 0), table.create(N, 0)
for step = 1, 5000 do
	local id = random(N) + 1
	local index = position[id]
	local key = random(50) -- many ties
	if index == 0 then
		priority[id] = key
		heap[#heap + 1], position[id] = id, #heap + 1
		UP(heap, position, priority, #heap)
	elseif step % 5 == 0 then
		local last = heap[#heap]
		heap[#heap] = nil
		position[id] = 0
		if last ~= id then
			heap[index], position[last] = last, index
			UP(heap, position, priority, index)
			DOWN(heap, position, priority, position[last])
		end
	else
		local old = priority[id]
		priority[id] = key
		if key > old then
			UP(heap, position, priority, index)
		else
			DOWN(heap, position, priority, index)
		end
	end

	local best, queued = -math.huge, 0
	for other = 1, N do
		if position[other] ~= 0 then
			queued += 1
			best = math.max(best, priority[other])
			assert(heap[position[other]] == other, "position")
		end
	end
	assert(#heap == queued, "count")
	assert(queued == 0 or priority[heap[1]] == best, "the top has the highest priority")
	for i = 2, #heap do
		assert(priority[heap[i // 2]] >= priority[heap[i]], "heap order")
	end
end
