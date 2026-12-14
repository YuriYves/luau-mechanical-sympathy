# Data and memory

## How Luau stores values

Every Luau value occupies a 16-byte slot: a number, boolean, `vector` and a reference to a table all take the same space. A table is a 48-byte header plus two separately allocated blocks: an array part for keys `1..n`, one 16-byte slot per key, and a hash part for everything else, 32 bytes per node. Reading `t[i]` from the array part is a bounds check and a load. Reading `t.name` goes through the hash part, sped up by a one-slot guess cached in the instruction (see [vm.md](vm.md)).

Two consequences:
- Integer keys that start at 1 and have no holes stay in the array part. `t[0]`, negative keys or keys far past the end go to the hash part, which costs about 14 ns more per access.
- A table of 1,000 small tables is a thousand or more separate allocations: each small table is a header plus its own array or hash block. Created in one burst, they start out close together in memory; after a long session of creating and freeing, they end up scattered. Walking them touches all of them.

## Layout: struct of arrays by default

There are three ways to store N entities with fields `a, b, c, d`:
- Array of structs (AoS): `ents[i] = {a = ..., b = ..., c = ..., d = ...}` or `ents[i] = {a, b, c, d}`.
- Struct of arrays (SoA): one array per field, `A[i]`, `B[i]`, `C[i]`, `D[i]`.
- One flat interleaved array: `{a1, b1, c1, d1, a2, b2, ...}`, read as `t[o]`, `t[o + 1]`, `t[o + 2]`, `t[o + 3]`.
For data that a per-frame loop walks, start with SoA. Hot loops usually read two or three fields of entities that have ten, and SoA lets them read only those. Each field is one array in one block of memory, nothing else is loaded, and there is one table per field instead of one per entity. Measured in Studio, moving 65,536 entities that have 10 fields:
| Layout | Time per pass | Relative |
| :-- | --: | --: |
| SoA, the 2 fields the loop uses | 2.4 ms | 1.0 |
| AoS, records allocated in order | 7.2 ms | 3.0 |
| AoS, records allocated at different times (scattered) | 16.4 ms | 7.0 |

Records that were created at different times live far apart in memory, which is the normal state of a long-running game, so the 7× row is the realistic one.
SoA also allows generic iteration over one field while indexing the others with the same `i`, which skips one table read per element:
```lua
for i, x in X do
	X[i] = x + VX[i] * dt
end
```
The flat interleaved array is the worst of the three. Every field read needs an extra addition for `o + k`, the indices cannot be iterated generically, and the loop still pulls every field of every entity through the cache. Updating 4 fields per entity:
| Layout, all 4 fields used | 256 entities | 32,768 entities |
| :-- | --: | --: |
| AoS of small arrays `{a, b, c, d}` | 1.0 | 1.0 |
| SoA, generic iteration | 1.14 | 0.99 |
| AoS of records `{a = ..., ...}` | 1.25 | 1.21 |
| SoA, numeric `for` | 1.32 | 1.14 |
| Flat interleaved `t[o + k]` | 1.49 | 1.26 |
This table also shows where AoS wins: when the record is small and the loop reads all of it, an array record (`r[1]`, `r[2]` compile to a cheap constant-index read) is as fast as SoA or faster. The same holds when code works on one whole entity at a time (event handlers, networking one object, gameplay logic) and when entities are few. SoA is the default for bulk data walked every frame; AoS of small arrays is a reasonable choice for small records always used together; the flat interleaved array has no case where it is the best choice in Luau.

A common middle ground is hot/cold splitting: the fields the per-frame loop reads go in parallel arrays, the rest (names, references to Instances, configuration, rarely read state) stay in one record per entity, indexed by the same `i`.

Layout is an architecture decision. Changing it late touches every piece of code that reads the data, so decide it when the data is designed, and only bother for data that is both large and walked often.

## vector

`vector` (the type behind `Vector3` in Luau, created with `vector.create` or `Vector3.new`) holds three 32-bit floats in one slot. Arithmetic on it is one instruction for all three components, and it does not allocate. Moving 256 entities, an array of `vector` positions and velocities was 2.5x faster than separate x, y, z arrays.

Use it for 3D math whenever 32-bit precision is enough. Prefer the `vector` library (`vector.dot`, `vector.magnitude`, `vector.normalize`) to the `Vector3` methods: `v.Magnitude` and `v:Dot(w)` go through a metatable and cost about 4x more than the library builtins.

## buffer

A `buffer` is a fixed-size block of raw bytes with typed reads and writes (`buffer.readf32`, `buffer.writeu16`, ...). In the interpreter each access is a builtin call, and moving 256 entities stored as f64 in a `buffer` was 1.4x slower than plain arrays.

