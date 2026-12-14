--!strict
-- Random pushes, priority changes, removes and pops, checked against a plain
-- table scanned for its maximum; the heap property is checked after each step.

local UpdateQueue = require("./UpdateQueue")

local seed = 4242
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648
end

local N = 120
local queue = UpdateQueue.new(64) -- ids past the capacity too
local reference: { [number]: number } = {}

local function checkHeap()
	local count = 0
	for _ in reference do
		count += 1
	end
	assert(queue.Count == count, "count")
	for index = 1, queue.Count do
		local id = queue.Heap[index]
		assert(reference[id] == queue.Priority[id], "priority")
		assert(queue.Position[id] == index, "position")
		if index > 1 then
			assert(queue.Priority[queue.Heap[index // 2]] >= queue.Priority[id], "heap order")
		end
	end
end

for step = 1, 5000 do
	local id = math.floor(random() * N) + 1
	local roll = random()
	if roll < 0.5 then
		local key = math.floor(random() * 50) -- many ties
		queue:push(id, key)
		reference[id] = key
	elseif roll < 0.65 then
		queue:remove(id)
		reference[id] = nil
	elseif roll < 0.95 then
		local best = -math.huge
		for _, key in reference do
			best = math.max(best, key)
		end
		local top, key = queue:pop()
		if best == -math.huge then
			assert(top == nil, "pop on an empty queue")
		else
			assert(top ~= nil and key == best and reference[top] == best, "pop returns a highest priority")
			reference[top] = nil
		end
	else
		local top, key = queue:peek()
		assert(top == nil or (queue:has(top) and reference[top] == key), "peek")
	end
	assert(queue:has(id) == (reference[id] ~= nil), "has")
	checkHeap()
end
