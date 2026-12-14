---
id: sdf
title: Signed distance functions and batch push-out
summary: Distances and normals for spheres, capsules and boxes on vector, plus batch functions that push thousands of points out of a few shapes.
tags: [spatial, sdf, collision, grass, particles]
module: Sdf.luau
test: test.luau
bench: bench.luau
see: [spatial.md, numeric.md]
---
# Signed distance functions and batch push-out

A signed distance function returns how far a point is from a shape's surface, negative inside. With the distance and the outward normal, a point that is too close can be moved out exactly: `p + normal * (margin - distance)`. This module has the distance and normal of spheres, capsules (a segment with a radius, the usual stand-in for a character) and boxes, a smooth union, and two batch functions that push many points out of a few shapes in one call.

## When to use

- Many simple bodies colliding with a few known shapes: grass tips and bushes pushed by player capsules, particles bouncing off spheres, rope or cloth nodes kept outside a character.
- Soft influence by distance: a bend that fades over 2 studs is `math.clamp(1 - d / 2, 0, 1)`.
- Combining shapes: `math.min` is a union, `math.max(a, -b)` a subtraction, `smoothUnion` blends with a rounded joint.

## When not to use

- Many shapes. Each point tests every shape; with more than a handful, find the nearby shapes first with a grid ([spatial-grid](../spatial-grid/SOLUTION.md)).
- Physical parts that should collide with each other. That is the physics engine's job.
- Complex static geometry (a level). Bake a distance grid at load time and sample it, or use raycasts for the few queries that need it ([spatial.md](../../references/spatial.md)).

## How it works

- `sphere`, `capsule`, `box` and `orientedBox` return the distance. `orientedBox` takes the box's unit axes as vectors (a CFrame's `RightVector`, `UpVector`, `LookVector`, read once per frame), so it needs no CFrame math per point.
- `sphereNormal`, `capsuleNormal` and `boxNormal` return the outward unit normal. Inside a box, the normal points to the nearest face.
- `pushOutOfSpheres` and `pushOutOfCapsules` loop over the shapes and, for each, over the points, moving every point closer than `margin` out to exactly `margin`. Per capsule they precompute the segment and a bounding sphere, so most far points cost one dot product. They return how many points moved.
- The batch functions exist for speed. Functions loaded with `require` are never inlined, so calling `Sdf.capsule` per point pays a full call each time. Inside the module, the loop and the math are in one function, with no call per point. For other shapes or other responses (bending instead of moving), copy the formula into your own loop the same way.

`vector` holds 32-bit floats. Distances and positions are precise to about 1e-6 of their magnitude, which is far below anything visible, but exact comparisons on pushed points will see that rounding.

## Cost

From `lms`, `bench.luau`: 8,000 grass tips pushed out of 4 player capsules every frame.

| Version | Per frame |
| :-- | --: |
| `pushOutOfCapsules` | 0.69 ms |
| A loop calling `Sdf.capsule` and `Sdf.capsuleNormal` per point and capsule | 3.5 ms |

Measured in Studio per point, called directly ([spatial.md](../../references/spatial.md)): sphere 31 ns, capsule 59 ns, box 70 ns.

## Usage

```luau
local Sdf = require(path.to.Sdf)

local starts, ends, radii = {}, {}, {}

RunService.Heartbeat:Connect(function()
	for k, root in playerRoots do
		local p = root.Position
		starts[k] = p - Vector3.new(0, 2.5, 0)
		ends[k] = p + Vector3.new(0, 2.5, 0)
		radii[k] = 1
	end
	Sdf.pushOutOfCapsules(tips, tipCount, starts, ends, radii, 0.2)
end)
```

The arrays of shapes must have no holes and the same length; when a player leaves, rebuild them or swap the last entry into its place.
