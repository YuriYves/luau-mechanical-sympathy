--!strict
-- Every item runs exactly once per cycle, for contiguous and strided slices and
-- for counts smaller than the slice count; elapsed time is per slice.

local TimeSlicer = require("./TimeSlicer")

for _, slices in { 1, 3, 4, 8 } do
	for _, count in { 0, 1, 2, 7, 64, 1001 } do
		local slicer = TimeSlicer.new(slices, 0)
		local contiguous = table.create(count, 0)
		local strided = table.create(count, 0)
		for frame = 1, slices * 2 do
			local slice = slicer:step(frame)
			local first, last = slicer:range(slice, count)
			for i = first, last do
				contiguous[i] += 1
			end
			for i = slice, count, slices do
				strided[i] += 1
			end
		end
		for i = 1, count do
			assert(contiguous[i] == 2, "contiguous slices cover every item once per cycle")
			assert(strided[i] == 2, "strided slices cover every item once per cycle")
		end
	end
end

-- Uneven frame times: each slice sees the time since its own last run.
local slicer = TimeSlicer.new(4, 0)
local times = { 0.016, 0.033, 0.05, 0.1, 0.116, 0.2, 0.25, 0.3 }
local seen = {}
for frame, now in times do
	local slice, elapsed = slicer:step(now)
	assert(slice == (frame - 1) % 4 + 1)
	local expected = now - (seen[slice] or 0)
	assert(math.abs(elapsed - expected) < 1e-12, "elapsed time per slice")
	seen[slice] = now
end
