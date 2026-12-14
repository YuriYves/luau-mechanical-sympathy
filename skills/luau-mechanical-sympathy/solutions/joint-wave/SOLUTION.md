---
id: joint-wave
title: Moving many parts through Motor6D.Transform
summary: A sea of parts (or any parts that follow a formula) jointed once to an anchored root; each frame only the joints' Transform is written, and the engine applies them in one batch.
tags: [roblox, parts, animation, joints, transform]
module: JointWave.luau
test: test.luau
bench: bench.luau
see: [roblox.md, simulation.md, time.md]
---
# Moving many parts through Motor6D.Transform

Each part is attached once to an anchored root part with a `Motor6D`. From then on, moving a part means writing its joint's `Transform`, not its `CFrame`. Writing `Transform` moves nothing at that moment: the engine applies all transforms later in the frame, as one batch, in a parallel job before physics. The API reference calls this "much more efficient than many immediate updates".

## When to use

- Many parts whose motion is a formula, not physics: a sea or field of parts on a wave, swaying lamps, bobbing platforms, spinning decorations, a crowd of props reacting to music.
- Hundreds to a few thousand parts. For tens of thousands of moving pieces, a mesh is cheaper: write the vertices of an `EditableMesh` ([mesh-batch](../mesh-batch/SOLUTION.md)) or bones of a skinned mesh.

## When not to use

- Parts that must move independently in physics (falling, colliding as separate bodies). Jointed to an anchored root, the parts become one anchored assembly. Use `workspace:BulkMoveTo` for parts that must stay separate ([roblox.md](../../references/roblox.md)).
- Joints an `Animator` is playing animations on. It overwrites `Transform` every frame.
- A handful of parts, or parts that move once in a while. A `CFrame` write is simpler.

## How it works

- `JointWave.new(root, parts)` creates one `Motor6D` per part, with `Part0 = root` and `Part1 = part`, and unanchors the parts; the root must be anchored. The joint is set up so that with no transform each part stays exactly where it was: `C0` holds the part's position relative to the root and `C1` its rotation. A `Transform` of `CFrame.new(0, h, 0)` then lifts the part by `h` along the root's up axis, whatever the part's own rotation.
- `update(time, first, last)` writes the wave height for joints `first .. last`. The wave (two sines along X and Z) is a pure function of the part's position and the time, so a range can be updated on any frame and is exactly right when it is: combine it with [time-slicer](../time-slicer/SOLUTION.md) to update a quarter of the parts per frame. Change `Amplitude`, `Wavelength` (studs) and `Speed` (studs per second) on the object.
- `write(transforms)` writes one CFrame per joint, for any other formula.
- `destroy()` removes the joints and anchors the parts where they stand.

The joint algebra (`Part1 = Part0 * C0 * Transform * C1:Inverse()`) was checked with real CFrames in Studio: with no transform the error is under 1e-6 studs, and a lift moves the part along the root's up vector without rotating it.

## Cost

The Lua side of a write, measured in Studio on 64 detached joints with the CFrames built beforehand ([roblox.md](../../references/roblox.md)): `Motor6D.Transform` 196 ns, `part.CFrame` 209 ns, `BulkMoveTo` 147 ns per part. So the write itself is not where `Transform` wins. The gain is the engine's work after the write: a `CFrame` write on a part in the Workspace updates physics and the spatial index right away, while the transforms wait for the batch. That part was not measured here (it needs a running place); compare both in the MicroProfiler with the real part count.

From `lms`, `bench.luau`: a 32 × 32 sea (1,024 parts), the whole wave every frame, about 0.38 ms on the Lua side, mostly the writes and the `CFrame.new` per part. Updating a quarter per frame with a time slicer brings it under 0.1 ms.

## Usage

```luau
local JointWave = require(path.to.JointWave)

local wave = JointWave.new(workspace.Sea.Root, workspace.Sea.Tiles:GetChildren())
wave.Amplitude = 1.5

RunService.PreSimulation:Connect(function()
	wave:update(os.clock())
end)
```

From an Actor, compute the heights in parallel and write the transforms after `task.synchronize()`: `Transform` can be read in parallel but not written.
