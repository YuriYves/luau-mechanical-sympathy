-- Every item runs exactly once per cycle, also with fewer items than slices; the elapsed time is per slice.
for _, slices in { 1, 3, 4, 8 } do
	for _, count in { 0, 1, 2, 7, 64, 1001 } do
		local lastRun, runs = table.create(slices, 0), table.create(count, 0)
		for frame = 0, slices * 2 - 1 do
			local first, last = SLICE(lastRun, frame, frame, count)
			for i = first, last do
				runs[i] += 1
			end
		end
		for i = 1, count do
			assert(runs[i] == 2, "the slices cover every item once per cycle")
		end
	end
end

local lastRun, seen = table.create(4, 0), {}
for frame, now in { 0.016, 0.033, 0.05, 0.1, 0.116, 0.2, 0.25, 0.3 } do
	local slice = (frame - 1) % 4 + 1
	local _, _, elapsed = SLICE(lastRun, frame - 1, now, 100)
	assert(math.abs(elapsed - (now - (seen[slice] or 0))) < 1e-12, "elapsed time per slice")
	seen[slice] = now
end
