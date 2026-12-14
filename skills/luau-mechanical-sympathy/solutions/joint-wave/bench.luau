--!strict
-- A 32 x 32 sea of parts (1,024) moved by the wave every frame, with the Roblox
-- mock (Transform writes priced from Studio). lms score bench.luau --per 30

local JointWave = require("./JointWave")

local root = Instance.new("Part")
root.Anchored = true
local parts = table.create(1024)
for x = 1, 32 do
	for z = 1, 32 do
		local part = Instance.new("Part")
		part.CFrame = CFrame.new(x * 4, 0, z * 4)
		parts[#parts + 1] = part
	end
end

local wave = JointWave.new(root, parts)
local times = table.create(30, 0)
for frame = 1, 30 do
	times[frame] = frame / 60
end
for frame = 1, 30 do
	wave:update(times[frame])
end
