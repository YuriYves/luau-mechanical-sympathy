-- Round trips of random directions, the axes and the folded lower half.
local seed = 99
local function random(): number
	seed = (seed * 1103515245 + 12345) % 2147483648
	return seed / 2147483648 - 0.5
end

local directions = {}
for _, axis in { vector.create(1, 0, 0), vector.create(0, 1, 0), vector.create(0, 0, 1) } do
	directions[#directions + 1] = axis
	directions[#directions + 1] = -axis
end
for _ = 1, 20000 do
	directions[#directions + 1] = vector.normalize(vector.create(random(), random(), random()))
end
local worst = 0
for _, d in directions do
	local a, b = PACK(d)
	assert(a >= 0 and a <= 65535 and b >= 0 and b <= 65535 and a % 1 == 0 and b % 1 == 0, "two u16")
	local back = UNPACK(a, b)
	assert(math.abs(vector.magnitude(back) - 1) < 1e-5, "unit length")
	-- The angle from the chord: acos of a 32-bit dot product cannot resolve angles this small.
	worst = math.max(worst, 2 * math.asin(vector.magnitude(back - d) / 2))
end
assert(math.deg(worst) < 0.004, "direction error " .. math.deg(worst))
