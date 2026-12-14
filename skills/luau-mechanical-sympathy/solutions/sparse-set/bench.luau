--!strict
-- 10,000 items, about 500 active: each frame 20 items wake up and the 20 woken
-- 25 frames ago settle, then the active ones are updated.
-- lms score bench.luau --per 1000

local SparseSet = require("./SparseSet")

local N = 10000
local active = SparseSet.new(N)
local value = table.create(N, 0)
local ring = table.create(500, 0) -- ids woken in the last 25 frames
local cursor = 0

local seed = 1
for frame = 1, 1000 do
	for _ = 1, 20 do
		seed = (seed * 1103515245 + 12345) % 2147483648
		cursor = cursor % 500 + 1
		if ring[cursor] ~= 0 then
			active:remove(ring[cursor])
		end
		ring[cursor] = seed % N + 1
		active:add(ring[cursor])
	end
	local dense = active.Dense
	for i = 1, active.Count do
		local id = dense[i]
		value[id] = value[id] * 0.9 + 1
	end
end
