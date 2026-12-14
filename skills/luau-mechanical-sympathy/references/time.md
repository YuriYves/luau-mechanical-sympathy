# Time and work

The cheapest code is code that does not run. Before touching instructions, look at how much work is done, how often, and whether it could be done somewhere else.

## The frame budget

At 60 FPS a frame lasts 16.7 ms. Rendering, physics, networking and the engine take most of it; scripts usually have a few milliseconds, shared with every other script in the game. On a server the tick is also about 16.7 ms, and a busy server has many players' worth of work in it.

Turn a cost into a share of the frame before deciding anything:
- 200 ns per call, once per frame: 0.001%. Not worth a second look.
- 200 ns per call, for 5,000 parts per frame: 1 ms, or 6% of the frame. Worth optimizing.
- 2 ms of setup at load time: nobody notices.
`lms score FILE --per N` prints this share directly. `Bench` prints it per call.

The numbers in this skill come from a desktop CPU. Low-end phones are slower, likely several times so (not measured here), so leave more headroom when the game targets mobile.

## Do less

Most large wins come from these questions.

### Does it need to run every frame?

Polling (`while true do ... task.wait() end`, or a Heartbeat handler that checks a condition) costs something every frame even when nothing changed. An event (`GetPropertyChangedSignal`, `Changed`, a BindableEvent fired by whoever changes the state) costs nothing until something happens. Prefer events for state that changes rarely. Prefer polling when the state changes most frames anyway, because a flood of events costs more than one pass.

### Did anything change since last time?

Keep a dirty flag per object, or a list of changed objects, and only recompute those. This is frame-to-frame coherence: in most games, most of the world looks the same as it did one frame ago. A cached result plus a cheap test for "still valid" (same cell, moved less than some distance, same target) usually beats recomputing.

### Can it be computed at load time?

Spending more time when the game or module loads to make every later call cheaper is often the right trade. The luau-controllers framework does this: when it loads, it builds, for every method name, a flat array of the functions that implement it and a parallel array of their owners. `CallMethod(name, ...)` then does one hash lookup and a tight loop, instead of walking every controller and checking whether it has the method on every call. Lookup tables of prepared data, sorted arrays, prebuilt name-to-object maps and precomputed constants all follow the same idea. The cost is memory and load time, and the data must be rebuilt if what it was built from changes.

## Time slicing

Time slicing means doing a recurring job over several frames instead of all of it in every frame. If 8,000 grass blades need their sway updated and the eye cannot tell whether a blade was updated this frame or two frames ago, update 2,000 per frame and visit every blade once every 4 frames. The work per second drops to a quarter, and each frame pays a quarter.

It is a decision about how often each item needs updating, not a loop trick. The loop that does the slice is an ordinary numeric `for` over a range:
```lua
const SLICES = 4
const lastRun = table.create(SLICES, os.clock())
local frame = 0

RunService.Heartbeat:Connect(function()
	local slice = frame % SLICES + 1 -- 1 .. SLICES
	frame += 1
	local now = os.clock()
	local step = now - lastRun[slice] -- time since this slice last ran
	lastRun[slice] = now
	local first = (slice - 1) * n // SLICES + 1
	local last = slice * n // SLICES
	for i = first, last do
		update(i, step)
	end
end)
```
Measured in Studio, doing 4,096 cheap updates as one loop, as 8 contiguous slices, and as 8 strided slices (`for i = slice, n, 8`, with `slice` from 1 to 8) all cost the same in total (within 2%). The slicing itself is free.

Ways to choose which items go in each slice:
- Contiguous ranges, as above. Each slice reads one stretch of every array, which is friendly to memory. If the items are spatially sorted, one region updates per frame, and with few slices that can show as a visible ripple.
- Strided: slice `s` takes items `s, s + K, s + 2K, ...`. Neighbours update on different frames, so the lag is spread evenly across the screen.
- By priority: near and visible items every frame, distant ones every 4th or 16th frame. Keep one array of items per tier, or a per-item period, and update item `i` when `(frame + i) % period == 0`.
Pass the time since the slice last ran (`step` above), so a stateful simulation advances at the right speed. Measure it per slice: `dt * SLICES` is only right when every frame takes the same time, and one long frame would then be counted four times for one slice and missed by the others. An effect that is a pure function of position and time, like wind sway computed as `sin(t * speed + x * k)`, does not need it: it reads the current time, so it can skip any number of frames and catch up exactly when it runs again.

### Fixed count or time budget

The example processes a fixed share of the items per frame. The alternative is to stop when a time budget runs out:
```lua
local deadline = os.clock() + 0.001
while cursor <= n do
	update(cursor)
	cursor += 1
	if cursor % 64 == 0 and os.clock() > deadline then break end
end
```
`os.clock()` costs about 45 ns. Checking it after every cheap item made the same 4,096-item job 2.9x slower; checking every 64 items, 1.5x slower. A fixed count costs nothing extra and gives every item a known update rate, so it is the default. Use a time budget for work whose cost per item varies a lot or is unknown (pathfinding requests, generation, loading), check the clock every few dozen items, and accept that the update rate then depends on the machine.

### What slicing does not do

It does not make the work cheaper, only less frequent. If every item truly needs updating every frame, slicing makes things wrong instead of fast. And with a time budget, slicing hides a total cost that is too high: the work falls further behind while the frame rate looks fine.

Items added or removed in the middle of a cycle need care: with swap-remove, an item can be skipped or updated twice in one cycle. That is usually harmless for visual effects and needs handling for gameplay state.

## Update by priority

A refinement of time slicing: instead of a round-robin cursor, keep the items in a priority queue (a binary max-heap in an array) keyed by how wrong their current state is. That might be distance moved since the last update, time since the last update multiplied by importance, or the estimated error. Each frame, pop and update items until the budget runs out. Items that matter get updated often, items that do not change are left alone.

This is worth it when the error is easy to estimate and varies a lot between items. When every item changes about the same amount per frame, a plain cursor is simpler and just as good.

## Spikes versus averages

A frame that takes 40 ms is felt as a stutter even if the average is 8 ms. When the user complains about hitches and not about low FPS, look for work that happens all at once: a big loop on an event, large `Clone`, building a table of thousands of entries, garbage collection pause after a burst of allocation. Spreading that work out (time slicing, building incrementally, reusing tables) fixes hitches even if the total cost stays the same.