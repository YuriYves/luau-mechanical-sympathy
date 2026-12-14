# Roblox engine costs

Every Instance property read, method call and signal goes from Luau into the C++ engine and back. That trip costs far more than anything inside the VM: reading a field of a Lua table takes about 4.5 ns, and reading `part.Position` about 105 ns. In Roblox code that touches Instances in a loop, this is usually the largest cost by a wide margin.

The full list is in [costs.md](costs.md). Some reference points, measured on detached Instances in Studio:
| Operation | Time |
| :-- | --: |
| Lua table field read | 4.5 ns |
| `cf.Position`, `cf.LookVector` on a CFrame value | 8 ns |
| `cf * v` | 36 ns |
| `CFrame.new(x, y, z)` | 66 ns |
| `part.Size`, `part.Anchored` (read) | 97 ns |
| `part.Position` (read) | 105 ns |
| `part.CFrame` (read) | 143 ns |
| `part.Name` (read) | 162 ns |
| `part.CFrame = cf` | 183 ns |
| `part.Position = v` | 214 ns |
| `part.Anchored = b` | 771 ns |
| `GetAttribute` | 193 ns |
| `SetAttribute` | 328 ns |
| `FindFirstChild` (found) | 233 ns |
| `GetService` | 390 ns |
| `GetChildren` (11 children) | 561 ns |
| `Instance.new("Part")` | 2.6 µs |
| `part:Clone()` | 19.5 µs |
Parts inside the Workspace can cost more than this (physics, replication, change events), never less.

## Read once, keep it in Lua

Measured patterns, each in a hot loop:
- Reading `p.Position` several times in one iteration: store it in a local once. 2x faster for 8 parts.
- `model:FindFirstChild(name)` per iteration: build a `byName` table once and look names up there. 9x faster.
- `p:GetAttribute("X")` per iteration: keep the value in a Lua table and update it from `GetAttributeChangedSignal`. 8x faster.
- `(cf * CFrame.new(0, 0, -d)).Position`: write it as `cf.Position + cf.LookVector * d`. 2.6x faster, since it builds no intermediate CFrame.
- `v.Magnitude`, `v.Unit`, `v:Dot(w)` on Vector3: use `vector.magnitude(v)`, `vector.normalize(v)`, `vector.dot(v, w)`. About 4x faster.
The same idea at a larger scale: keep the game state that per-frame code needs in Lua tables (positions, health, targets), and treat Instances as the output that the state is written to. Per-frame logic that reads its inputs back from Instances pays the bridge on every read.

The trade-off is keeping the copy in sync. If other scripts or physics change the Instance, the Lua copy goes stale. Use it for state your code owns.

## Write less often

Writes cost more than reads, and some writes trigger engine work (physics, replication, change events). `Anchored` costs 771 ns to set and 97 ns to read.
- Skip writes that do not change the value. Comparing against a value cached in Lua is cheap; comparing against a property read is a read plus a write.
- To move many parts that must stay separate physical parts, `workspace:BulkMoveTo(parts, cframes, Enum.BulkMoveMode.FireCFrameChanged)` moves them in one call. With 64 detached parts and the CFrames built beforehand it cost 147 ns per part against 209 ns for `part.CFrame =`. In the Workspace the gap is larger, because each `CFrame` write updates physics and the spatial index right away.
- For things that only move visually relative to an anchor (a sea of parts, swaying plants, doors, turrets), drive joints instead of parts: see the next section.
- Set properties before parenting a new Instance, then set `Parent` last. Changes made before the Instance enters the DataModel do not replicate one by one.

## Joints: Motor6D.Transform and Bone.Transform

A `Motor6D` has a `Transform` property, the offset animations write to. Writing it does not move anything immediately. From the API reference: transforms are applied "as a batch in a parallel job after `RunService.PreSimulation`, immediately before physics steps", which the reference calls "much more efficient than many immediate updates". `Bone.Transform` works the same way for skinned meshes, where the final bone matrices are computed on the CPU and the skinning itself happens on the GPU.

So for many parts moving by a formula, such as a sea of parts following a sine wave, the fast form is: weld or attach each part with a `Motor6D` to an anchored root once, then write only `motor.Transform` each frame. Each write is cheap, and the expensive work (solving the joint, moving the part, updating physics) happens later in one batch, in parallel, inside the engine.

Measured on 64 detached instances with the CFrames built beforehand, the write itself costs per element: `BulkMoveTo` 147 ns, `motor.Transform = cf` 196 ns, `part.CFrame = cf` 209 ns, `bone.Transform = cf` 224 ns. So the Lua side of a `Transform` write costs about the same as a `CFrame` write. The gain is in what happens afterwards: in the Workspace a `CFrame` write moves the part and updates physics and the spatial index right away, while `Transform` writes wait for the batch. A detached measurement in Edit mode cannot see that part, so compare both in a running place with the MicroProfiler when it matters.

