---
id: mesh-batch
title: EditableMesh vertices kept in Lua, sent in one batch
summary: Vertex positions live in a Lua array; each frame one BatchSetValues sends all of them or only the changed ones. 8x faster than SetPosition per vertex.
tags: [roblox, mesh, editablemesh, grass, batch]
module: MeshBatch.luau
test: test.luau
see: [roblox.md, simulation.md]
---
# EditableMesh vertices kept in Lua, sent in one batch

The positions of an `EditableMesh`'s vertices are kept in a Lua array of `vector`, which the simulation reads and writes freely. Once per frame, one `BatchSetValues` call sends them to the mesh: all of them with `flushAll`, or only the ones changed through `set` with `flush`. The mesh is never read back.

## When to use

- Grass, foliage, water surfaces, cloth, deforming terrain pieces: thousands of vertices that move every frame or often.
- Any mesh whose vertices your code computes. The Lua array is the source of truth; the mesh is only the output.

## When not to use

- Vertices that change once in a while (an edit tool, a one-time deformation). Call `SetPosition` for those few.
- More than 60,000 vertices or 20,000 triangles in one mesh: that is the `EditableMesh` limit. Split into chunks, which also gives a unit for culling and time slicing.
- Effects the engine already does: terrain grass sways with `Workspace.GlobalWind` at no script cost.

## How it works

- `MeshBatch.new(mesh, ids, positions)` keeps both arrays (not copies). `ids[i]` is the vertex id `AddVertex` returned for the vertex whose position is `positions[i]`.
- `set(i, position)` writes `positions[i]` and marks `i`, once, in a dirty list.
- `flush()` copies the marked ids and positions into two reusable arrays and sends them in one call. `BatchSetValues` requires both arrays to have the same length and sends them whole, so the tail left by a longer previous batch is cut off with `nil`; nothing is allocated once the arrays have reached their largest size.
- `flushAll()` sends the full arrays as they are. When you update most vertices, write `positions[i]` directly in your loop (no `set`) and call `flushAll`.

`BatchSetValues` and `SetPosition` cannot be called from parallel code; the getters can. In an Actor, compute the positions in parallel, then `task.synchronize()` and flush.

## Cost

Measured in Studio on one mesh of 1,024 vertices:

| Per frame | Time |
| :-- | --: |
| `flushAll`, all 1,024 vertices | 36 µs |
| `set` on 100 vertices, then `flush` | 19 µs |
| `SetPosition` on 100 vertices | 32 µs |
| `SetPosition` on all 1,024 vertices | 297 µs |

Sending everything costs 36 ns per vertex, 8× less than `SetPosition`. Marking a vertex with `set` and sending it with `flush` costs about 190 ns per changed vertex, so `flush` beats `flushAll` while fewer than about a fifth of the vertices change per frame. For grass, where a chunk's tips either all move (wind) or none do, use `flushAll` per chunk that moved, and skip the chunks that did not.

## Usage

```luau
local MeshBatch = require(path.to.MeshBatch)

local mesh = AssetService:CreateEditableMesh()
local ids, tips = {}, {}
for i, base in bladeBases do
	tips[i] = base + Vector3.new(0, 2, 0)
	ids[i] = mesh:AddVertex(tips[i])
end
-- ... add the other vertices and triangles, create the MeshPart ...

local batch = MeshBatch.new(mesh, ids, tips)

RunService.Heartbeat:Connect(function()
	local t = os.clock()
	for i, base in bladeBases do
		tips[i] = base + Vector3.new(math.sin(t + base.X * 0.3) * 0.3, 2, 0) + bend[i]
	end
	batch:flushAll()
end)
```
