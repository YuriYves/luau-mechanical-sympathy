---
id: update-queue
title: Priority queue for updating the most urgent items first
summary: A binary max-heap of ids whose priorities can change; pop the items that most need an update until the frame's budget is spent.
tags: [time, scheduling, heap, priority]
module: UpdateQueue.luau
test: test.luau
bench: bench.luau
see: [time.md, data.md]
---
# Priority queue for updating the most urgent items first

A binary max-heap stored in an array of ids, with each id's priority and its place in the heap kept in arrays indexed by id. Knowing each id's place makes it possible to change an id's priority in O(log n), which a plain heap cannot do.

## When to use

- Updating a fixed number of items per frame, chosen by how wrong their current state is: distant NPCs whose pathing is stale, level-of-detail decisions, network entities to send this tick, shadows or reflections to refresh, AI agents to rethink.
- Priorities that change for a few items per frame, such as when something moves or time passes for an item that was skipped.
- A strict per-frame budget with very uneven importance between items.

## When not to use

- Every item changes about the same amount per frame. A round-robin [time-slicer](../time-slicer/SOLUTION.md) is simpler and gives every item a known update rate.
- Priorities that change for almost every item every frame. Each change costs a sift; a full sort once per frame, or a few fixed tiers, may be cheaper.
- Ordering by a time (timers, scheduled events): a heap keyed by the due time works, but `task.delay` already does it in the engine.

## How it works

- `push(id, priority)` inserts the id, or changes its priority and sifts it up or down. The same call raises or lowers.
- `pop()` returns the id with the highest priority and that priority, and moves the last leaf to the root and sifts it down. `peek()` looks without removing.
- `remove(id)` takes an id out from anywhere in the heap, for items that despawn.
- `Priority[id]` holds the current key of each queued id. Ties come out in no fixed order.

A common way to compute the priority: time since the item was last updated multiplied by how much it matters (distance to the camera, whether it is on screen). Raise it each frame for items that changed, then pop until the budget runs out, update those items, and push them back with priority 0.

## Cost

From `lms`, `bench.luau`: 2,000 items, 200 priority changes and 50 updates per frame. 99 µs per frame, about 0.3 µs per heap operation at this size (11 levels). Sorting all 2,000 items by priority every frame and taking the first 50 took 546 µs.

Each operation walks at most `log2(n)` levels, and each level reads a few arrays. The comparisons depend on the data, so they mispredict often (`lms` flags it); that is normal for a heap.

## Usage

```luau
local UpdateQueue = require(path.to.UpdateQueue)

local queue = UpdateQueue.new(#npcs)
for id = 1, #npcs do
	queue:push(id, 0)
end

RunService.Heartbeat:Connect(function(dt)
	for _, id in movedThisFrame do
		urgency[id] += movedDistance[id] * importance[id]
		queue:push(id, urgency[id])
	end
	for _ = 1, 50 do
		local id = queue:pop()
		if not id then
			break
		end
		replan(id)
		urgency[id] = 0
		queue:push(id, 0)
	end
end)
```
