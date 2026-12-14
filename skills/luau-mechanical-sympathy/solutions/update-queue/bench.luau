--!strict
-- 2,000 distant NPCs. Each frame 200 of them move and their priority (time since
-- their last update times how far they moved) is raised, then the 50 most urgent
-- are updated and requeued at priority 0. lms score bench.luau --per 60

local UpdateQueue = require("./UpdateQueue")

local N = 2000
local queue = UpdateQueue.new(N)
local urgency = table.create(N, 0)
for id = 1, N do
	queue:push(id, 0)
end

local seed = 5
local updated = 0
for frame = 1, 60 do
	for _ = 1, 200 do
		seed = (seed * 1103515245 + 12345) % 2147483648
		local id = seed % N + 1
		urgency[id] += (seed % 1000) * 0.001
		queue:push(id, urgency[id])
	end
	for _ = 1, 50 do
		local id = queue:pop()
		if id then
			urgency[id] = 0
			queue:push(id, 0)
			updated += 1
		end
	end
end
assert(updated == 3000)
