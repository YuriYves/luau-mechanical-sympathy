---
id: spring-bank
title: Bank of springs solved in closed form
summary: Thousands of damped 3D springs sharing one frequency and damping; exact and stable for any frame time, at the cost of an Euler step.
tags: [numeric, spring, animation, simulation]
module: SpringBank.luau
test: test.luau
bench: bench.luau
see: [numeric.md, simulation.md]
---
# Bank of springs solved in closed form

A damped spring pulled toward a target has an exact solution: after a time `dt`, the offset from the target and the velocity are fixed linear combinations of the offset and velocity before. The four coefficients depend only on the frequency, the damping ratio and `dt`, so a bank of springs that share those computes them once per step, and each spring costs two vector multiply-adds per value.

## When to use

- Many things that should follow a target with a springy feel: grass blades bending away from players, foliage, hanging props, UI elements, camera offsets, secondary motion on many parts.
- Frame times that vary. The solution is exact for any `dt`, so a long frame cannot make the springs explode, and no clamping of `dt` is needed.
- 3D motion: positions and velocities are `vector` values, so three axes cost about as much as one.

## When not to use

- Every spring needs its own frequency or damping. The coefficients then cost an `exp` and a `cos` and `sin` per spring per frame; group springs by parameters into several banks, or quantize the parameters into a few groups.
- Springs coupled to each other (a rope, cloth, a chain of segments). Each spring here only sees its own target. Use Verlet with constraints ([numeric.md](../../references/numeric.md)).
- Forces other than the spring and damping (gravity, wind as a force). Fold a constant force into the target (the spring settles at `target + force / omega^2`), or integrate numerically.

## How it works

For a spring with angular frequency `omega` and damping ratio `zeta`, the offset `e = position - target` and velocity `v` after `dt` are:

```
e' = Ee * e + Ev * v
v' = Ve * e + Vv * v
```

`COEFFICIENTS` computes the four numbers for the three regimes: bouncy (`zeta < 1`, a decaying cosine and sine), critical (`zeta = 1`, the fastest return without overshoot) and slow (`zeta > 1`, two decaying exponentials). A ratio within 1e-4 of 1 uses the critical form, where the other two divide by nearly zero.

- `step(dt)` updates springs `1 .. Count`.
- `stepList(dt, list, n)` updates only the listed springs, for use with an activity list ([sparse-set](../sparse-set/SOLUTION.md)): springs that have settled stay out of the loop.
- `coefficients(dt)` returns the four numbers, to write the update inside a loop that already visits each item.
- Move a spring by writing `Target[i]`; kick it by adding to `Velocity[i]`.

The test checks the coefficients against a fine numerical integration for each regime, and checks that two steps of `a` and `b` give the same state as one step of `a + b`, which only an exact solution does.

## Cost

From `lms`, `bench.luau`: 2,000 vector springs per frame, 111 µs, about 56 ns per spring. A semi-implicit Euler loop doing the same work took 119 µs: the closed form costs the same per spring. The difference is stability. Semi-implicit Euler on a spring becomes unstable when `omega * dt` passes about 2: for a 10 Hz spring, one frame longer than 32 ms. The closed form has no such limit, and its result does not depend on the frame rate.

The coefficients cost one `exp`, one `cos`, one `sin` and one `sqrt` per bank per step: nothing next to the loop.

## Usage

```luau
local SpringBank = require(path.to.SpringBank)

local bend = SpringBank.new(#blades, 1.5, 0.35) -- 1.5 oscillations per second, bouncy
for i = 1, #blades do
	bend:add(vector.zero, vector.zero)
end

RunService.Heartbeat:Connect(function(dt)
	for i, cell in bladeCell do
		bend.Target[i] = vector.create(pushX[cell], 0, pushZ[cell])
	end
	bend:step(dt)
	-- bend.Position[i] is the blade's bend; add it to the wind sway and write the tip.
end)
```

To write the update into an existing loop:

```luau
local ee, ev, ve, vv = bend:coefficients(dt)
for i = 1, n do
	local goal = target[i]
	local offset, speed = position[i] - goal, velocity[i]
	position[i] = goal + offset * ee + speed * ev
	velocity[i] = offset * ve + speed * vv
end
```
