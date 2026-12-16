-- With a stand-in mesh: a pusher bends the near blades away and wakes the chunk, and after it leaves every blade springs back and the chunk sleeps.
local vertices: { vector } = {}
local triangles = 0
local mesh = {}
function mesh.AddVertex(_, p: vector): number
	vertices[#vertices + 1] = p
	return #vertices
end
function mesh.AddTriangle(_, a: number, b: number, c: number)
	assert(vertices[a] and vertices[b] and vertices[c], "triangle uses existing vertices")
	triangles += 1
end
function mesh.BatchSetValues(_, ids: { number }, values: { vector })
	assert(#ids == #values, "both arrays have the same length")
	for i, id in ids do
		vertices[id] = values[i]
	end
end

local N, dt, time = 400, 1 / 60, 0
local chunk = PLANT(mesh :: any, vector.create(100, 10, -40), 16, N)
assert(#vertices == 3 * N and triangles == 2 * N, "three vertices and two faces per blade")
local function run(frames: number, pushers: { vector })
	for _ = 1, frames do
		time += dt
		UPDATE(chunk, time, dt, pushers, #pushers)
	end
end
local function largest(values: { vector }): number
	local worst = 0
	for _, value in values do
		worst = math.max(worst, vector.magnitude(value))
	end
	return worst
end

run(30, {})
assert(not chunk.Awake and largest(chunk.Bend) == 0, "wind alone does not wake the chunk")
local sideways = 0
for i, rest in chunk.Rest do
	local d = chunk.Tips[i] - rest
	sideways = math.max(sideways, vector.magnitude(vector.create(d.X, 0, d.Z)))
	assert(d.Y <= 0, "a swaying tip never rises")
end
assert(sideways > 0.05 and sideways <= 0.25 + 1e-5, "wind sway")

run(10, { vector.zero })
assert(not chunk.Awake, "far pushers are ignored")

local pusher = vector.create(108, 10, -32)
run(30, { pusher })
assert(chunk.Awake, "a pusher wakes the chunk")
local bent, away = 0, 0
for i, rest in chunk.Rest do
	local outward = vector.create(rest.X - pusher.X, 0, rest.Z - pusher.Z)
	local distance = vector.magnitude(outward)
	if distance > 0.5 and distance < 1.5 then
		bent += 1
		away += if vector.dot(chunk.Bend[i], outward) > 0.05 * distance then 1 else 0
	end
end
assert(bent > 0 and away / bent > 0.9, "near blades bend away")
assert(vertices[chunk.Ids[1]] == chunk.Tips[1], "the mesh holds the tips")

run(600, {})
assert(not chunk.Awake and largest(chunk.Bend) == 0, "the chunk is back at rest and asleep")
