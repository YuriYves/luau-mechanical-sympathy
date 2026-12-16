--[[
	title: Unit vector packed in two integers
	summary: A direction (a normal, an aim) in 4 bytes with an error under 0.004 degrees, by octahedral encoding.
	tags: network, encoding, quantization, numeric
	use: Directions sent over the network or stored by the thousand, next to other fields of a buffer.
	avoid: Vectors whose length matters; a yaw alone (one byte is enough); values read every frame on the same machine.
	cost: About 0.1 µs each way.
	notes: Both numbers are 0 .. 65535, so each goes in a `writeu16`. With one byte each (255 in place of 65535) the error is 0.9 degrees.
	see: encoding.md
	example:
		const U, V = PACK(Aim.Unit)
		buffer.writeu16(Data, 0, U)
		buffer.writeu16(Data, 2, V)
		const Direction = UNPACK(buffer.readu16(Data, 0), buffer.readu16(Data, 2))
]]

-- The sphere is projected on an octahedron and its lower half folded over the upper one.
const function PACK(D: vector): (number, number)
	const X, Z = D.X, D.Z
	const Inverse = 1 / (math.abs(X) + math.abs(D.Y) + math.abs(Z))
	local U, V = X * Inverse, Z * Inverse
	if D.Y < 0 then
		U, V = (1 - math.abs(V)) * (if X < 0 then -1 else 1), (1 - math.abs(U)) * (if Z < 0 then -1 else 1)
	end
	return (U * 32767.5 + 32768) // 1, (V * 32767.5 + 32768) // 1
end

const function UNPACK(A: number, B: number): vector
	const U, V = A / 32767.5 - 1, B / 32767.5 - 1
	const Y = 1 - math.abs(U) - math.abs(V)
	if Y >= 0 then return vector.normalize(vector.create(U, Y, V)) end
	return vector.normalize(vector.create((1 - math.abs(V)) * (if U < 0 then -1 else 1), Y, (1 - math.abs(U)) * (if V < 0 then -1 else 1)))
end
