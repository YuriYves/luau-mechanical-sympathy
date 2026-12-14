---
id: sparse-set
title: Sparse set for active and dirty lists
summary: A set of integer ids with O(1) add, remove and membership, walked as a dense array; the base of activity lists.
tags: [data, activity, ecs, set]
module: SparseSet.luau
test: test.luau
bench: bench.luau
see: [data.md, simulation.md]
---
# Sparse set for active and dirty lists

Two arrays: `Dense` holds the members packed at `1 .. Count`, and `Sparse[id]` holds each member's position in `Dense` (0 when absent). Adding appends; removing moves the last member into the hole. Membership is one read.

## When to use

- An activity list: the few items of a large world that need work this frame (springs that are still moving, chunks near a player, NPCs in combat). The per-frame loop walks only the members, so the cost follows activity, not world size.
- A dirty list without duplicates: mark an item every time it changes, then process each marked item once.
- The storage of an ECS-style component: keep the component's fields in arrays parallel to `Dense` and move them when `remove` reports a move.

## When not to use

- Almost every item is active almost every frame. Then a plain loop over all items is as fast and simpler.
- The ids are not small integers. Map them to dense integer ids first (an id allocator with a free list), or use a hash set (`set[key] = true`) when the set is small.
- The order of the members matters. Removal reorders them.

## How it works

`add(id)` writes `Dense[Count + 1] = id` and `Sparse[id] = Count + 1`. `remove(id)` reads the hole `Sparse[id]`, moves `Dense[Count]` into it, fixes the moved member's `Sparse` entry and shrinks `Count`. Both are a handful of array reads and writes, and nothing allocates once the arrays have reached their size.

`remove` returns the hole and the position the last member came from. Data kept in arrays parallel to `Dense` must be moved the same way:

```luau
local hole, last = set:remove(id)
if hole then
	speed[hole] = speed[last]
end
```

`clear()` resets only the members' entries, so clearing a set of 10 members out of 100,000 ids costs 10 steps.

## Cost

From `lms` (interpreter, desktop CPU):

- `add` or `remove` through the method call: about 85 ns each.
- The workload in `bench.luau`, 10,000 items with about 500 active, 20 waking up and 20 settling per frame, plus a small update of every active item: 11 µs per frame. The same work with a boolean per item and a loop over all 10,000 (`for id, on in flag`) took 93 µs, 8× more. The gap grows with the size of the world and shrinks as the active share approaches 100%.

## Usage

```luau
local SparseSet = require(path.to.SparseSet)

local active = SparseSet.new(#blades)

-- when something disturbs blade i
active:add(i)

-- each frame; backwards, so removing the current member does not skip the one moved into its place
local dense = active.Dense
for k = active.Count, 1, -1 do
	local i = dense[k]
	stepSpring(i, dt)
	if isSettled(i) then
		active:remove(i)
	end
end
```

In a loop that adds or removes thousands of members per frame, the method call is a large part of the cost; copy the few lines of `add` or `remove` into the loop.
