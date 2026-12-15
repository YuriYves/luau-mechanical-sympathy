---
id: influence-field
title: Influence field (sources splat, consumers read one cell)
summary: 'Inverts "every blade tests every player": sources write a fading push into a grid, consumers read one cell. Grass, foliage, water.'
tags: [spatial, field, grass, simulation]
module: InfluenceField.luau
test: test.luau
bench: bench.luau
see: [spatial.md, simulation.md, cpu.md]
---
# Influence field (sources splat, consumers read one cell)

A grid of cells over a rectangle of the ground. Each source (a player, a vehicle, an explosion) writes a push away from itself into the cells around it; each consumer (a grass blade, a particle, a bush) reads the cell it stands in. The cost becomes sources × cells per splat plus one read per consumer, instead of consumers × sources.

## When to use

- Many consumers and several sources: grass bending around players, foliage pushed by vehicles, ripples, footprints in snow, flow fields for crowds.
- Effects that should fade after the source leaves. The field decays by itself, so consumers need no memory of past pushes.
- Consumers that do not move. Their cell index is computed once at load, and the per-frame read is two array reads.

## When not to use

- Few consumers (dozens). Testing each against each source is simpler.
- The effect needs more precision than the cell size. A 1-stud cell is fine for grass; a hit test is not.
- A field covering a whole large map at fine resolution: 1-stud cells over 2,048 × 2,048 studs is 4 million cells. Keep one field per chunk near the players, or a field that covers the area around the local player only.

## How it works

- `splat(x, z, radius, power)` visits the cells whose centre is within the radius and writes a push pointing away from the source, falling linearly from `power` to 0 at the radius. A cell keeps the strongest push written to it (a maximum, not a sum), so overlapping sources do not add up into huge values, and a source standing still does not keep growing its own push.
- Cells that hold a push are kept in an active list (the same dense array plus slot index as [sparse-set](../sparse-set/SOLUTION.md)). `decay(factor, threshold)` multiplies only those cells and clears the ones that fall below the threshold. The threshold matters: values decaying forever end up subnormal, which is 20 to 25× slower on x86 ([cpu.md](../../references/cpu.md)).
- `cellAt(x, z)` returns the cell index, or 0 outside the field. `sample(x, z)` returns the push as two numbers. In a per-frame loop over thousands of consumers, compute each consumer's cell once and read `field.PushX[cell]` and `field.PushZ[cell]` directly; cell 0 is never written, so give outside consumers cell 0 and check for it, or keep them out of the list.

The push is a horizontal vector stored as two arrays. A consumer usually turns it into a target for a spring ([spring-bank](../spring-bank/SOLUTION.md)), so the bend follows the field smoothly and springs back as the field fades.

## Cost

From `lms`, the workload in `bench.luau`: 8,192 blades in a 128 × 128 stud area, a 1-stud field, 32 players splatting a 3-stud push every frame, decay, and every blade reading its cell.

| Version | Per frame |
| :-- | --: |
| This field | 0.46 ms |
| Every blade tests every player | 8.3 ms |

Measured in Studio on the same kind of scene ([spatial.md](../../references/spatial.md)): 0.55 against 1.36 ms with 4 players, and 0.61 against 9.5 ms with 32. The field's cost barely depends on the number of players; most of it is the blades' reads, which any design pays.

## Usage

```luau
local InfluenceField = require(path.to.InfluenceField)

local field = InfluenceField.new(chunkMinX, chunkMinZ, 1, 128, 128)

local bladeCell = table.create(#blades, 0)
for i, blade in blades do
	bladeCell[i] = field:cellAt(blade.X, blade.Z) -- once, blades do not move
end

RunService.Heartbeat:Connect(function()
	for _, root in playerRoots do
		local p = root.Position
		field:splat(p.X, p.Z, 3, 1)
	end
	field:decay(0.9, 0.01)

	local pushX, pushZ = field.PushX, field.PushZ
	for i, cell in bladeCell do
		targetX[i] = pushX[cell]
		targetZ[i] = pushZ[cell]
	end
end)
```

Read the player positions once per frame into locals or arrays; every `root.Position` is an engine call of about 100 ns.
