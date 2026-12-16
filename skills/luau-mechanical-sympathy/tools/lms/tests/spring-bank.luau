-- The closed form against a very fine numerical integration for bouncy, critical, slow and undamped springs; uneven steps against one step of their sum; and a huge step that must stay finite and settle.
local function close(a: vector, b: vector, tolerance: number): boolean
	return vector.magnitude(a - b) <= tolerance
end

for _, case in { { 2, 0.3 }, { 2, 1 }, { 2, 1 + 2e-5 }, { 1.5, 2.5 }, { 3, 0 } } do
	local omega, damping = case[1] * 2 * math.pi, case[2]
	local start, target, velocity = vector.create(1, -2, 0.5), vector.create(0.2, 0, -1), vector.create(3, 0, -2)

	-- Reference: semi-implicit Euler with a tiny step.
	local x, v = start, velocity
	local h = 1 / 200000
	for _ = 1, 100000 do
		v += (-(x - target) * omega * omega - v * 2 * damping * omega) * h
		x += v * h
	end

	local one, oneSpeed = { start }, { velocity }
	STEP(one, oneSpeed, { target }, COEFFICIENTS(omega, damping, 0.5))
	assert(close(one[1], x, 1e-3), "position matches the integration")
	assert(close(oneSpeed[1], v, 1e-2), "velocity matches the integration")

	local two, twoSpeed = { start }, { velocity }
	for _, dt in { 0.1, 0.0166, 0.2, 0.1834, 0 } do
		STEP(two, twoSpeed, { target }, COEFFICIENTS(omega, damping, dt))
	end
	assert(close(one[1], two[1], 1e-5) and close(oneSpeed[1], twoSpeed[1], 1e-4), "steps compose")
end

local far, speed = { vector.create(100, 0, 0) }, { vector.zero }
STEP(far, speed, { vector.zero }, COEFFICIENTS(20 * 2 * math.pi, 0.5, 5))
assert(math.abs(far[1].X) < 1e-6, "stable for any step")