Where it does pay:
- Size. An f32 takes 4 bytes in a buffer and 16 in a table; a u8 takes 1. Large grids, voxel data and caches shrink 4x to 16x, which also helps the CPU cache.
- Garbage collection. A buffer holds no references, so the collector treats it as one object however large it is. A table of 100,000 numbers is cheap to trace too, but a table of tables is not.
- Serialization and networking. Packing state into a buffer before sending it is smaller and faster than building strings or nested tables.
- Native code. With `--!native`, buffer reads and writes compile to direct memory access. This was not measured here; so measure it on a server script if it matters.

## Allocation and the garbage collector

Every table, closure, userdata, buffer and coroutine is an allocation, and so is every new string. Strings are interned: building a string whose contents already exist returns the existing one after hashing it, so repeated identical strings allocate once. Luau's allocator is fast, but every allocated byte must later be found and freed by the incremental collector, and the collector runs in small steps interleaved with your code. The cost shows up in later frames, often in code that did not allocate.

Measured costs, collector work included: about 1.4 ns per byte plus about 45 ns per extra block, for short-lived objects. This is an average. The collector's real work depends on how much live data it has to trace and how many references that data holds, so a large heap of tables pointing at tables makes every cycle more expensive, while large buffers and number arrays add little. An empty table is 48 bytes. In practice:
- Returning `{a, b}` from a function called in a loop was 12x slower than `return a, b`.
- Creating a closure inside a loop was 5.7x slower than defining the function once outside it.
- Building a small table and reading one field (`local t = {x = i, y = i}`) cost 20x more than keeping the two numbers in locals.
- A table that grows one element at a time reallocates its array part each time it fills (at 1, 2, 4, 8 ... slots), and each time counts all its keys. `table.create(n)` sizes it once, to exactly n slots.

Ways to allocate less, from most to least effective:
1. Do not create the object. Return several values, pass numbers instead of small tables, keep state in locals or in fields of an existing table.
2. Reuse a table. `table.clear(t)` empties it and keeps its capacity, so filling it again does not reallocate. A scratch table at module level, cleared on each call, is the usual form. Only do this when no caller keeps a reference to the result. Keep a count next to it and loop `for i = 1, n`: `for _, v in t` walks the whole capacity, and on a table that once held 8,192 items and now holds 16 it was 37x slower.
3. Size it once. `table.create(n)` when the size is known, and fill by index.
Do not reach for an object pool for small Lua tables. In Studio a pool of `{x, y}` tables (pop from a free list, set fields, push back) was 35% slower than allocating new ones, because the pool's own bookkeeping costs more than the allocator. Pools pay for objects that are expensive to create: Instances (`Instance.new` costs about 2.6 µs and `Clone` about 20 µs), large tables, or anything with costly setup.

Watch for allocation hidden in common calls: `string.format`, `..` on strings, `tostring`, `table.pack`, varargs captured into a table (`{...}`), `coroutine.wrap`, `string.split`, and Roblox calls that return new arrays (`GetChildren`, `GetDescendants`, `GetPartsInPart`).

## Flat structures with indices

When a structure has many small nodes (linked lists, trees, graphs, grid cells), storing each node as a table means one allocation per node and pointer chasing through scattered memory. Storing the nodes as parallel arrays indexed by integers avoids both:
```lua
local nextOf = table.create(capacity, 0) -- next index in the same list, 0 = end
local headOf = {} -- cell->first index
local function link(i, cell)
	nextOf[i] = headOf[cell] or 0
	headOf[cell] = i
end
```
This is how intrusive linked lists, free lists and spatial hash buckets are usually built in flat form. Free slots go on a free list (a stack of indices), so removing and adding never allocates.
A sparse set gives O(1) add, remove and membership with dense iteration: a dense array of ids, plus a map from id to position. Remove by moving the last element into the hole. Iteration over the dense array is a plain array loop. This is the core of most ECS designs.
Use these when the number of nodes is large and they change often. For a few dozen objects, tables with fields are simpler and just as fast.

## Packing and quantization

Packing several small values into one number (bit fields) or storing reduced precision (a normal vector as two 16-bit values, a position on a fixed grid) saves space. In Luau the saving only exists where the storage is compact: in a `buffer`, string, or on the network. A packed integer in a table still takes a 16-byte slot, and unpacking it costs instructions every time it is read.

So pack for storage and transmission, unpack once into locals or vectors when the data is used, and do not pack data that a hot loop reads every frame unless memory is the real constraint.