# CPU-level techniques

Most Luau code in Roblox runs in an interpreter: every client except Android ones runs only interpreted code. Each bytecode instruction costs a few nanoseconds of dispatch on top of the work it does, so many techniques from C and C++ shrink or vanish: the interpreter's own overhead hides the effect they target. Some still work, a few work better than expected. This file goes through them with what was measured in Studio's interpreter. Under `--!native` (servers and Android clients) the C techniques come back: dependency chains, unrolling, division against multiplication and polynomial approximations behave much as they do in C. See the native section of [vm.md](vm.md).

## Branches

A branch the CPU predicts correctly is nearly free. A mispredicted one costs about 13 ns, five times an addition.
Whether a branch is predictable depends on the data, not on the code:
- 8,192 random values, `if x > 0 then s += x end`: 45% slower than the same loop on sorted values.
- 64 random values, the same loop run repeatedly: no slowdown at all. The predictor learned the 64-step pattern.

The closest thing to branchless forms in Luau are the builtins `math.max`, `math.min`, `math.clamp`, `math.abs` and `math.sign`, and arithmetic tricks such as multiplying by a 0/1 value. The builtins still check their argument types, but those checks always go the same way, so they predict well; the comparison itself is usually compiled to a conditional move or a min/max instruction. Note that `if c then a else b` as an expression and `a and b or c` are still branches.

On the 8,192 random values, `s += math.max(x, 0)` was 11% faster than the `if`. On predictable data, the `if` was 30% faster than `math.max`, because the builtin call costs more than a predicted branch. So go branchless only when the condition really is unpredictable (random data, hashes, mixed object types) and the loop is long. Sorting or grouping the data so the branch becomes predictable is often better than either.

## Dependency chains

When each instruction needs the previous result, the CPU cannot overlap them. A chain of dependent `%` costs about 9 ns per step; independent ones about 6 ns ([costs.md](costs.md)).
In C, splitting one accumulator into two to break the chain is a standard trick. In the interpreter it did nothing measurable: a product loop with one accumulator and with two tied. The dispatch between instructions already gives the CPU enough slack. Do not bother, unless the chain is made of slow operations (`%`, `//`, division, `pow`) and nothing else.

## Loop unrolling

The compiler unrolls short loops with constant bounds at level 2. Unrolling a long loop by hand removes the loop instruction (`FORNLOOP`, about 3.5 ns) from most iterations. Summing 256 numbers four at a time was 7 to 14% faster, a small gain that was not always significant. Only worth it in the innermost loop of something that dominates the frame, and only with a cheap body.

## Cheaper arithmetic forms

The usual strength reductions, with their real value in Luau:
| Change | Effect |
| :-- | :-- |
| `x ^ 1.5` to `x * math.sqrt(x)`, `x ^ 4` to `(x * x) * (x * x)` | 3× faster; any exponent other than a literal 2, 3 or 0.5 calls `pow` |
| `math.pow(x, 2)` to `x * x` | 4.4× faster |
| `x / 4` to `x * 0.25` | tie in context |
| repeated property read or call to a local | `p.Position` read once instead of several times: 2× faster |

### Polynomials

Evaluate polynomials in Horner form: `a + x * (b + x * (c + x * d))` instead of `a + b*x + c*x^2 + d*x^3`. It was 27% faster for a cubic, uses fewer instructions and loses less precision.

### Approximations instead of builtins

`math.sqrt` and `math.sin` are builtins that cost 6 and 16 VM cycles. A cubic in Horner form costs about the same as one `math.sin`. A polynomial approximation therefore only pays when it replaces several builtin calls, a `pow`, or a chain of them, and only when its accuracy is good enough for the use.
The fast inverse square root trick doesn't apply. It needs reinterpreting float bits, which in Luau means a `buffer` round trip, far slower than `1 / math.sqrt(x)`.

### Lookup tables

A table lookup costs an index computation plus a table read. For a single builtin such as `math.sin`, that is more than the builtin: a 1,024-entry sine table was 25% slower and less accurate. Lookup tables pay when they replace a long computation (several builtins, a loop, a `pow`), when the inputs are already small integers (no index math), or for data that cannot be computed cheaply at all.

## Recurrences, integrators, precomputed weights

Updating a value from its previous one instead of recomputing it, choosing an integrator, and precomputing deformation weights are covered in [numeric.md](numeric.md).

## Register pressure

A Luau function has at most 255 registers. Running out is a compile error, and it only happens in very large generated functions. Register count matters in one indirect way: the compiler does not inline a call when the caller already uses more than 128 registers or the callee needs more than 32 ([vm.md](vm.md)). Keeping locals in the narrowest scope (inside the loop body, not at the top of the function) lets the compiler reuse registers, keeps large functions under that limit, and keeps hot loops readable. Under native code, many live values also mean more spills to memory.

## SIMD and packed integers

Luau has no general SIMD. The `vector` type is the closest: three 32-bit floats per value, one instruction per operation. In the interpreter its gain comes from dispatching one instruction instead of three and storing one slot instead of three; native code can also use real SIMD instructions for it. Use it for anything that is naturally 3D.

Packing several small integers into one double and adding them all at once (SWAR) is possible within the 53 bits of exact integer precision, with care for carries between fields. It is rarely worth the complexity in Luau; consider it only for storage (see [data.md](data.md)).

Fixed-point arithmetic has no speed advantage: Luau has no separate integer type at run time, so fixed point is float arithmetic plus extra scaling and rounding. Basic double arithmetic is already reproducible across machines; `sin`, `exp` and `pow` can differ in the last bits. Use fixed point only when integer semantics are the point (exact sums of money, deterministic lockstep with integer state).

## Subnormal numbers

Arithmetic on subnormal floats is 20 to 25 times slower on the x86 CPU these numbers come from; other CPUs, phones included, differ. For numbers (doubles) the subnormal range starts below about 2.2e-308. For `vector` components, which are 32-bit floats, it starts much earlier, below about 1.2e-38: a value multiplied by 0.9 every frame becomes subnormal after about 14 seconds at 60 FPS as a `vector` component, and after about 2 minutes as a number. They appear in decaying values (damped velocities, fields that fade, exponential falloff) that are never snapped to zero. Snap them to zero below a small threshold, as part of an update you already do.