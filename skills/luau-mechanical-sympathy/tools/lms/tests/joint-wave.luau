-- With the Roblox mock: a joint reproduces its part's placement, the wave writes the expected height, and a range leaves the others alone.
local function near(a: Vector3, b: Vector3): boolean
	return (a - b).Magnitude < 1e-4
end

local root = Instance.new("Part")
root.Anchored = true
root.CFrame = CFrame.new(10, 5, -3) * CFrame.Angles(0, 0.4, 0)

local motors, places = {}, {}
for i = 1, 12 do
	local part = Instance.new("Part")
	part.Anchored = true
	part.CFrame = CFrame.new(i * 2, 6, (i % 4) * 3) * CFrame.Angles(0.1 * i, 0.2, 0)
	local motor = JOIN(root, part)
	motors[i], places[i] = motor, motor.C0.Position
	assert(motor.Part0 == root and motor.Part1 == part and motor.Parent == part and part.Anchored == false)
	-- Part1 = Part0 * C0 * Transform * C1:Inverse()
	local placed = root.CFrame * motor.C0 * motor.C1:Inverse()
	assert(near(placed.Position, part.CFrame.Position) and near(placed.LookVector, part.CFrame.LookVector), "placement")
end

WAVE(motors, places, 1.25, 1, 12)
local k = 2 * math.pi / WAVELENGTH
for i = 1, 12 do
	local height = AMPLITUDE * (math.sin(places[i].X * k - 1.25 * SPEED * k) + 0.5 * math.sin(places[i].Z * k * 0.7 + 1.25 * SPEED * k * 1.3))
	assert(near(motors[i].Transform.Position, Vector3.new(0, height, 0)), "wave height")
end
local before = motors[1].Transform.Position
local inside = motors[5].Transform.Position
WAVE(motors, places, 3, 5, 8)
assert(near(motors[1].Transform.Position, before) and not near(motors[5].Transform.Position, inside), "range")
