--!strict
-- One 32-stud chunk of 4,096 blades for 120 frames: 60 with a player walking through it (springs awake), then 60 after it leaves (springs settling).
-- The upload goes to a stand-in mesh, so this is the Lua side only.
-- lms score bench.luau --per 120

local GrassChunk = require("./GrassChunk")

local fake = {}
local next = 0
function fake.AddVertex(_, _p: vector): number
	next += 1
	return next
end
function fake.AddTriangle(_, _a: number, _b: number, _c: number): number
	return 0
end
function fake.BatchSetValues(_, _ids: { number }, _values: { vector }) end

local chunk = GrassChunk.new(fake :: any, vector.create(0, 0, 0), 32, 4096, 1)
local pushers = { vector.zero }
local none: { vector } = {}
local dt = 1 / 60
for frame = 1, 120 do
	if frame <= 60 then
		pushers[1] = vector.create(frame * 0.5, 0, 16)
		chunk:update(frame * dt, dt, pushers, 1)
	else
		chunk:update(frame * dt, dt, none, 0)
	end
end