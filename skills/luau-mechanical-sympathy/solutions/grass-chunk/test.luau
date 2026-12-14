--!strict
-- With a stand-in mesh: the geometry is built, a still chunk stays at rest and asleep, a pusher bends the nearby blades away from itself and wakes the chunk, and after it leaves every blade springs back and the chunk sleeps.

local GrassChunk = require("./GrassChunk")

local vertices: { vector } = {}
local triangles = 0
local fake = {}
function fake.AddVertex(_, p: vector): number
	vertices[#vertices + 1] = p
	return #vertices
end
function fake.AddTriangle(_, a: number, b: number, c: number): number
	assert(vertices[a] and vertices[b] and vertices[c], "triangle uses existing vertices")
	triangles += 1
	return triangles
end
function fake.BatchSetValues(_, ids: { number }, values: { vector })
	assert(#ids == #values, "BatchSetValues: ids and values arrays must be the same length")
	for i, id in ids do
		vertices[id] = values[i]
	end
end

local N = 400
local chunk = GrassChunk.new(fake :: any, vector.create(100, 10, -40), 16, N, 7)
assert(#vertices == 3 * N and triangles == 2 * N, "three vertices and two faces per blade")
chunk.WindAmplitude = 0

local function maxOffset(): number
	local worst = 0
	for i, rest in chunk.Rest do
		worst = math.max(worst, vector.magnitude(chunk.Tips[i] - rest))
	end
	return worst
end

local none: { vector } = {}
local dt = 1 / 60
local time = 0
for _ = 1, 30 do
	time += dt
	chunk:update(time, dt, none, 0)
end
assert(not chunk.Awake and maxOffset() < 1e-6, "a still chunk stays at rest and asleep")

-- A pusher stands in the middle of the chunk for half a second.
local pusher = vector.create(108, 10, -32)
for _ = 1, 30 do
	time += dt
	chunk:update(time, dt, { pusher }, 1)
end
assert(chunk.Awake, "a pusher wakes the chunk")
local bent, away = 0, 0
for i, rest in chunk.Rest do
	local outward = vector.create(rest.X - pusher.X, 0, rest.Z - pusher.Z)
	local distance = vector.magnitude(outward)
	if distance > 0.5 and distance < 1.5 then
		bent += 1
		if vector.dot(chunk.Tips[i] - rest, outward) > 0.05 * distance then
			away += 1
		end
	end
end
assert(bent > 0 and away / bent > 0.9, "blades near the pusher bend away from it")
assert(vertices[3] == chunk.Tips[1], "the mesh holds the uploaded tips")

-- The pusher leaves; within ten seconds everything is back and asleep.
for _ = 1, 600 do
	time += dt
	chunk:update(time, dt, none, 0)
end
assert(not chunk.Awake, "the chunk falls asleep again")
assert(maxOffset() < 1e-6, "every blade is back at rest")

-- A pusher far away does not wake the chunk.
for _ = 1, 10 do
	time += dt
	chunk:update(time, dt, { vector.create(0, 0, 0) }, 1)
end
assert(not chunk.Awake, "far pushers are ignored")

-- Wind moves the tips sideways only (and slightly down), without waking the chunk.
chunk.WindAmplitude = 0.25
chunk:update(time + 0.3, dt, none, 0)
local sideways = 0
for i, rest in chunk.Rest do
	local d = chunk.Tips[i] - rest
	sideways = math.max(sideways, vector.magnitude(vector.create(d.X, 0, d.Z)))
	assert(d.Y <= 0, "a swaying tip never rises")
end
assert(not chunk.Awake and sideways > 0.05 and sideways <= 0.25 + 1e-6, "wind sway")