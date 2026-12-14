--!strict
-- Distances at known points, normals against finite differences, smooth union
-- bounds, and the batch push-outs leaving every point at least Margin away.

local Sdf = require("./Sdf")

local function near(a: number, b: number, tolerance: number?): boolean
	return math.abs(a - b) <= (tolerance or 1e-6)
end

local v = vector.create

-- Known distances.
assert(near(Sdf.sphere(v(3, 4, 0), vector.zero, 2), 3))
assert(near(Sdf.sphere(vector.zero, vector.zero, 2), -2))
assert(near(Sdf.capsule(v(0, 5, 3), v(0, 0, 0), v(0, 10, 0), 1), 2))
assert(near(Sdf.capsule(v(0, 14, 0), v(0, 0, 0), v(0, 10, 0), 1), 3), "past the end cap")
assert(near(Sdf.capsule(v(0, 0, 0), v(0, 0, 0), v(0, 0, 0), 1), -1), "a zero-length capsule is a sphere")
assert(near(Sdf.box(v(3, 0, 0), vector.zero, v(1, 2, 3)), 2), "face")
assert(near(Sdf.box(v(2, 3, 0), vector.zero, v(1, 2, 3)), math.sqrt(2)), "edge")
assert(near(Sdf.box(v(0.5, 0, 0), vector.zero, v(1, 2, 3)), -0.5), "inside")

-- An oriented box rotated 90 degrees about Y equals the axis-aligned box with X and Z swapped.
local right, up, look = v(0, 0, -1), v(0, 1, 0), v(1, 0, 0)
for _, p in { v(3, 1, 0.5), v(-0.2, 0.1, 0.3), v(5, -4, 2) } do
	local swapped = v(-p.Z, p.Y, p.X)
	assert(near(Sdf.orientedBox(p, vector.zero, right, up, look, v(1, 2, 3)), Sdf.box(swapped, vector.zero, v(1, 2, 3))))
end

-- Normals agree with the gradient by central differences. vector components are
-- 32-bit floats, so the step and the tolerance are coarse.
local function gradient(f: (vector) -> number, p: vector): vector
	local h = 1e-3
	return v(
		(f(p + v(h, 0, 0)) - f(p - v(h, 0, 0))) / (2 * h),
		(f(p + v(0, h, 0)) - f(p - v(0, h, 0))) / (2 * h),
		(f(p + v(0, 0, h)) - f(p - v(0, 0, h))) / (2 * h)
	)
end
local seed = 3
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648 * 8 - 4
end
local a, b, half = v(-1, 0, 0.5), v(2, 1, -0.5), v(1, 1.5, 0.75)
for _ = 1, 200 do
	local p = v(random(), random(), random())
	local g = gradient(function(q) return Sdf.sphere(q, a, 1) end, p)
	assert(vector.magnitude(g - Sdf.sphereNormal(p, a)) < 1e-2, "sphere normal")
	g = gradient(function(q) return Sdf.capsule(q, a, b, 0.5) end, p)
	assert(vector.magnitude(g - Sdf.capsuleNormal(p, a, b)) < 1e-2, "capsule normal")
	local q = vector.abs(p) - half
	local inside = math.max(q.X, q.Y, q.Z) < 0
	local sorted = { q.X, q.Y, q.Z }
	table.sort(sorted)
	if not inside or sorted[3] - sorted[2] > 1e-2 then -- skip points where two faces tie
		g = gradient(function(r) return Sdf.box(r, vector.zero, half) end, p)
		assert(vector.magnitude(g - Sdf.boxNormal(p, vector.zero, half)) < 1e-2, "box normal")
	end
end

-- Smooth union: never above the plain union, equal to it when far apart.
for _ = 1, 200 do
	local d1, d2, k = random(), random(), math.abs(random()) + 0.1
	local s = Sdf.smoothUnion(d1, d2, k)
	assert(s <= math.min(d1, d2) + 1e-12)
	if math.abs(d1 - d2) >= k then
		assert(s == math.min(d1, d2))
	end
end

-- Batch push-outs: afterwards no point is closer than the margin.
local points = table.create(500, vector.zero)
for i = 1, 500 do
	points[i] = v(random(), random() * 0.5, random())
end
local starts, ends, radii = { v(-2, 0, -2), v(2, 0, 1) }, { v(-1, 0, 2), v(2, 2, 1) }, { 0.6, 0.4 }
local moved = Sdf.pushOutOfCapsules(points, 500, starts, ends, radii, 0.25)
assert(moved > 0, "some points were inside")
for _, p in points do
	for k = 1, 2 do
		assert(Sdf.capsule(p, starts[k], ends[k], radii[k]) >= 0.25 - 1e-5, "pushed out of the capsules")
	end
end
local centers, sphereRadii = { v(0, 0, 0), v(-3, 0, 3) }, { 1, 0.5 }
moved = Sdf.pushOutOfSpheres(points, 500, centers, sphereRadii, 0.1)
for _, p in points do
	for k = 1, 2 do
		assert(Sdf.sphere(p, centers[k], sphereRadii[k]) >= 0.1 - 1e-5, "pushed out of the spheres")
	end
end
