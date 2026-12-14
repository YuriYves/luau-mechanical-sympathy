# Encoding and compact data

Packing data into fewer bytes helps when bytes are the constraint: network traffic, saved data and very large grids that wouldn't fit in memory as tables. It doesn't make Luau code faster by itself. A value inside a table always takes a 16-byte slot, whatever its range and every pack or unpack is extra instructions. So encode at the boundaries (sending, saving, storing in bulk) and work on decoded values (numbers, `vector`) in hot code.

## Costs

Measured per entity, writing a 3D position for 256 entities:
| Form | Bytes | Per entity |
| :-- | --: | --: |
| Three numbers in a Lua table | 48 | 53 ns |
| `buffer.writef32` x 3 | 12 | 59 ns |
| `buffer.writeu16` x 3, quantized | 6 | 90 ns |
| `string.pack("<fff", ...)` | 12 | 142 ns |
| Read back: `buffer.readf32` x 3 into a `vector` | | 50 ns |
`buffer` is close to plain tables in speed and 4x to 8x smaller. `string.pack` is the slowest way and builds a string; prefer `buffer`.

## Quantization

A value in a known range stored with fewer bits: `q = (x - min) / (max - min) * (2^bits - 1)`, rounded. The error is at most half a step, `(max - min) / (2^bits - 1) / 2`.
| Data | Typical encoding | Error |
| :-- | :-- | :-- |
| Position in a 1,024-stud area | u16 per axis | 0.008 studs |
| Position relative to a chunk of 64 studs | u8 or u16 per axis | 0.13 or 0.0005 studs |
| Angle | u8 or u16 of a full turn | 0.7° or 0.003° |
| Unit vector (normal, direction) | Octahedral: 2 x u8 or 2 x u16 | at most 0.9° or 0.004° |
| Rotation | Quaternion "smallest three": the largest component is dropped and its index stored in 2 bits, the other three in 10 bits each, all in one u32 | about 0.1° |
| Health, ammo, small counters | u8 or u16 | exact |
Octahedral encoding maps the unit sphere onto a square: divide the vector by `|x| + |y| + |z|`, fold the lower hemisphere over the diagonals, and store the two coordinates. It wastes fewer codes than storing angles and decodes with a few additions and one normalize.

Position relative to something both sides know (a chunk origin, the previous position, the player) needs far fewer bits than an absolute position.

## Bit fields

Several small values packed into one 32-bit integer: `bit32.bor(a, bit32.lshift(b, 8), bit32.lshift(c, 16))`, and `bit32.extract(v, 8, 8)` to read. Shifts by a constant are cheaper as multiplications (`b * 256`) when every field is already a non-negative integer that fits its width; arithmetic does not truncate or wrap like `bit32` does, so a fraction or an out-of-range value spills into the neighbouring field. `bit32.extract` with a constant position and width is a dedicated fast builtin and the clearest way to read a field ([vm.md](vm.md)). In a table the packed number still takes 16 bytes, so this pays only when the result goes into a `buffer`, a string, or over the network.

For flags of many objects (visible, dirty, active), a `buffer` with one bit per object, or one byte per object, is compact and fast to clear (`buffer.fill`).

## Sending state over the network

The cheapest bytes are the ones not sent.
- Send only what changed. Keep the last state sent per client, and send entities whose state moved more than a threshold. A bitmask or a list of indices says which ones follow.
- Delta-encode against the last acknowledged state: small differences fit in a u8 or i8.
- Send at a lower rate than the frame rate (10 to 20 times per second for most things) and interpolate on the receiver.
- Pack the update into one `buffer` and send it with one `RemoteEvent` or `UnreliableRemoteEvent` call. Roblox encodes and compresses some argument types, buffers included, so the size on the wire is usually smaller than `buffer.len` but hard to predict. Many small remote calls per frame cost more in overhead than one larger one, and remotes are rate-limited to about 500 calls per second per client, shared by all remotes of the same type.
- Use `UnreliableRemoteEvent` for state that is replaced by the next update anyway (positions, aim). A lost packet is corrected by the next one. Unreliable events with payloads over 1,000 bytes are dropped, and because of compression you cannot always tell beforehand; Studio logs by how much an event went over. Keep unreliable updates well under the limit and split large ones.
- Variable-length integers (7 bits per byte, the high bit saying "more follows") suit ids and counts that are usually small. Decoding them is a loop of reads and `bit32` calls per value, so use them where bandwidth matters more than the CPU time of decoding.

## Storing data

For DataStores and other saved data, the same ideas shrink saves: quantize, pack small values, and store large homogeneous arrays (voxels, heightmaps, building grids) as a `buffer` or as one encoded string instead of nested tables. Run-length encoding works well for grids with long runs of the same value. Write a version number first so the format can change later.

Decode once when the data is loaded, into the working layout (SoA arrays, `vector`), not on every access.

## Large grids in memory

A 512 × 512 heightmap as a table of numbers is 4 MB of slots; as u16 in a `buffer` it is 0.5 MB, and as u8 0.25 MB. For grids that are read rarely relative to their size (terrain data, visibility, saved building layouts), the buffer is the right storage. For a grid read in a hot loop, compare both: each buffer read is a builtin call, slightly slower than a table read in the interpreter, but the smaller grid fits better in the CPU cache.