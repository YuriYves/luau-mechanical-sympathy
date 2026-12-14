---
id: time-slicer
title: Time slicer with per-slice elapsed time
summary: Runs a recurring job over several frames, one slice per frame, with the correct elapsed time for each slice.
tags: [time, frame-budget, scheduling]
module: TimeSlicer.luau
test: test.luau
see: [time.md, simulation.md]
---
# Time slicer with per-slice elapsed time

Splits items `1 .. n` into a fixed number of slices and runs one slice per frame, so each item is updated once every `Slices` frames. Each call to `step` also returns the time since that slice last ran, which is what a stateful update needs.

## When to use

- A per-frame job over many items where each item does not need a fresh result every frame: foliage sway, distant NPC logic, AI perception, recomputing tiers or visibility.
- Several update rates at once: one slicer per tier, for example 1 slice for near items, 4 for mid, 16 for far.

## When not to use

- Every item truly needs updating every frame. Slicing then makes the result wrong, not faster.
- Items whose cost varies a lot or is unknown (pathfinding requests, generation): use a time budget checked every few dozen items ([time.md](../../references/time.md)).
- The total work is already small. Slicing 0.05 ms of work saves nothing anyone can see.

## How it works

`step(now)` advances a frame counter and returns `frame % Slices + 1` with `now - lastRun[slice]`. The elapsed time is tracked per slice, so a long frame is counted once, by the slice that ran during it; multiplying the frame's `dt` by `Slices` would count one long frame four times for one slice and miss it for the others.

`range(slice, n)` returns the contiguous range `(slice - 1) * n // Slices + 1 .. slice * n // Slices`. It is computed from the current `n` each frame, so the item count can change between frames. For strided slices (neighbouring items on different frames, which hides the slicing better when items are spatially sorted) skip `range` and loop `for i = slice, n, slicer.Slices`.

Effects that are a pure function of position and time, like wind sway, do not need the elapsed time at all: they read the current time and are exactly right whenever they run.

## Cost

The slicing itself is free. Measured in Studio with 4,096 cheap updates ([time.md](../../references/time.md)): one loop, 8 contiguous slices and 8 strided slices all cost the same in total, within 2%. Each frame then pays `1 / Slices` of the job. A time budget checked with `os.clock()` after every item made the same job 2.9× slower; the fixed count used here has no such cost.

## Usage

```luau
local TimeSlicer = require(path.to.TimeSlicer)

local slicer = TimeSlicer.new(4, os.clock())

RunService.Heartbeat:Connect(function()
	local slice, elapsed = slicer:step(os.clock())
	local first, last = slicer:range(slice, #blades)
	for i = first, last do
		updateBlade(i, elapsed)
	end
end)
```

Items added or removed with swap-remove in the middle of a cycle can be skipped or updated twice in that cycle. That is harmless for visual effects; for gameplay state, apply adds and removes at the start of a cycle (when `slice == 1`).
