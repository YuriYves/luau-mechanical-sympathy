---
id: snapshot-codec
title: Entity snapshots packed into a buffer
summary: Id, position and yaw of many entities in 9 bytes each (u16 quantized positions, u8 yaw) for one remote call; plus octahedral unit vectors.
tags: [network, encoding, buffer, quantization]
module: SnapshotCodec.luau
test: test.luau
bench: bench.luau
see: [encoding.md, data.md]
---
# Entity snapshots packed into a buffer

Packs the state of many entities into one `buffer`: a 2-byte count, then 9 bytes per entity (a 16-bit id, three 16-bit coordinates quantized inside a known cube, and the yaw in one byte). One buffer goes in one `RemoteEvent` or `UnreliableRemoteEvent` call. It also has octahedral encoding, which stores a unit vector (a normal, an aim direction) in two 16-bit numbers.

## When to use

- A server sending positions of many entities (NPCs, projectiles, vehicles) to clients several times per second.
- Any state replicated by your own code, where the receiver interpolates between snapshots.
- Saving positions compactly (building layouts, placed objects) in a DataStore, after converting the buffer to a string.

## When not to use

- A handful of entities, or state that changes rarely. Send plain values; Roblox already replicates Instance properties.
- Positions that need more than the quantization step (Size / 65,535; 0.016 studs over a 1,024-stud area). Use a smaller area per region, positions relative to a chunk, or `writef32`.
- Values the code reads every frame on the same machine. Packing is for the network and storage ([encoding.md](../../references/encoding.md)); decode once on receipt into arrays of `vector`.

## How it works

- `SnapshotCodec.new(origin, size)` sets the cube the positions live in. Positions outside it are clamped to its faces.
- `encode(ids, positions, yaws, first, last)` writes entities `first .. last` into a new buffer of exactly the right size, so the whole buffer can be sent. The position is quantized with two `vector` builtins for all three axes, `vector.clamp` and `vector.floor`, which was 1.2× faster in Studio than rounding and clamping each axis separately.
- `decode(data, outIds, outPositions, outYaws)` fills the three arrays and returns the count. Pass the same arrays every time.
- `SnapshotCodec.fit(bytes)` says how many entities fit in a payload. Unreliable remote events drop payloads over 1,000 bytes, and Roblox's compression makes the final size hard to predict, so `fit(900)` (99 entities) leaves room; split larger snapshots with `first` and `last`.
- `encodeDirection(v)` and `decodeDirection(a, b)` map a unit vector to two integers 0 .. 65535 and back. Measured over 20,000 random directions, the largest error was 0.004°; with one byte per number it would be 0.9°.

Errors, checked by the test: positions within half a step per axis, yaws within half of 1/256 of a turn (0.7°).

## Cost

From `lms`, `bench.luau`: encoding and decoding a snapshot of 100 entities takes 23 µs, about 0.12 µs per entity each way. At 20 snapshots per second that is under 0.5 ms per second of CPU, and the payload is 902 bytes. Measured in Studio, writing a position as three `writef32` cost 59 ns per entity and as three quantized `writeu16` 90 ns ([encoding.md](../../references/encoding.md)); quantizing halves the bytes for a few tens of nanoseconds.

## Usage

```luau
-- Server
local codec = SnapshotCodec.new(Vector3.new(-512, -64, -512), 1024)
local perPacket = SnapshotCodec.fit(900)

local function sendSnapshot()
	for first = 1, npcCount, perPacket do
		local last = math.min(first + perPacket - 1, npcCount)
		remote:FireAllClients(codec:encode(npcIds, npcPositions, npcYaws, first, last))
	end
end

-- Client
local ids, positions, yaws = {}, {}, {}
remote.OnClientEvent:Connect(function(data: buffer)
	local n = codec:decode(data, ids, positions, yaws)
	for k = 1, n do
		setInterpolationTarget(ids[k], positions[k], yaws[k])
	end
end)
```

Both sides must build the codec with the same origin and size. To add fields (health, animation state), add bytes to `ENTRY` and write them in `encode` and `decode` in the same order.