Notes:
- If the model has an `Animator` playing animations, it overwrites `Transform` every frame. Write after it (in `PreSimulation`) or do not mix the two on the same joints.
- `Transform` is `ReadSafe` in parallel code: compute the CFrames in an Actor, then write them after `task.synchronize()`.
- Building a `CFrame` per element per frame allocates (64 bytes each). It still costs far less than the write it feeds.

## EditableMesh and other bulk APIs

When an engine object offers a batch call, one call with an array costs far less than one call per element. Measured on an `EditableMesh` with 1,024 vertices:
| Operation | Per vertex |
| :-- | --: |
| `mesh:SetPosition(id, p)` per vertex | 290 ns |
| `mesh:BatchSetValues(ids, positions)`, 1,024 at once | 36 ns |
| `mesh:BatchSetValues`, 64 at once | 43 ns |
| `mesh:GetPosition(id)` per vertex | 207 ns |
| `mesh:BatchGetValues(ids)`, 1,024 at once | 36 ns, plus a new array |
So keep vertex positions in Lua arrays (an array of `vector`), compute on those, and push them with one `BatchSetValues` per frame. Never read positions back from the mesh in a per-frame loop: you already have them. Only send the vertices that moved; the ids array and the values array just need to line up.

From the API reference: an EditableMesh holds at most 60,000 vertices and 20,000 triangles; the setters (`SetPosition`, `BatchSetValues`, `BatchAdd`) are not safe to call from parallel code, while the getters (`GetPosition`, `BatchGetValues`) are. In an Actor, compute the new positions in parallel, then call `task.synchronize()` and write them in one batch. Editable meshes also count against a client memory budget, so many small meshes cost memory even when idle.

## Method calls

`obj:Method(args)` compiles to `NAMECALL`, which looks the method up by name and places it and `obj` in registers, followed by the usual `CALL`. For Instances this path is already fast in the current engine: caching the method (`local ffc = game.FindFirstChild; ffc(model, name)`) tied with `model:FindFirstChild(name)` and `IsA`, and was 8% slower for `GetAttribute`. The Luau documentation advises against caching methods for this reason.

Other engine types behave differently. `Random:NextInteger` cached as `local nextInteger = rng.NextInteger` and called as `nextInteger(rng, 1, n)` was 1.28x faster. `math.random` was faster still. Do not assume either way; when the call is in a hot loop, compare both with `Bench`.

For your own Lua classes, `NAMECALL` has a fast path for a method stored in the object or in the table its metatable's `__index` points to: one level costs about 7 ns more than a function stored on the object. From the second level of inheritance on, every call does the full lookup through the chain, about 17 ns per level. Keep hot classes one level deep, or copy inherited methods into the class table.

## Signals and bindables

`BindableEvent:Fire()` costs about 200 ns plus the handlers. Tables passed through bindables are copied (and lose their metatables), so passing a large table through an event every frame allocates a copy every frame.

Each `Connect` creates a connection object. Connecting and disconnecting inside a per-frame loop allocates; connect once and keep a flag instead.

## Parallel Luau

Scripts under an `Actor` can run on other cores after `task.desynchronize()`. Each actor runs in its own Luau VM, so Lua tables are not shared between actors. Data moves between them by copy or through the engine.

What parallel code may touch is limited: many Instance properties can be read in parallel, few can be written. Writes to the DataModel need `task.synchronize()`, and each switch back to serial waits for the next serial point in the frame. Batch the results and write them in one serial step.

Ways for actors to talk, from what was measured or documented:
- `Actor:SendMessage(topic, ...)`: asynchronous, arguments copied. The receiver's handler runs later.
- `BindableEvent:Fire()`: marked "Write Parallel" in the API reference, so it can be called from a desynchronized thread. A practical way to hand results or signals to another script without a shared structure.
- `SharedTable`: one table visible to all actors. Convenient, but slow: in Studio a read cost 11x a plain table read, and a write or `SharedTable.increment` cost 27x a plain table write. Don't use it as the working storage of a hot loop. Read what you need into local tables, compute and write back the results once.
Parallelism pays when each actor gets a substantial amount of independent work per frame (raycasts for many projectiles, terrain or mesh generation, pathfinding for many agents). The documentation suggests many actors (dozens), not one per core, so the scheduler can balance them. For small jobs, the copying and synchronization cost more than the work itself. Measure the frame with and without parallel execution before keeping it.

## Native code

`--!native` at the top of a script (or `@native` on a function) compiles it to machine code. Roblox runs it for server scripts and for client scripts on Android only; other clients run the same code in the interpreter. It helps numeric code that stays inside Luau (math on numbers, vectors and buffers) and helps little with code dominated by engine calls or table allocation.
- Annotate parameter types, especially `Vector3` and `buffer`. Without annotations the compiled code guards for other types.
- `getfenv`/`setfenv`, wrong argument types for annotated functions, and breakpoints fall back to the interpreter.
- Native code memory is limited per game. `debug.dumpcodesize()` in the server Command Bar shows how much each script uses. Mark only hot modules or functions.

Nothing in this skill's cost tables covers native code. Measure native versions on a server script with `Bench` or the Script Profiler.