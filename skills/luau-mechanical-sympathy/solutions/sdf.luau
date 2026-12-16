--[[
	title: Signed distance functions and batch push-out
	summary: Distances to spheres, capsules and boxes on vector, and one loop that pushes thousands of points out of a capsule.
	tags: spatial, sdf, collision, grass, particles
	use: Many simple bodies against a few known shapes: grass tips pushed by characters, particles, rope nodes; effects that fade with the distance (`math.clamp(1 - Distance / 2, 0, 1)`).
	avoid: Many shapes (find the near ones first with spatial-grid); parts that collide with each other (physics); complex static geometry (raycasts, or a distance grid baked at load).
	cost: 8,000 grass tips pushed out of 4 characters: 0.60 ms per frame, against 3.5 ms for a loop that calls a distance and a normal function per point. Called alone, a sphere costs 31 ns, a capsule 59 ns and a box 70 ns (Studio).
	notes: The distance is negative inside. The normal of a sphere or capsule is `vector.normalize(P - CLOSEST(P, A, B))`, and a sphere is a capsule with `A == B`. For a rotated box, pass `P` in its axes: `vector.create(vector.dot(D, Right), vector.dot(D, Up), vector.dot(D, Look))` with `D = P - Center`. A union is `math.min`, a subtraction `math.max(A, -B)`. For another response than moving the point, change the body of the loop instead of calling a function per point.
	see: spatial.md, numeric.md
	example:
		for _, Root in PlayerRoots do
			const P, HALF = Root.Position, vector.create(0, 2.5, 0)
			PUSH_OUT(Tips, P - HALF, P + HALF, 1.2) -- a radius of 1 and a margin of 0.2
		end
]]

-- The point of the segment A .. B closest to P. A capsule's distance is vector.magnitude(P - CLOSEST(P, A, B)) - Radius.
const function CLOSEST(P: vector, A: vector, B: vector): vector
	const AB = B - A
	return A + AB * math.clamp(vector.dot(P - A, AB) / math.max(vector.dot(AB, AB), 1e-12), 0, 1)
end

const function BOX(P: vector, Center: vector, HalfSize: vector): number
	const Q = vector.abs(P - Center) - HalfSize
	return vector.magnitude(vector.max(Q, vector.zero)) + math.min(math.max(Q.X, Q.Y, Q.Z), 0)
end

-- math.min with a rounded joint of width K.
const function SMOOTH_UNION(A: number, B: number, K: number): number
	const H = math.max(K - math.abs(A - B), 0) / K
	return math.min(A, B) - H * H * K * 0.25
end

-- Moves every point closer than Reach to the segment A .. B out to Reach.
const function PUSH_OUT(Points: { vector }, A: vector, B: vector, Reach: number): ()
	const AB, Middle = B - A, (A + B) * 0.5
	const Length = vector.dot(AB, AB)
	const Inverse, Squared = 1 / math.max(Length, 1e-12), Reach * Reach
	const Bound = (math.sqrt(Length) * 0.5 + Reach) ^ 2
	for i, P in Points do
		-- A sphere around the capsule rejects the far points with one dot product.
		const M = P - Middle
		if vector.dot(M, M) < Bound then
			const Closest = A + AB * math.clamp(vector.dot(P - A, AB) * Inverse, 0, 1)
			const D = P - Closest
			const Near = vector.dot(D, D)
			if Near < Squared and Near > 0 then Points[i] = Closest + D * (Reach / math.sqrt(Near)) end
		end
	end
end
