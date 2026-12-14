# Numerical methods

Choices of formula and integrator that change the cost or the stability of simulations and effects. Instruction-level forms (Horner, strength reduction, lookup tables) are in [cpu.md](cpu.md).

## What common functions cost

Measured per call inside a loop over an array (the loop, the read and the add are included):
| Expression | Per element |
| :-- | --: |
| `math.min(x, c)` | 23 ns |
| `math.exp(-x)` | 37 ns |
| `math.sin(x)` | 39 ns |
| Polynomial smooth minimum | 50 ns |
| `math.noise(x, y)` or `math.noise(x, y, z)` | 78 ns |
| `x ^ y` with a variable or non-literal exponent | about 48 ns more than `x * x` |
`math.noise` costs twice a `sin`. For effects that need smooth randomness over thousands of items per frame (wind gusts, flicker), a sum of two or three `sin` waves with unrelated frequencies looks similar and costs less. Sample noise once per chunk or once per frame where it only needs to vary slowly, and interpolate.

## Integrators

Simulations advance state by a time step `dt`. The integrator decides both the cost and whether the simulation stays stable.
- Explicit Euler (`x += v * dt; v += a * dt`): one evaluation per step, but it adds energy. Springs and orbits grow until they explode.
- Semi-implicit Euler (`v += a * dt; x += v * dt`, velocity first): the same cost, and stable for springs and orbits at reasonable `dt`. Use it by default.
- Verlet (`x, prev = x + (x - prev) * damping + a * dt * dt, x`): stores the previous position instead of a velocity. Constraints (ropes, cloth, ragdolls, grass blades with segments) are enforced by moving positions directly, and the velocity follows. Good for many connected points.
- RK4: four evaluations of the forces per step. Accurate, but in Luau it costs four times as much per step; two semi-implicit substeps are usually cheaper and good enough for games.
Explicit integrators have a largest stable step. If one long frame can exceed it, limit the step once per frame (`math.min(dt, 1/30)`), which is free next to the loop; stateless effects and closed-form springs do not need it. When a spring is stiff, take two or more substeps per frame instead of a larger `dt`.

### Springs in closed form

A damped spring driven toward a target has an exact solution: the displacement decays by `math.exp(-damping * dt)` per step and oscillates at a fixed frequency. When `dt` is the same for every item in a frame, compute the decay factor and the rotation once per frame and apply them as multiplications to every item. This removes both the per-item `exp` and the stability limit on `dt`.

## Recurrences instead of recomputing

When a value advances by a fixed step every frame or every iteration, updating it from its previous value is often cheaper than computing it from scratch.
A rotating point or oscillator: instead of `math.cos(k * w)` and `math.sin(k * w)` each step, rotate the previous pair by the step angle.
```lua
local cw, sw = math.cos(w), math.sin(w) -- once
c, s = c * cw - s * sw, s * cw + c * sw  -- each step
```
This was 1.9x faster than calling `sin` and `cos` per step. Rounding error accumulates, so renormalize every few hundred steps (divide both by `math.sqrt(c * c + s * s)`) or reset from the exact value now and then.

The same idea applies across items: if wind phase is `t * speed + x * k`, then neighbouring items along x differ by a constant phase step, and a row of items can be filled by rotating one `(cos, sin)` pair along the row. Use it when items are laid out on a regular grid.

## Signed distance functions

The distance to a shape's surface, negative inside. Costs per point and uses for collision, falloff and baked distance grids are in [spatial.md](spatial.md). Useful operations on distances:
- Union `math.min(a, b)`, intersection `math.max(a, b)`, subtraction `math.max(a, -b)`.
- Smooth union (rounded joint of width `k`): `h = math.max(k - math.abs(a - b), 0) / k; d = math.min(a, b) - h * h * k * 0.25`.
- Rounding a shape: subtract a radius from its distance.
- Gradient (the push-out direction): analytic for spheres, capsules and boxes. For combined shapes, finite differences cost four extra evaluations; use them only for a few points.

## Approximations

Approximating a builtin by a polynomial only pays when it replaces several builtin calls, a `pow`, or a chain of them ([cpu.md](cpu.md): a cubic in Horner form costs about one `math.sin`). When an approximation is needed:
- Fit it on the input range actually used, after reducing the range (for periodic functions, wrap the angle into one period first).
- A Chebyshev or minimax fit spreads the error evenly across the range; a Taylor series is exact at one point and bad at the ends. For the same degree, the fitted polynomial is far more accurate.
- Check the maximum error over the range, not a few sample points.

Newton-Raphson refinement (`y = y * (1.5 - 0.5 * x * y * y)` for an inverse square root) needs a cheap first guess, which in Luau there is no fast way to get. `1/math.sqrt(x)` is the fastest way to get the inverse square root.

## Deformation and precomputed weights

Free-form deformation (a lattice of control points that bends a mesh), B-spline curves and surfaces, and skinning compute weights that depend only on the rest pose. Compute the weights once at load time and keep them in flat arrays: per vertex, the indices of its control points and their weights. Per frame only the weighted sums remain, which is a few multiply-adds per vertex. When the deformation also needs to go to an `EditableMesh`, push the result with one `BatchSetValues` ([roblox.md](roblox.md)).

A B-spline has local support: moving one control point affects only nearby vertices. Keep a list per control point of the vertices it affects, and when only a few control points move, recompute only those vertices.

## Easing and interpolation

- `math.lerp(a, b, t)` is a builtin; a local `lerp` function is inlined by the compiler and is slightly faster ([vm.md](vm.md)). Both are fine.
- `vector.lerp` and `CFrame:Lerp` interpolate positions and transforms. `CFrame` operations are engine calls (see [costs.md](costs.md)), so for thousands of items per frame keep positions as `vector` and build CFrames only for output.
- Frame-rate independent smoothing toward a target: `x += (target - x) * (1 - math.exp(-rate * dt))`. Compute the factor once per frame when `rate` and `dt` are shared.