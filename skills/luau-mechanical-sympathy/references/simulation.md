# Simulations

Grass that bends around players, trees in the wind, water ripples, cloth, crowds, flocks, particles simulated in Lua: systems that update thousands of small things every frame. They are where Luau performance matters most, and where the design choices of [optimizing.md](optimizing.md) pay the most.

## The shape of a simulation frame

Almost every simulation has three stages:
1. Inputs: read the few things from the engine that drive it (player positions, wind, time).
2. Step: update the state, kept in Lua arrays.
3. Output: write the result to the engine (mesh vertices, bones, part CFrames, attributes).
Keep the state in Lua, in SoA arrays or arrays of `vector` ([data.md](data.md)). Read the inputs once per frame into locals. Write the output in as few engine calls as possible, and only for what changed. Engine calls cost 100 ns to several µs each ([costs.md](costs.md)), so a design that makes one engine call per item per frame is usually already over budget at a few thousand items, before any Lua work.

## Worked example: interactive grass

Measured in Studio, per blade per update:
| Work | Per blade |
| :-- | --: |
| Wind sway, `sin` of time and position, tip vertex computed | 89 ns |
| Interaction spring (read a field cell, integrate, compute tip) | 130 ns |
| Upload one vertex with `EditableMesh:BatchSetValues` | 36 ns |
| Upload one vertex with `EditableMesh:SetPosition` | 290 ns |
For 20,000 blades, updating everything every frame costs about (89 + 36) x 20,000 = 2.5 ms for wind alone, with per-vertex `SetPosition` 7.6 ms. That is too much for one effect. The design below brings it to about 0.8 ms, and lower once off-screen chunks are skipped, without making the grass look visibly worse at normal sway speeds.

### Output

Options for what a blade is:
- A Part or MeshPart per blade. Every blade moved is a CFrame write: 183 ns measured on a part outside the Workspace, more inside it, where physics and change events react. `workspace:BulkMoveTo` reduces the call overhead. Workable for hundreds of blades, not tens of thousands.
- Bones in a skinned mesh, or parts on `Motor6D` joints. One `Transform` write per bone or joint, about 200 ns of Lua-side cost each, the same as a CFrame write, but the engine applies all of them later in one parallel batch instead of updating physics on every write ([roblox.md](roblox.md)). The right choice for hundreds to a few thousand moving pieces, such as a sea of parts on a sine wave.
- An `EditableMesh` per chunk of grass (say 16 x 16 studs), with the blade tips as vertices. One `BatchSetValues` per chunk per update moves all of them for 36 ns per vertex.
- Terrain grass, which the engine sways with `Workspace.GlobalWind` at no script cost, but which cannot bend around players.
The mesh per chunk is the only one of these that scales to tens of thousands of interactive blades. Chunks also give the unit for culling, time slicing and parallel work.

### Wind is stateless, so it can skip frames

Sway computed as a function of position and the current time needs no memory of previous frames. Any blade can be updated on any frame and will be exactly right when it is. Updating a quarter of the blades per frame (strided, so neighbours alternate) cost 0.25x the full update in the measurement, and at a sway frequency of one or two cycles per second the difference is hard to see. Far chunks can update every 8 or 16 frames, or stop when they are off screen.

### Interaction is stateful, so only run it where it happens

The spring that makes a blade bend away and spring back needs a bend and a velocity per blade. Run it only in chunks near a player: with 20,000 blades and players near 5% of them, that is 1,000 springs, about 0.13 ms.
- Players write their influence into a small field per active chunk; blades read one cell. With 32 players this was 15x faster than every blade testing every player ([spatial.md](spatial.md)).
- A chunk becomes active when a player comes within range. It goes back to wind-only when every blade's bend and velocity are near zero: the activity set shrinks by itself.
- Combine the two: tip = base + wind sway + spring bend.

### Budget

