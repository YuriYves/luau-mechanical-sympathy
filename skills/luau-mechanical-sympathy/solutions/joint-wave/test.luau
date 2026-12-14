--!strict
-- With the Roblox mock: the joints reproduce each part's placement, the wave
-- writes the expected height, and a range update touches only that range.

local JointWave = require("./JointWave")

local function near(a: Vector3, b: Vector3): boolean
	return (a - b).Magnitude < 1e-4
end

local root = Instance.new("Part")
root.Anchored = true
root.CFrame = CFrame.new(10, 5, -3) * CFrame.Angles(0, 0.4, 0)

local parts = {}
for i = 1, 12 do
	local part = Instance.new("Part")
	part.Anchored = true
	part.CFrame = CFrame.new(i * 2, 6, (i % 4) * 3) * CFrame.Angles(0.1 * i, 0.2, 0)
	parts[i] = part
end

local wave = JointWave.new(root, parts)
assert(wave.Count == 12)

for i, part in parts do
	local motor = wave.Motors[i]
	assert(motor.Part0 == root and motor.Part1 == part and motor.Parent == part)
	assert(part.Anchored == false)
	-- Part1 = Part0 * C0 * Transform * C1:Inverse(); with no Transform it is where it was.
	local placed = root.CFrame * motor.C0 * motor.C1:Inverse()
	assert(near(placed.Position, part.CFrame.Position), "joint keeps the placement")
	assert(near(placed.LookVector, part.CFrame.LookVector), "joint keeps the rotation")
end

wave:update(1.25)
local k = 2 * math.pi / wave.Wavelength
for i = 1, 12 do
	local expected = wave.Amplitude * (math.sin(wave.BaseX[i] * k - 1.25 * wave.Speed * k)
		+ 0.5 * math.sin(wave.BaseZ[i] * k * 0.7 + 1.25 * wave.Speed * k * 1.3))
	assert(near(wave.Motors[i].Transform.Position, Vector3.new(0, expected, 0)), "wave height")
end

-- A range update leaves the other joints alone.
local before = wave.Motors[1].Transform.Position
wave:update(3, 5, 8)
assert(near(wave.Motors[1].Transform.Position, before), "outside the range")
assert(not near(wave.Motors[5].Transform.Position, Vector3.new(0, 0, 0)), "inside the range")

wave:destroy()
assert(wave.Count == 0 and parts[1].Anchored == true)
