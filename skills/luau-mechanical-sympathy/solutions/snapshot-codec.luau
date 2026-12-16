--[[
	title: Entity snapshots packed into a buffer
	summary: Id, position and yaw of many entities in 9 bytes each (u16 quantized positions, u8 yaw) for one remote call.
	tags: network, encoding, buffer, quantization
	use: A server sending the state of many entities (NPCs, projectiles, vehicles) several times per second to clients that interpolate; saving many positions compactly.
	avoid: A handful of entities, or state that rarely changes (send plain values); precision finer than `SIZE / 65535` (0.016 studs over 1,024); values read every frame on the same machine (keep arrays of vector).
	cost: 100 entities take 24 µs to encode and decode, about 0.12 µs each way per entity, and 900 bytes. Three quantized u16 cost 90 ns per position and three f32 59 ns (Studio), for half the bytes.
	notes: Positions live in a cube of SIZE studs from ORIGIN and are clamped to it. The yaw is within 0.7 degrees. Unreliable remotes drop payloads over 1,000 bytes: 100 entities make 900. Both sides need the same ORIGIN and SIZE; a new field is more bytes in STRIDE, written and read at the same offset. For a direction, see pack-direction.
	see: encoding.md, data.md
	example:
		for First = 1, #Ids, 100 do
			Remote:FireAllClients(ENCODE(Ids, Positions, Yaws, First, math.min(First + 99, #Ids)))
		end
		Remote.OnClientEvent:Connect(function(Data: buffer)
			for k = 1, DECODE(Data, OutIds, OutPositions, OutYaws) do interpolate(OutIds[k], OutPositions[k], OutYaws[k]) end
		end)
]]

const ORIGIN, SIZE = vector.create(-512, -64, -512), 1024
const STRIDE = 9 -- u16 id, u16 x, u16 y, u16 z, u8 yaw
const TOP, HALF = vector.one * 65535, vector.one * 0.5

-- Ids are 0 .. 65535 and Yaws radians.
const function ENCODE(Ids: { number }, Positions: { vector }, Yaws: { number }, First: number, Last: number): buffer
	const Data = buffer.create((Last - First + 1) * STRIDE)
	local Offset = 0
	for i = First, Last do
		-- Rounds and clamps the three axes with two builtins.
		const Q = vector.floor(vector.clamp((Positions[i] - ORIGIN) * (65535 / SIZE) + HALF, vector.zero, TOP))
		buffer.writeu16(Data, Offset, Ids[i])
		buffer.writeu16(Data, Offset + 2, Q.X)
		buffer.writeu16(Data, Offset + 4, Q.Y)
		buffer.writeu16(Data, Offset + 6, Q.Z)
		buffer.writeu8(Data, Offset + 8, (Yaws[i] * (128 / math.pi) + 0.5) // 1 % 256)
		Offset += STRIDE
	end
	return Data
end

-- Fills the arrays from 1 and returns how many entities there were.
const function DECODE(Data: buffer, Ids: { number }, Positions: { vector }, Yaws: { number }): number
	const Count = buffer.len(Data) // STRIDE
	local Offset = 0
	for i = 1, Count do
		Ids[i] = buffer.readu16(Data, Offset)
		Positions[i] = ORIGIN + vector.create(buffer.readu16(Data, Offset + 2), buffer.readu16(Data, Offset + 4), buffer.readu16(Data, Offset + 6)) * (SIZE / 65535)
		Yaws[i] = buffer.readu8(Data, Offset + 8) * (math.pi / 128)
		Offset += STRIDE
	end
	return Count
end
