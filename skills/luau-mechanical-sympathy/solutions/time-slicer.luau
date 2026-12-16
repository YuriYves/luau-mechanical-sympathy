--[[
	title: Time slicer with per-slice elapsed time
	summary: Runs a recurring job over several frames, one slice per frame, with the correct elapsed time for each slice.
	tags: time, frame-budget, scheduling
	use: A per-frame job over many items that do not need a fresh result every frame: foliage, distant NPCs, AI perception, level of detail. Use one slicer per tier for several rates.
	avoid: Items that need every frame; items whose cost varies a lot (use a time budget checked every few dozen items); work that is already small.
	cost: Free: slices cost the same in total as one loop (within 2%, measured in Studio with 4,096 items), and each frame pays `1 / Slices` of it. Calling `os.clock()` after every item instead made the same job 2.9x slower.
	notes: The elapsed time belongs to the slice; `Dt * Slices` counts one long frame several times. To spread neighbours over different frames, loop `for i = Frame % Slices + 1, Count, Slices`. Items swap-removed in the middle of a cycle may run twice or not at all in it.
	see: time.md, simulation.md
	example:
		const LastRun = table.create(4, os.clock())
		local Frame = 0
		RunService.Heartbeat:Connect(function()
			const First, Last, Elapsed = SLICE(LastRun, Frame, os.clock(), #Blades)
			Frame += 1
			for i = First, Last do updateBlade(i, Elapsed) end
		end)
]]

-- LastRun has one entry per slice. Returns the items First .. Last of 1 .. Count to update this frame and the time since they last ran.
const function SLICE(LastRun: { number }, Frame: number, Now: number, Count: number): (number, number, number)
	const Slices = #LastRun
	const Slice = Frame % Slices + 1
	const Elapsed = Now - LastRun[Slice]
	LastRun[Slice] = Now
	return (Slice - 1) * Count // Slices + 1, Slice * Count // Slices, Elapsed
end
