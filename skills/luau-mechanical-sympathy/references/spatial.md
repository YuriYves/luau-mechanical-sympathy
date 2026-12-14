# Spatial work

"What is near this point", "does this touch anything", "how far is the closest surface": when a game asks questions like these many times per frame, the choice of structure decides the cost far more than the code that tests one object. A structure that skips 99% of the candidates beats any tuning of the loop that tests them all.

Start from the question and from how the data behaves, then pick:
| Situation | Good fits |
| :-- | :-- |
| Few objects (tens), few queries | Brute force over an array |
| Many moving points, radius or box queries of similar size | Uniform grid or spatial hash |
| Many consumers each asking "what affects me" (grass, water, fog, crowds) | A field: write the sources into a grid once, let consumers read one cell |
| Many particles colliding with a few known shapes | Signed distance functions of those shapes |
| Static points or boxes, many queries | Morton-sorted arrays in chunks, a k-d tree, or a BVH |
| Moving objects of very different sizes, all pairs that overlap | Sweep and prune, or a hierarchical grid |
| Parts and terrain that physics already knows about | Engine spatial queries |
| Work that only matters if the player can see it | Frustum and distance culling, per cell |
Several of these combine. A typical large simulation uses a grid to find candidates, a field to spread influence, and SDFs for the exact test.

## Brute force

Testing every object with `vector.dot` costs about 27 ns per object. For tens of objects that is fine, and it has no structure to maintain. The cost is objects × queries: 100 agents each looking for neighbours among 100 agents is 10,000 tests, about 0.3 ms per frame, and 1,000 agents is 30 ms. When the relation is symmetric (A near B means B near A), testing each pair once halves that. Brute force over a SoA layout or an array of `vector` is the baseline every structure must beat.

## Uniform grid and spatial hash

Divide space into cells of one size, keep the objects of each cell, and test only the cells a query touches. Measured, one radius query with the cell size equal to the radius (9 cells visited), in a sparse 512 x 512 world:
| Objects | Brute force | Grid |
| --: | --: | --: |
| 16 | 0.44 µs | 0.35 µs |
| 64 | 1.77 µs | 0.35 µs |
| 256 | 6.7 µs | 0.42 µs |
| 2,048 | 66 µs | 0.98 µs |
The grid pays for each cell it visits (about 35 ns, mostly empty cells here) plus the objects in them. Brute force wins when there are very few objects or when queries cover most of the world.
- Make cells about the size of the typical query radius. Much smaller and a query visits many cells; much larger and each cell holds too many objects.
- Key cells with one number, never strings or nested tables. On a bounded map, `cx + cz * width + 1` with cells counted from 0 is an index into a flat array made with `table.create`, so lookups use the array part. On an unbounded map, offset the coordinates so they are never negative before combining them (`(cx + 32768) * 65536 + (cz + 32768)`); `cx * 65536 + cz` alone gives the same key to (1, -1) and (0, 65535).
- A bounded world can use a flat array of cells and skip the hash.
- Store each cell's objects as an index-linked list in flat arrays (see [data.md](data.md)). When an object moves, recompute its cell and relink only if the cell changed. With a flat array of cells nothing allocates. With a hash of cells, the first visit to a new cell adds a key and can resize the hash; that stops once the set of occupied cells settles.

## Fields: invert the query

When many consumers each ask "which sources affect me", turn the question around. Each source writes its influence into a grid once (a splat), and each consumer reads the cell it sits in. The cost becomes sources × cells per splat plus one read per consumer, instead of consumers × sources.

Measured with 8,192 grass blades in a 128 × 128 stud area, players pushing the grass within 3 studs:
| Players | Each blade tests every player | Players splat a 1-stud field, blades read one cell |
| --: | --: | --: |
| 4 | 1.36 ms | 0.55 ms |
| 32 | 9.5 ms | 0.61 ms |
The field version barely changes with the number of players. It also gives decay for free: write with `math.max` instead of clearing, multiply the field by 0.9 each frame, and the grass springs back over time with no per-blade state. Set cells below a small threshold to zero, or values decaying forever reach the slow subnormal range ([cpu.md](cpu.md)), and only decay cells that are not already zero.

The same pattern covers wind gusts, explosions pushing foliage, footprints in snow, a heat map for AI, influence maps, flow fields for crowds (one pathfinding pass writes a direction per cell, every agent reads its cell) and fog of war. Its limits: the result is only as fine as the cell size, and a field covering a large world needs to be sparse (a hash of chunks) or follow the player.

## Signed distance functions

