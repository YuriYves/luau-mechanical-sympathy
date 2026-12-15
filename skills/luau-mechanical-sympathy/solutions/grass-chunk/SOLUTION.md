---
id: grass-chunk
title: Interactive grass chunk (wind, push, spring back)
summary: "A full example built from three solutions: one EditableMesh of blades that sway in the wind, bend away from players and spring back, sleeping when nobody is near."
tags: [grass, foliage, editablemesh, simulation, example]
module: GrassChunk.luau
test: test.luau
bench: bench.luau
requires: [influence-field, spring-bank, mesh-batch]
see: [simulation.md, spatial.md, time.md, roblox.md]
---
# Interactive grass chunk (wind, push, spring back)

One square chunk of grass in one `EditableMesh`. Each blade is a triangle with its two base vertices fixed and its tip moving. The tip sways in a wind that has no state (a sine of time and position), bends away from anything that pushes it (player roots), and springs back after the pusher leaves. It is the three pieces below put together, and the place to start for grass, reeds, flowers or any field of small things that react to players.

- [influence-field](../influence-field/SOLUTION.md): players write a fading push into a grid once per frame, and each blade reads one cell. No blade ever looks at a player.
- [spring-bank](../spring-bank/SOLUTION.md): the bend of every blade is a damped spring toward that push, solved in closed form, so it stays stable at any frame time.
- [mesh-batch](../mesh-batch/SOLUTION.md): all tips go to the mesh in one `BatchSetValues` call.

## When to use

- Grass or foliage that must react to players, over an area split into chunks of a few thousand blades.
- As a template for other "many small things react to a few sources" effects: replace the blade with what you need and keep the structure.

## When not to use

- Grass that only sways. Do it without Lua: a texture or a skinned mesh animation costs nothing per frame here.
- Very large areas updated as one chunk. Split them, update far chunks less often with [time-slicer](../time-slicer/SOLUTION.md), and do not update chunks the camera cannot see.
- Blades that must collide with physics. This is visual only; the server never runs it.

## How it works

`GrassChunk.new(mesh, origin, size, count, seed)` scatters `count` blades over the square, adds three vertices and two triangles (front and back) per blade, and records for each blade its rest tip, its field cell and a wind phase from its position. All per-blade data is in parallel arrays.

`update(time, dt, pushers, count)` runs once per frame on the client:

1. Pushers inside the chunk (plus the push radius) splat into the field, which then decays. Pushers outside are skipped, so pass the same list to every chunk.
2. If a pusher has touched the chunk, it is awake. The spring targets are copied from the field cells, the springs step, and each tip becomes rest + spring bend + wind. While nobody pushes, the targets stay zero and are not rewritten.
3. Once the field is empty and every spring is back near rest, the chunk sleeps: the springs are zeroed and the next frames compute only the wind.
4. The tips are uploaded with `flushAll`.

The tip is lowered by the square of its offset (`offset² / (2 · height)`) so a bent blade keeps roughly its length without a square root.

Settings are plain fields: `WindDirection`, `WindAmplitude`, `WindSpeed`, `PushRadius`, `PushPower`. The spring frequency, damping and the field decay are constants at the top of the module.

## Cost

Measured in Studio (Pentium G3250) with a real `EditableMesh`, one chunk of 4,096 blades:

| Per frame | Time | Per blade |
| :-- | --: | --: |
| Quiet (wind only) | 0.44 ms | 107 ns |
| Awake (a player walking through) | 0.82 ms | 200 ns |

About 0.15 ms of each is the upload (36 ns per vertex, from mesh-batch). `lms` gives 0.27 and 0.65 ms for the Lua side with a stand-in mesh; adding the upload, it lands within 5% of both. On this machine, a budget of 2 ms per frame for grass is about 18,000 quiet blades or 10,000 awake ones. Native code (`--!native`) would lower these numbers in a live game; they were not measured with it.

Two changes found while measuring: skipping the target copy when the field is empty and looking for the largest motion only when nobody pushes cut the awake frame by 20% (0.81 to 0.65 ms in `lms`).

## Usage

Put `GrassChunk`, `InfluenceField`, `SpringBank` and `MeshBatch` in the same folder, since each requires the others as siblings (`require("./SpringBank")`; in Studio, change these to `require(script.Parent.SpringBank)`). Get them with `lms solutions get ID --code`.

```luau
local AssetService = game:GetService("AssetService")
local Players = game:GetService("Players")
local RunService = game:GetService("RunService")

local chunks = {}
for cx = 0, 3 do
	for cz = 0, 3 do
		local mesh = AssetService:CreateEditableMesh()
		local origin = Vector3.new(cx * 32, 0, cz * 32)
		chunks[#chunks + 1] = GrassChunk.new(mesh, origin, 32, 4096, cx * 7 + cz)
		local part = AssetService:CreateMeshPartAsync(Content.fromObject(mesh))
		part.Anchored = true
		part.CanCollide = false
		part.Parent = workspace
	end
end

local pushers = {}
RunService.RenderStepped:Connect(function(dt)
	local count = 0
	for _, player in Players:GetPlayers() do
		local root = player.Character and player.Character:FindFirstChild("HumanoidRootPart")
		if root then
			count += 1
			pushers[count] = root.Position
		end
	end
	local now = os.clock()
	for _, chunk in chunks do
		chunk:update(now, dt, pushers, count)
	end
end)
```

Vertex positions are in the MeshPart's local space, so check where the part ends up in your place and pass an `origin` that matches; the placement was not tested here, only the update. Sixteen chunks of 4,096 blades updated every frame cost about 7 ms quiet on the machine above, which is too much: update the chunks near the camera every frame and the rest every few frames with their real elapsed time.
