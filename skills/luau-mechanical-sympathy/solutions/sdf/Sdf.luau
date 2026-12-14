--!strict
--!optimize 2

--[[
	Sdf
	Signed distance functions for spheres, capsules and boxes on the vector
	type, their normals, smooth union, and batch functions that push many
	points (grass tips, particles, rope nodes) out of a few shapes.
	lms solutions get sdf
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const Sdf = {}

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function SPHERE(P: vector, Center: vector, Radius: number): number
	return vector.magnitude(P - Center) - Radius
end

const function CLOSEST_ON_SEGMENT(P: vector, A: vector, B: vector): vector
	const AB: vector = B - A
	const Length: number = vector.dot(AB, AB)
	const T: number = if Length > 0 then math.clamp(vector.dot(P - A, AB) / Length, 0, 1) else 0
	return A + AB * T
end

const function BOX(P: vector, Center: vector, HalfSize: vector): number
	const Q: vector = vector.abs(P - Center) - HalfSize
	return vector.magnitude(vector.max(Q, vector.zero)) + math.min(math.max(Q.X, Q.Y, Q.Z), 0)
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Distance from P to a sphere's surface, negative inside.
function Sdf.sphere(P: vector, Center: vector, Radius: number): number
	return SPHERE(P, Center, Radius)
end

-- Distance from P to a capsule (the segment A..B with a radius), negative inside.
function Sdf.capsule(P: vector, A: vector, B: vector, Radius: number): number
	return vector.magnitude(P - CLOSEST_ON_SEGMENT(P, A, B)) - Radius
end

-- Distance from P to an axis-aligned box, negative inside.
function Sdf.box(P: vector, Center: vector, HalfSize: vector): number
	return BOX(P, Center, HalfSize)
end

-- Distance from P to a rotated box given by its centre and unit axes (a CFrame's RightVector, UpVector, LookVector).
function Sdf.orientedBox(P: vector, Center: vector, Right: vector, Up: vector, Look: vector, HalfSize: vector): number
	const D: vector = P - Center
	return BOX(vector.create(vector.dot(D, Right), vector.dot(D, Up), vector.dot(D, Look)), vector.zero, HalfSize)
end

-- Union of two distances with a rounded joint of width K (K > 0); equals math.min when they differ by K or more.
function Sdf.smoothUnion(A: number, B: number, K: number): number
	const H: number = math.max(K - math.abs(A - B), 0) / K
	return math.min(A, B) - H * H * K * 0.25
end

-- Outward unit normal of a sphere at P.
function Sdf.sphereNormal(P: vector, Center: vector): vector
	const D: vector = P - Center
	return if vector.magnitude(D) > 0 then vector.normalize(D) else vector.create(0, 1, 0)
end

-- Outward unit normal of a capsule at P.
function Sdf.capsuleNormal(P: vector, A: vector, B: vector): vector
	const D: vector = P - CLOSEST_ON_SEGMENT(P, A, B)
	return if vector.magnitude(D) > 0 then vector.normalize(D) else vector.create(0, 1, 0)
end

-- Outward unit normal of an axis-aligned box at P: toward the nearest face inside, along the gradient outside.
function Sdf.boxNormal(P: vector, Center: vector, HalfSize: vector): vector
	const D: vector = P - Center
	const Q: vector = vector.abs(D) - HalfSize
	if Q.X > 0 or Q.Y > 0 or Q.Z > 0 then
		return vector.normalize(vector.max(Q, vector.zero) * vector.sign(D))
	end
	if Q.X >= Q.Y and Q.X >= Q.Z then
		return vector.create(if D.X < 0 then -1 else 1, 0, 0)
	elseif Q.Y >= Q.Z then
		return vector.create(0, if D.Y < 0 then -1 else 1, 0)
	end
	return vector.create(0, 0, if D.Z < 0 then -1 else 1)
end

-- Moves every point of Points[1 .. Count] that is closer than Margin to a sphere out to
-- distance Margin. Returns how many points moved.
function Sdf.pushOutOfSpheres(Points: array<vector>, Count: size_t, Centers: array<vector>, Radii: array<number>, Margin: number): size_t
	local Moved: size_t = 0
	for Shape, Center in Centers do
		const Reach: number = Radii[Shape] + Margin
		const ReachSquared: number = Reach * Reach
		for Index = 1, Count do
			const D: vector = Points[Index] - Center
			const Squared: number = vector.dot(D, D)
			if Squared < ReachSquared and Squared > 0 then
				Points[Index] = Center + D * (Reach / math.sqrt(Squared))
				Moved += 1
			end
		end
	end
	return Moved
end

-- Moves every point of Points[1 .. Count] that is closer than Margin to a capsule (segment
-- Starts[k]..Ends[k] with radius Radii[k]) out to distance Margin. Returns how many points moved.
function Sdf.pushOutOfCapsules(Points: array<vector>, Count: size_t, Starts: array<vector>, Ends: array<vector>, Radii: array<number>, Margin: number): size_t
	local Moved: size_t = 0
	for Shape, A in Starts do
		const AB: vector = Ends[Shape] - A
		const Length: number = vector.dot(AB, AB)
		const InverseLength: number = if Length > 0 then 1 / Length else 0
		const Reach: number = Radii[Shape] + Margin
		const ReachSquared: number = Reach * Reach
		-- A sphere around the whole capsule rejects far points with one dot product.
		const Middle: vector = A + AB * 0.5
		const Bound: number = math.sqrt(Length) * 0.5 + Reach
		const BoundSquared: number = Bound * Bound
		for Index = 1, Count do
			const P: vector = Points[Index]
			const M: vector = P - Middle
			if vector.dot(M, M) < BoundSquared then
				const T: number = math.clamp(vector.dot(P - A, AB) * InverseLength, 0, 1)
				const Closest: vector = A + AB * T
				const D: vector = P - Closest
				const Squared: number = vector.dot(D, D)
				if Squared < ReachSquared and Squared > 0 then
					Points[Index] = Closest + D * (Reach / math.sqrt(Squared))
					Moved += 1
				end
			end
		end
	end
	return Moved
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return Sdf
