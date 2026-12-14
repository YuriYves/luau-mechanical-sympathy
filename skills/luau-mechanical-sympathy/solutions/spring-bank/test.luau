--!strict
-- The closed form against a very fine numerical integration, for bouncy,
-- critical, slow and undamped springs; two steps of a and b against one step of
-- a + b; and a huge step that must stay finite and settle.

local SpringBank = require("./SpringBank")

local function close(a: vector, b: vector, tolerance: number): boolean
	return vector.magnitude(a - b) <= tolerance
end

local cases = { { 2, 0.3 }, { 2, 1 }, { 2, 1 + 2e-5 }, { 1.5, 2.5 }, { 3, 0 } }

for _, case in cases do
	local frequency, damping = case[1], case[2]
	local start, target, velocity = vector.create(1, -2, 0.5), vector.create(0.2, 0, -1), vector.create(3, 0, -2)

	-- Reference: semi-implicit Euler with a tiny step.
	local omega = frequency * 2 * math.pi
	local x, v = start, velocity
	local h = 1 / 200000
	for _ = 1, 100000 do -- 0.5 seconds
		v += (-(x - target) * omega * omega - v * 2 * damping * omega) * h
		x += v * h
	end

	local bank = SpringBank.new(2, frequency, damping)
	local one = bank:add(start, target)
	local two = bank:add(start, target)
	bank.Velocity[one] = velocity
	bank.Velocity[two] = velocity

	-- Spring one: one step of 0.5 s. Spring two: uneven steps that add up to 0.5 s.
	local ee, ev, ve, vv = bank:coefficients(0.5)
	local offset = start - target
	local position = target + offset * ee + velocity * ev
	local speed = offset * ve + velocity * vv
	assert(close(position, x, 1e-3), "position matches the integration")
	assert(close(speed, v, 1e-2), "velocity matches the integration")

	bank:stepList(0.5, { one }, 1)
	for _, dt in { 0.1, 0.0166, 0.2, 0.1834, 0.0 } do
		bank:stepList(dt, { two }, 1)
	end
	assert(close(bank.Position[one], position, 1e-5), "stepList matches the coefficients")
	assert(close(bank.Position[one], bank.Position[two], 1e-5), "steps compose: a then b equals a + b")
	assert(close(bank.Velocity[one], bank.Velocity[two], 1e-4), "velocities compose")
end

-- A huge step on a stiff spring stays finite and lands near the target.
local bank = SpringBank.new(1, 20, 0.5)
bank:add(vector.create(100, 0, 0), vector.zero)
bank:step(5)
local p = bank.Position[1]
assert(p.X == p.X and math.abs(p.X) < 1e-6, "stable for any step")

-- step walks every spring.
local all = SpringBank.new(4, 1, 1)
for i = 1, 4 do
	all:add(vector.create(i, 0, 0), vector.zero)
end
all:step(0.25)
for i = 1, 4 do
	assert(math.abs(all.Position[i].X) < i, "every spring moved toward its target")
end