A signed distance function (SDF) returns the distance from a point to a shape's surface, negative inside. Measured per point in Luau with the `vector` library:
| Shape | Cost per point |
| :-- | --: |
| Sphere | 31 ns |
| Capsule (segment with radius) | 59 ns |
| Box | 70 ns |
The usual formulas (sphere `|p - c| - r`, box via `abs(p) - half`, capsule via the clamped projection on the segment) are short and branch-free. What SDFs are good for:
- Collision of many simple bodies against a few shapes. A particle, grass tip or rope node is pushed out along the gradient when the distance is negative. Testing 8,000 grass tips against 4 capsules is about 2 ms, with no structure at all. With many shapes, use a grid to find the nearby ones first.
- Soft falloff. Distance gives "how close" directly, so a bend that fades over 2 studs is `math.clamp(1 - d / 2, 0, 1)`.
- Combining shapes. `math.min(d1, d2)` is a union, `math.max(d1, -d2)` a subtraction, and a smooth minimum blends shapes with a rounded joint.
- Baked distance grids. For static geometry with a complex shape, compute the distance once per grid point at load time and sample the grid at run time (trilinear interpolation, about 8 reads). It replaces raycasts against the level for things like "how far from the nearest wall" in AI or particle code.
Ray marching an SDF (stepping along a ray by the distance to the scene) needs many evaluations per ray, so in Luau it suits a handful of rays per frame, not one per pixel.

## Engine queries

For parts and terrain that are already in the Workspace, the engine keeps its own spatial structures. `workspace:Raycast`, `Spherecast`, `Blockcast`, `GetPartBoundsInRadius`, `GetPartBoundsInBox` and `GetPartsInPart` query them in C++. Each call crosses into the engine and the overlap queries allocate a result array, so they are not cheap per call, but you do not have to keep anything in sync. They are the right tool when the objects are physical parts anyway.

They are the wrong tool when the objects only exist in Lua data (particles, projectiles simulated in tables, grass blades, crowd agents), or when you would call them thousands of times per frame. Keep those in your own structure.

## Sorted orders: Morton and Hilbert

A Morton code (Z-order) interleaves the bits of the cell coordinates into one integer. Sorting objects by it puts objects that are close in space mostly close in the array. A region query then scans a few short runs, and memory is read in order.

It suits static data: the sort happens once, and queries do not allocate. The luau-morton-grid module uses it for static objects, stored in Morton-sorted parallel arrays split into chunks with bounding boxes, so whole chunks are accepted or rejected with one test. Dynamic objects go in a hash grid with index-linked lists instead, and very small dynamic sets fall back to a linear scan, because every structure has a fixed overhead.

Encoding a Morton code takes a few dozen arithmetic or `bit32` operations per point. With `bit32` the code has 32 bits: 16 per axis in 2D, 10 per axis in 3D. Larger 3D grids need arithmetic on doubles (up to 53 bits) or two codes. Compute it once per static object, not per query. Hilbert curves keep neighbours slightly closer than Morton order, but encoding costs more, which in Luau usually outweighs the gain.

Sorting by Morton code is also a cheap way to improve any SoA layout: if entities are processed in space order, the ones that interact sit near each other in the arrays.

## Trees

- Quadtree or octree: cells split where objects are dense. Good for uneven density (a few crowded towns in a large empty map).
- BVH: a tree of bounding boxes around objects. Good for objects of very different sizes and for raycasts against many objects. A linear BVH, built by sorting objects by Morton code and grouping neighbours, is the simplest to build. Objects that move a little can refit the boxes bottom-up instead of rebuilding.
- k-d tree: splits points along alternating axes. Good for nearest-neighbour queries on static points (closest spawn, closest node of a navigation graph).
In Luau, store any tree as flat arrays with child indices (`left[i]`, `right[i]`, `minX[i]`, ...), not as nested tables. Traversal uses a small explicit stack (an array and a counter), not recursion. Prefer a grid unless density or object size varies a lot: a tree has more code and more steps per query.

## Moving objects that overlap

To find all overlapping pairs among moving objects of different sizes, sweep and prune sorts the objects' intervals along one axis and only tests pairs whose intervals overlap. Because objects move little between frames, the order is almost sorted already, and an insertion sort fixes it in close to linear time. This is temporal coherence doing the work.

A hierarchical grid (several grids with cell sizes 1, 4, 16, ...) puts each object in the level that matches its size, so a huge object does not fill hundreds of small cells.

## Culling

Testing a sphere against the view frustum is six plane tests. Roblox culls rendering itself, so culling here is about your own work: skipping updates for effects, animation, foliage or UI that cannot be seen. Cull whole grid cells or chunks first, then objects in the visible ones.

Distance works the same way: objects beyond some distance update less often or not at all (see [time.md](time.md) and [simulation.md](simulation.md)).

Skipping work is only worth it when the work costs more than the test. Skipping a 2 µs update with a 50 ns test is a clear gain; skipping a 100 ns update is not, unless whole cells are skipped at once.