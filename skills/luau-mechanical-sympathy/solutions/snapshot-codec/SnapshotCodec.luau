--!strict
--!optimize 2

--[[
	SnapshotCodec
	Packs the state of many entities (id, position, yaw) into one buffer for a
	RemoteEvent or UnreliableRemoteEvent: 9 bytes per entity, positions
	quantized to 16 bits per axis inside a known area. Also encodes unit
	vectors in two 16-bit numbers (octahedral encoding).
	lms solutions get snapshot-codec
]]

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const HEADER: size_t		= 2 -- u16 entity count
const ENTRY: size_t			= 9 -- u16 id, u16 x, u16 y, u16 z, u8 yaw
const LEVELS: number		= 65535
const TAU: number			= 2 * math.pi
const YAW_SCALE: number		= 256 / TAU
const HALF: vector			= vector.create(0.5, 0.5, 0.5)
const TOP: vector			= vector.create(LEVELS, LEVELS, LEVELS)

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const SnapshotCodec = {}
SnapshotCodec.__index = SnapshotCodec

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function QUANTIZE(Value: number): number
	return math.clamp(math.floor(Value + 0.5), 0, LEVELS)
end

const function SIGN(Value: number): number
	return if Value < 0 then -1 else 1
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates a codec for positions inside the cube from Origin to Origin + (Size, Size, Size).
-- Positions outside are clamped to it. The step is Size / 65535 (0.016 studs for 1,024 studs).
function SnapshotCodec.new(Origin: vector, Size: number): SnapshotCodec
	return setmetatable({
		Origin = Origin,
		Scale = LEVELS / Size,
		Step = Size / LEVELS,
	}, SnapshotCodec)
end

-- Bytes needed for Count entities.
function SnapshotCodec.size(Count: size_t): size_t
	return HEADER + Count * ENTRY
end

-- How many entities fit in Bytes (use 900 for an UnreliableRemoteEvent, which drops payloads over 1,000 bytes).
function SnapshotCodec.fit(Bytes: size_t): size_t
	return math.max((Bytes - HEADER) // ENTRY, 0)
end

-- Packs entities First .. Last of the arrays into a new buffer. Ids must be 0 .. 65535; Yaws are in radians.
function SnapshotCodec.encode(self: SnapshotCodec, Ids: array<size_t>, Positions: array<vector>, Yaws: array<number>, First: size_t, Last: size_t): buffer
	const Count: size_t = math.max(Last - First + 1, 0)
	const Data: buffer = buffer.create(HEADER + Count * ENTRY)
	buffer.writeu16(Data, 0, Count)
	const Origin: vector = self.Origin
	const Scale: number = self.Scale
	local Offset: size_t = HEADER
	for Index = First, Last do
		-- Round and clamp all three axes at once: two builtins for the whole vector.
		const Q: vector = vector.floor(vector.clamp((Positions[Index] - Origin) * Scale + HALF, vector.zero, TOP))
		buffer.writeu16(Data, Offset, Ids[Index])
		buffer.writeu16(Data, Offset + 2, Q.X)
		buffer.writeu16(Data, Offset + 4, Q.Y)
		buffer.writeu16(Data, Offset + 6, Q.Z)
		buffer.writeu8(Data, Offset + 8, math.floor(Yaws[Index] * YAW_SCALE + 0.5) % 256)
		Offset += ENTRY
	end
	return Data
end

-- Unpacks a buffer made by encode into OutIds, OutPositions and OutYaws (1 .. n) and returns n.
function SnapshotCodec.decode(self: SnapshotCodec, Data: buffer, OutIds: array<size_t>, OutPositions: array<vector>, OutYaws: array<number>): size_t
	const Count: size_t = buffer.readu16(Data, 0)
	assert(buffer.len(Data) >= HEADER + Count * ENTRY, "snapshot is shorter than its count")
	const Origin: vector = self.Origin
	const Step: number = self.Step
	local Offset: size_t = HEADER
	for Index = 1, Count do
		OutIds[Index] = buffer.readu16(Data, Offset)
		OutPositions[Index] = Origin + vector.create(
			buffer.readu16(Data, Offset + 2),
			buffer.readu16(Data, Offset + 4),
			buffer.readu16(Data, Offset + 6)
		) * Step
		OutYaws[Index] = buffer.readu8(Data, Offset + 8) / YAW_SCALE
		Offset += ENTRY
	end
	return Count
end

-- Encodes a unit vector as two integers 0 .. 65535 (octahedral encoding, error at most 0.004 degrees).
function SnapshotCodec.encodeDirection(Direction: vector): (number, number)
	const X, Y, Z = Direction.X, Direction.Y, Direction.Z
	const Sum: number = math.abs(X) + math.abs(Y) + math.abs(Z)
	local U: number = X / Sum
	local V: number = Z / Sum
	if Y < 0 then
		U, V = (1 - math.abs(V)) * SIGN(U), (1 - math.abs(U)) * SIGN(V)
	end
	return QUANTIZE((U + 1) * 0.5 * LEVELS), QUANTIZE((V + 1) * 0.5 * LEVELS)
end

-- Decodes two integers from encodeDirection into a unit vector.
function SnapshotCodec.decodeDirection(A: number, B: number): vector
	const U: number = A / LEVELS * 2 - 1
	const V: number = B / LEVELS * 2 - 1
	const Y: number = 1 - math.abs(U) - math.abs(V)
	if Y < 0 then
		return vector.normalize(vector.create((1 - math.abs(V)) * SIGN(U), Y, (1 - math.abs(U)) * SIGN(V)))
	end
	return vector.normalize(vector.create(U, Y, V))
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type SnapshotCodec = typeof(setmetatable({} :: {
	Origin	: vector,
	Scale	: number,
	Step	: number,
}, SnapshotCodec))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return SnapshotCodec
