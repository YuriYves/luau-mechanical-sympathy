# Optimizing a system

This file is about the order of decisions. The other references describe techniques. Applied to the wrong design, those techniques make slow code a little less slow, while a different design doing the same job would have been several times faster. A tuned loop that tests every blade of grass against every player is still the wrong loop (see the field example in [spatial.md](spatial.md): 15x at 32 players, before any tuning).

## 1. Write down what the system must produce

Describe the output, not the current code: "each frame, every visible grass blade near a player has a bend angle that follows the players and the wind", "each server tick, every NPC within 200 studs of a player knows its next waypoint". Then note what the output really requires:
- Which items need a result, and which can be skipped (far away, off screen, asleep, unchanged).
- How fresh each result must be: every frame, every few frames, only when something changes.
- How exact: a visual effect can be approximate, a hit test cannot.
- Where it is needed: client or server, and whether the engine needs it (an Instance property, a mesh) or only Lua code.
Most of the large wins come from this step alone. Work that nobody sees or that does not need to be fresh is work you can drop.

## 2. Estimate the cost of the current design

Count, do not guess: items x operations per item ×x frequency. Use the numbers in [costs.md](costs.md) or run `lms score` on a representative piece. Express it as a share of the frame (16.7 ms at 60 FPS). These numbers come from one desktop CPU running the interpreter, so treat the estimate as an order of magnitude, and leave a wide margin when the game targets phones, which are slower and were not measured. The estimate is for comparing designs, not for promising a frame time.

If the system costs 0.1 ms per frame, stop here unless it is one of many similar systems. If it costs 5 ms, find which term dominates: the number of items, the work per item, the engine calls, the allocation.

## 3. List at least two other designs

Before optimizing the current design, write down at least two different ways to produce the same output, and estimate each the same way. Questions that usually produce alternatives:
- Can the question be inverted? Sources writing into a field instead of every consumer querying every source. Events from the thing that changes instead of polling by the things that care.
- Can the work be made proportional to what changed instead of to what exists? Dirty lists, sleeping objects, only the cells near players.
- Can it be done less often or spread out? Time slicing, update tiers by distance, stateless effects that compute from the current time and can skip frames freely ([time.md](time.md)).
- Can the data be laid out for the loop that walks it? SoA arrays instead of a table per object, hot and cold fields apart ([data.md](data.md)).
- Can the engine do the bulk of it? A batch API instead of a call per element, an engine feature that already does the job (terrain grass that sways with `Workspace.GlobalWind`, particle emitters, `Beam`, animations played on bones), physics constraints instead of scripted motion ([roblox.md](roblox.md)).
- Can it run on other cores? Independent work split across Actors, with one serial write-back per frame ([simulation.md](simulation.md)).
- Can a precomputation remove the run-time work? Tables built at load, baked distance fields, precomputed weights.
Compare the designs by their cost formula, not by how they feel. A design that is O(changed items) beats a perfectly tuned O(all items) loop once most items are idle.

## 4. Prototype the two best and measure them

Estimates miss engine costs and memory effects. Write the core loop of the two best designs in a small, self-contained form and compare them at realistic sizes. `lms compare` is quick and explains where the time goes, but it prices instructions and does not model the CPU cache, so it cannot see layout effects at large sizes or engine work. Use `Bench` in Studio for anything touching the engine, for data that does not fit in cache, and to confirm any close call. Measure at the scale the game will actually reach: layout and structure choices often tie at 256 items and differ 3x to 7x at 65,536.

Only then pick the design.

## 5. Tune the chosen design

Now the techniques apply, in this order:
1. Fix the data layout of the hottest arrays and remove allocation from the per-frame path.
2. Reduce engine calls: read once, batch writes, skip unchanged writes, defer work the engine can batch (joint `Transform`).
3. If the code is numeric and runs on the server, try `--!native` and measure; it changes which instruction-level changes still matter ([vm.md](vm.md)).
4. Instruction-level changes in the innermost loop, each one measured.
Stop when the system fits its budget. Every step after that costs readability for no gain.

## 6. Check the whole frame

A change that makes one function faster can make the frame slower: more memory, a GC step landing elsewhere, more work in a serial section after parallel code, a spike every N frames from a time-sliced job. Look at the frame in the MicroProfiler or Script Profiler with the change in place, at realistic load, on the target device class.

## Signs that the design is the problem

- The cost grows with the number of objects in the world, not with what changed or what is near the player.
- Two nested loops over large sets (every A tests every B).
- Every object has its own `Heartbeat` connection, its own table of state, or its own engine call per frame.
- The same value is computed in several places each frame.
- Results are computed for things nobody can see.
- Optimizing the inner loop gave 20% and the system is still several times over budget.
When you see these, go back to step 3 instead of tuning further.