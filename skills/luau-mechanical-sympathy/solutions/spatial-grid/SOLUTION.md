---
id: spatial-grid
title: Spatial hash grid for moving points
summary: Radius queries over thousands of moving points on the XZ plane; insert, move and query allocate nothing.
tags: [spatial, grid, query, neighbours]
module: SpatialGrid.luau
test: test.luau
bench: bench.luau
see: [spatial.md, data.md]
---
# Spatial hash grid for moving points

Space is cut into square cells. Each cell keeps the points inside it as a doubly linked list threaded through flat arrays indexed by point id (`Next[id]`, `Prev[id]`), and a hash maps each cell key to the first point of its list. A radius query visits only the cells the circle touches.

## When to use

- Hundreds to tens of thousands of points that move every frame, asked "what is near here" many times per frame: neighbours for flocking or crowd separation, projectiles against agents, finding the players near an effect.
- Points that only exist in Lua data (agents, particles, simulated projectiles). The engine's spatial queries only know parts.
- Query radii of similar size. Make the cell about as large as the usual radius.

## When not to use

- A few dozen points. Brute force over an array is as fast and has nothing to keep in sync.
- Static points with many queries: sort them once (Morton order, a k-d tree) instead of paying for links.
- Objects of very different sizes, or queries much larger than the cell: a query of radius 10 cells visits over 400 cells. Use a hierarchical grid or a tree ([spatial.md](../../references/spatial.md)).
- Physical parts already in the Workspace: `GetPartBoundsInRadius` knows them without a copy.
- Full 3D with lots of vertical spread (flying swarms). Extend the key with a third coordinate.

## How it works

- `insert(id, x, z)` stores the position in `X[id]`, `Z[id]` and pushes the id at the front of its cell's list. Ids are small integers (1 to capacity); larger ids work but grow the arrays.
- `move(id, x, z)` recomputes the cell. Most moves stay in the same cell, and then only the two coordinates are written. When the cell changes, the id is unlinked in O(1) (that is what `Prev` is for) and linked into the new cell.
- `queryRadius(x, z, r, out)` walks the cells the circle overlaps, tests the exact distance, writes matching ids to `out[1 .. n]` and returns `n`. Pass the same `out` table every time; it grows to the largest result once and is then reused. Entries past `n` are stale; read only up to `n`.
- Cell keys are one number, `(cx + 32768) * 65536 + (cz + 32768)`, so cell coordinates must stay within ±32,768 (±262,000 studs with 8-stud cells). A cell that empties keeps its key with a 0 head, so the hash never shrinks and never reallocates for cells it has seen.

## Cost

From `lms`, the workload in `bench.luau`: 1,000 agents in a 512 × 512 area, each moving every frame and querying 8 studs around itself.

| Version | Per frame |
| :-- | --: |
| This grid, 8-stud cells | 0.80 ms |
| Brute force, every agent tests every agent | 25.7 ms |

Most of the grid's time is the cell lookups. A variant with a fixed area and a flat array of cells (no hash) was only 6% faster here, since clamping coordinates to the area costs about what the hash saves, so the hash version is the one kept: it works on any map.

Measured in Studio for a single query with the cell equal to the radius ([spatial.md](../../references/spatial.md)): 0.35 µs with 64 points in the world and 0.98 µs with 2,048, against 1.8 µs and 66 µs for brute force.

## Usage

```luau
local SpatialGrid = require(path.to.SpatialGrid)

local grid = SpatialGrid.new(8, #agents) -- cells of 8 studs
local nearby = {}

for id, position in positions do
	grid:insert(id, position.X, position.Z)
end

RunService.Heartbeat:Connect(function(dt)
	for id, position in positions do
		grid:move(id, position.X, position.Z)
	end
	for id, position in positions do
		local n = grid:queryRadius(position.X, position.Z, 8, nearby)
		for k = 1, n do
			local other = nearby[k]
			if other ~= id then
				separate(id, other)
			end
		end
	end
end)
```

When an agent despawns, call `grid:remove(id)` and reuse the id for the next one, so the arrays stay dense.