| Part | Cost per frame |
| :-- | --: |
| Wind, 20,000 blades, 1/4 per frame | 0.45 ms |
| Springs, 1,000 active blades | 0.13 ms |
| Upload, about 6,000 changed tips, one `BatchSetValues` per changed chunk | 0.22 ms |
| Total | about 0.8 ms |
Wind and spring are added in Lua before the upload, so each changed vertex is sent once.

Cutting wind further for off-screen and distant chunks brings it lower. The point is the order of the decisions: the representation, what is stateless, and what is active decided almost all of the cost. Instruction-level tuning of the wind loop would have saved maybe 20% of 2.5 ms.

## Activity and sleeping

Most simulated things are at rest most of the time. Keep an explicit list of active items, add to it when something disturbs an item, and remove an item when it settles (velocity and displacement under a threshold for a few frames). The per-frame cost then follows activity instead of world size. A swap-remove dense array, or a sparse set ([data.md](data.md)), keeps adding and removing O(1). When removing while iterating, walk the array backwards, or the element swapped into the hole is skipped this frame.

## Update tiers

Not every item needs the same rate. A common split:
| Tier | Example | Update rate |
| :-- | :-- | :-- |
| Near, visible | grass around the player, nearby NPCs | every frame |
| Mid | the rest of the screen | every 2 to 4 frames |
| Far or off screen | distant chunks | every 8 to 16 frames, or not at all |
Assign tiers per chunk, not per item, and recompute them a few times per second, not per frame. Stateful items in a slower tier must integrate with the time since their last update ([time.md](time.md)).

## Stability

Simulations driven by a variable frame time can explode when one frame takes long. Whether to guard against it depends on the simulation. A stateless effect (wind as a function of time) cannot explode and needs nothing. A closed-form spring ([numeric.md](numeric.md)) is stable for any step. An explicit spring or a chain of constraints is not, and there a limit on the step is worth it: `math.min(dt, 1/30)` once per frame costs a few ns, nothing next to the loop it protects. Do not clamp per item what can be clamped once per frame; a `math.clamp` inside a loop of 20,000 items is a builtin call each, and it only pays when each item really can go out of range. Use semi-implicit Euler (velocity first, then position with the new velocity) or Verlet; plain Euler gains energy and springs blow up. A stiff spring may need two substeps. Damping must be strong enough for the largest `dt` you allow. See [numeric.md](numeric.md).

## Parallel Luau

Simulations split well across Actors because chunks are independent. A layout that works:
- One Actor per group of chunks (aim for dozens of Actors, not one per core, so the scheduler can balance them). Each Actor owns the state of its chunks in its own Lua arrays and its own meshes.
- Each frame, in a `ConnectParallel` handler (or after `task.desynchronize()`), read the inputs and run the step. Most property reads are allowed in parallel; check the thread safety label of each API in the reference.
- `task.synchronize()` once, then write all output: `BatchSetValues` and other setters are not safe in parallel. Keep the serial part to the writes.
- Feed inputs that are not readable from the DataModel with `Actor:SendMessage` (asynchronous, arguments copied) or a `BindableEvent`. Do not keep hot state in a `SharedTable`: reads cost 11x and writes 27x a plain table ([roblox.md](roblox.md)).
Parallel execution only pays when each Actor has a real amount of work per frame, roughly a few hundred µs or more. Splitting 0.8 ms of work into 32 pieces adds scheduling and synchronization costs comparable to the work. Do the single-threaded design first; go parallel when the measured step is still several ms and the work divides cleanly. This skill has no measurements of Actor overhead; measure the frame with the MicroProfiler with and without it.

## Server or client

Effects that only exist for looks (grass, foliage, water ripples, particles) belong on the client, which also sees only what is near the player. Each client simulates only its surroundings and no network traffic is needed. Server-side simulations should be the ones that change gameplay, and they should send compact results (see [encoding.md](encoding.md)), not per-item state every frame.