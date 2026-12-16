-- Distances at known points, the normal from CLOSEST against finite differences, smooth union bounds, and PUSH_OUT leaving every point outside and the others alone.
local v = vector.create
local function near(a: number, b: number, tolerance: number?): boolean
	return math.abs(a - b) <= (tolerance or 1e-6)
end
local function capsule(p: vector, a: vector, b: vector, radius: number): number
	return vector.magnitude(p - CLOSEST(p, a, b)) - radius
end

assert(near(capsule(v(3, 4, 0), vector.zero, vector.zero, 2), 3), "a zero-length capsule is a sphere")
assert(near(capsule(v(0, 5, 3), v(0, 0, 0), v(0, 10, 0), 1), 2), "side")
assert(near(capsule(v(0, 14, 0), v(0, 0, 0), v(0, 10, 0), 1), 3), "past the end cap")
assert(near(BOX(v(3, 0, 0), vector.zero, v(1, 2, 3)), 2), "face")
assert(near(BOX(v(2, 3, 0), vector.zero, v(1, 2, 3)), math.sqrt(2)), "edge")
assert(near(BOX(v(0.5, 0, 0), vector.zero, v(1, 2, 3)), -0.5), "inside")

-- A box rotated 90 degrees about Y, by the note, equals the axis-aligned box with X and Z swapped.
local right, up, look = v(0, 0, -1), v(0, 1, 0), v(1, 0, 0)
for _, p in { v(3, 1, 0.5), v(-0.2, 0.1, 0.3), v(5, -4, 2) } do
	local inAxes = v(vector.dot(p, right), vector.dot(p, up), vector.dot(p, look))
	assert(near(BOX(inAxes, vector.zero, v(1, 2, 3)), BOX(p, vector.zero, v(3, 2, 1))), "rotated box")
end

local seed = 3
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648 * 8 - 4
end
-- vector components are 32-bit floats, so the step and the tolerance are coarse.
local a, b, h = v(-1, 0, 0.5), v(2, 1, -0.5), 1e-3
for _ = 1, 200 do
	local p = v(random(), random(), random())
	local function slope(axis: vector): number
		return (capsule(p + axis * h, a, b, 0.5) - capsule(p - axis * h, a, b, 0.5)) / (2 * h)
	end
	local gradient = v(slope(v(1, 0, 0)), slope(v(0, 1, 0)), slope(v(0, 0, 1)))
	assert(vector.magnitude(gradient - vector.normalize(p - CLOSEST(p, a, b))) < 1e-2, "capsule normal")

	local d1, d2, k = random(), random(), math.abs(random()) + 0.1
	local s = SMOOTH_UNION(d1, d2, k)
	assert(s <= math.min(d1, d2) + 1e-12, "never above the plain union")
	assert(math.abs(d1 - d2) < k or s == math.min(d1, d2), "the plain union when far apart")
end

for _, shape in { { v(-2, 0, -2), v(-1, 0, 2) }, { v(2, 0, 1), v(2, 2, 1) }, { v(0, 0, 0), v(0, 0, 0) } } do
	local points = table.create(500, vector.zero)
	for i = 1, 500 do
		points[i] = v(random(), random() * 0.5, random())
	end
	local before = table.clone(points)
	PUSH_OUT(points, shape[1], shape[2], 0.85)
	local moved = 0
	for i, p in points do
		assert(capsule(p, shape[1], shape[2], 0.85) >= -1e-5, "pushed out")
		if capsule(before[i], shape[1], shape[2], 0.85) > 1e-5 then
			assert(p == before[i], "points outside stay")
		else
			moved += 1
		end
	end
	assert(moved > 0, "some points were inside")
end
