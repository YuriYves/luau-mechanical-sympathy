# The Luau compiler and VM

This file describes what the Luau 0.750 compiler and VM actually do, from their source (`Compiler/src/Compiler.cpp`, `VM/src/lvmexecute.cpp`, `ltable.cpp`, `lbuiltins.cpp`, `lgc.cpp`). Knowing the mechanism tells you which rewrites the compiler already makes, which ones help, and why some "optimizations" do nothing.

Two commands show what the compiler did with a given file:
- `lms remarks FILE`: the source with the compiler's notes, such as `inlining succeeded (cost 3, profit 2.00x)`, `inlining failed: too expensive`, `loop unroll failed: too many iterations (40)`, `builtin math.floor/1`.
- `lms bytecode FILE`: the bytecode per source line, with how many times each instruction ran.
Times are from Studio's interpreter. Per-instruction costs are in [costs.md](costs.md).

## Values and instructions

Every value is a 16-byte `TValue`: a payload (8 bytes for a double, a pointer or a boolean; 12 bytes for the three floats of a `vector`) and a type tag. Numbers are doubles.

A function's locals and temporaries live in registers, which are slots of the function's stack frame. A function can use at most 255 registers. Instructions are 32 bits, sometimes followed by a 32-bit `AUX` word, and the interpreter dispatches them one at a time. In the interpreter each instruction costs roughly 1 to 3 ns of dispatch before it does any work, which is why instruction count matters so much more in Luau than in C. Native code (`--!native`) removes the dispatch; see the native section at the end.

## Optimization levels

Live Roblox scripts are compiled at level 2. Level 1 already folds constants, shares closures and resolves imports. Level 2 adds inlining, loop unrolling and folding of builtin calls with constant arguments (`math.sqrt(2)` becomes a constant).

Code you run through `loadstring` gets Studio's default level, which may be lower, unless it starts with `--!optimize 2`. It is also slower in another way: see the environment section below.

## Inlining

At level 2 the compiler inlines a call when all of these hold:
- The callee is known at compile time: a local function (`local function f` or `local f = function`) that is never reassigned, or a field of a local table that was built with a literal and never written afterwards (`local M = { f = function ... end }`, then `M.f(x)`). `function M.f` after `local M = {}` is a write, so it does not count.
- It is not a method call (`obj:f()`) and the function is not declared with `:` or `...`.
- The script does not use `getfenv` or `setfenv`.
- The function is not marked `@noinline`, and its body does not call `require`.
- It is not recursive, and fewer than 5 calls are already being inlined into each other.
- The caller is not using more than 128 registers and the callee needs at most 32.
- The callee is cheap enough. The compiler estimates the cost of the body (roughly one unit per instruction it would emit) and accepts it if the cost is at most 25. When some arguments are constants, the body can fold, and the limit grows by the expected gain, up to 75.
Functions loaded through `require` are never inlined, since the compiler only sees one module at a time.

An inlined call costs nothing: in the measurement below, the compiler-inlined local function was as fast as the code written by hand.
| Version of a `lerp` called 64 times | Relative time |
| :-- | --: |
| local function, inlined | 1.0 |
| written inline by hand | 1.02 |
| `math.lerp` (builtin) | 1.08 |
| global function | 2.1 |
| function in a table that is written after creation (`M.lerp`) | 2.6 |
So inlining by hand only helps where the rules above fail: methods, functions from other modules, bodies over the cost limit, recursion. In those cases a call costs 13 to 19 ns, so it matters only in a loop that runs thousands of times per frame. Before copying code by hand, check whether a small change gets the compiler to do it: move the function into a local in the same script, make the table a literal, split a big function so the hot part is small. Run `lms remarks` to confirm.

## Loop unrolling

At level 2 a numeric `for` loop is unrolled when its bounds and step are constants, it runs at most 25 times, the loop variable is not assigned inside, and the unrolled body stays under a cost limit similar to inlining. Unrolling lets the compiler fold the loop variable (`t[i]` becomes `t[1]`, `t[2]`, ...).

Unrolling by hand removes the `FORNLOOP` instruction (about 3.5 ns) from most iterations. Summing 256 numbers four at a time was 7 to 14% faster, and not always significantly. It is worth it only in the innermost loop of something that dominates the frame.

## Constants and upvalues

A local that is never reassigned is a constant. `local SCALE = 4` followed by `x * SCALE` compiles to `x * 4`, and the constant can fold further. The same is true of `const` declarations. This also means `local k = 2; x ^ k` becomes `x ^ 2`, which matters when writing benchmarks: read inputs you want to stay variable from a table.

Upvalues that are never reassigned are captured by value. Upvalues that are reassigned are boxed in a separate object, and every access goes through it.

## Closures

A function expression compiles to one of two instructions:
- `DUPCLOSURE` reuses one closure object. The compiler uses it when every upvalue is never reassigned and is declared at the top level of the script (outside any function or loop), or is itself such a shared closure. At run time the VM still checks that the captured values and the environment are the same as in the cached closure, and creates a new one if they are not.
- `NEWCLOSURE` allocates a new closure every time the expression runs: about 22 ns plus garbage.
So a callback defined inside a function, capturing a local of that function, is allocated on every call, even when the local never changes. In a hot path, move the function out to the top level and pass the data as arguments, or create the closure once and reuse it.

## Globals, imports and the environment

`math.floor`, `vector.dot`, `table.insert` and other library chains compile to `GETIMPORT`, which reads a value resolved when the script loaded. There is no need to copy them into locals for speed.

Your own globals (assigned without `local`) are looked up by name in the environment table on every access (`GETGLOBAL`) and are never inlined.

`getfenv` and `setfenv` mark the environment as impure, and in Roblox so does calling `loadstring`. After that, imports are looked up again on every access and builtins lose their fast path. Measured in Studio, `math.abs` in a loop cost 4 ns per call normally and 47 ns once the script had called `loadstring`, and code loaded by `loadstring` was just as slow. The compiler also refuses to inline anything in a script that mentions `getfenv` or `setfenv`. Keep all three out of any script with hot code, and out of benchmarks.

## Builtins (FASTCALL)

A direct call to a known library function compiles to `FASTCALL`, followed by the normal call as a fallback. The VM calls a C implementation directly, without a call frame, and skips the fallback when the arguments have the expected types. If they do not (for example `math.floor("3")`), the builtin declines and the normal call runs.

Builtins in Luau 0.750 (`Common/include/Luau/Bytecode.h`), as Roblox enables them:
- Base: `assert`, `type`, `typeof`, `rawget`, `rawset`, `rawequal`, `rawlen`, `getmetatable`, `setmetatable`, `tonumber`, `tostring`, and `select` only in the form `select(n, ...)`.
- `math`: everything except `random`, `randomseed`, `noise` and `map`.
- `bit32`: all of it. `bit32.extract` with a constant position and width gets its own faster variant.
- `string.byte`, `string.char`, `string.len`, `string.sub`.
- `table.insert` with two arguments and the result unused, `table.unpack`, `table.create`, `table.clear`.
- `vector`: everything except `angle`; `vector.create` and `Vector3.new` too.
- `buffer`: the numeric reads and writes (`readi8` to `readf64`, `writeu8` to `writef64`). Not `readstring`, `writestring`, `readbits`, `writebits`, `copy`, `fill` or `len`.
Anything else from a library (`os.clock`, `string.format`, `table.concat`, `math.noise`) is a normal call into C.

When the builtin succeeds it skips the argument setup and the `CALL` that follow it. They cost 6 to 9 VM cycles: about three times an `ADD`, a third of a Lua function call.

Method syntax on a string is not a builtin call. `s:byte(i)` costs 5.7x `string.byte(s, i)`, and `s:len()` made a loop 4.2x slower than `#s`.

## Tables

A table has a 48-byte header, an array part and a hash part. Array slots are 16 bytes (one `TValue`). Hash nodes are 32 bytes (a key and a value). The hash part is always a power of two. The array part is exactly as large as requested by `table.create(n)` or a literal like `{a, b, c}`, and grows to powers of two when the table rehashes. A table with no hash keys allocates no hash part, and one with no integer keys no array part.

### Where keys go

Integer keys go to the array part when the array would be more than half full. Other keys go to the hash part. When an integer key does not fit, the table is rehashed: every key is counted and both parts are resized to fit. A key of any other type that does not fit only resizes the hash part. Appending the key one past the end of the array always triggers this, and the array grows to the next power of two. So appending is amortized, but each rehash walks the whole table.

`table.create(n)` creates the array part with exactly n slots at once, so filling it never rehashes. Writing slot n + 1 afterwards does.

`table.clear(t)` sets every slot to nil and keeps the capacity. Refilling it does not allocate. Iterating it does not get cheaper, though (see below).

### Reading and writing fields

`t.name` with a constant name compiles to `GETTABLEKS`. The instruction carries a one-byte guess of the hash slot where the key lives. If the slot holds that key, the read is a compare and a load. If not, the VM does a full hash lookup and rewrites the guess. Consequences:
- Tables that reach the same instruction should have the same fields, inserted in the same order, so they land in the same slots. Code that handles tables of many different shapes at one site keeps missing the guess.
- A field whose value is `nil` never hits the fast path.
- The guess is one byte. In a hash part with more than 256 slots, keys that live past slot 256 always take the full lookup.

`t[i]` with `i` in a register compiles to `GETTABLE`; with a small constant (`t[1]` to `t[256]`) to `GETTABLEN`, which is cheaper (2.7 ns against 4.9 ns).

### Metatables and __index

When a read misses the table and the table has a metatable, the VM walks `__index`. If `__index` is a table, each level costs about 17 ns. If it is a function, it is a full call.

`obj:method()` compiles to `NAMECALL`. For tables it has a fast path for exactly one level: the method is in the object itself, or in the table that the object's metatable `__index` points to. Two or more levels of inheritance fall back to the full lookup on every call. Keep hot classes one level deep, or copy inherited methods into the class table.

For Instances and other engine types, `NAMECALL` calls the type's `__namecall` metamethod, and the engine looks the method up by name in C++. The speed of that path depends on the engine type, which is why caching a method in a local ties for Instances but helps for `Random` (see [roblox.md](roblox.md)).

### Length

`#t` returns the array size directly when the last array slot is not nil and there is no hash part. Otherwise it uses a cached boundary or a branch-free binary search over the array part. It costs about 5 ns, more than a local, so keep the length in a local when you can track it.

`table.insert(t, v)` is a builtin that computes the length and writes; `t[#t + 1] = v` is three instructions doing the same. Both pay for the length. Measured with 64 appends:
| Version | Time |
| :-- | --: |
| `n += 1; t[n] = v` | 0.85 µs |
| `table.insert(t, v)` | 1.51 µs |
| `t[#t + 1] = v` | 1.57 µs |

## Iteration

`for k, v in t` and `pairs`/`ipairs` share one fast path in `FORGLOOP`. It walks the array part slot by slot, skipping nils, then walks the hash part node by node. Two consequences:
- Generalized iteration over an array is the fastest way to visit every element: summing 64 numbers took 0.50 µs, against 0.82 µs for `for i = 1, #t do ... t[i]`. It saves the `GETTABLE` per element.
- The cost follows the table's capacity, not its element count. A table that once held 8,192 elements and was cleared with `table.clear` still has 8,192 slots, and iterating it with 16 elements left took 37x longer than iterating a fresh 16-element table. For reused scratch tables, keep a count and use `for i = 1, n`.

The numeric loop is also the right choice when the index is the point: stepping by more than one, a sub-range, walking backwards, or reading several parallel arrays at the same index. With parallel arrays, iterate one generically and index the others: `for i, x in xs do s += x * ws[i] end`.

`ipairs` stops at the first nil. Generalized iteration over an array with holes visits the hash part too, in no defined order.

## Arithmetic

- `ADD`, `SUB`, `MUL` cost 2.3 to 2.5 VM cycles; the `K` forms with a constant operand are the same or slightly cheaper.
- `x ^ 2`, `x ^ 3` and `x ^ 0.5` with a literal exponent compile to multiplications or `sqrt`. Any other exponent, and any exponent in a variable, calls `pow`: about 48 ns. `x ^ 1.5` is 3x faster as `x * math.sqrt(x)`.
- `a // b` is `floor(a / b)` and `a % b` is `a - floor(a / b) * b`. Both perform a real division, so `x // 1` divides by one before flooring. `math.floor(x)` only floors (one SSE4.1 instruction when available). Alone, `x // 1` is cheaper because it avoids the builtin overhead; in a loop that already divides or has a long dependency chain, the division becomes the bottleneck and `math.floor` won by 6 to 17%.
- Division and multiplication by a constant reciprocal tie in context (`DIVK` 4.3 ns, `MULK` 2.7 ns).

### bit32 or arithmetic

`bit32` functions are builtins, so they pay the builtin overhead, while arithmetic is a single instruction. With a constant second operand, arithmetic wins; with a variable one, `bit32` wins because the arithmetic version needs `pow`:
| Operation | Constant operand | Variable operand |
| :-- | :-- | :-- |
| Shift left | `x * 4` is 1.32x faster than `bit32.lshift(x, 2)` | `bit32.lshift(x, y)` is 2.6x faster than `x * 2 ^ y` |
| Shift right | `bit32.rshift(x, 3)` and `x // 8` tie | `bit32.rshift(x, y)` is 2.7x faster than `x // 2 ^ y` |
| Mask | `x % 256` is 4% faster than `bit32.band(x, 255)` | |

A table of powers of two (`pow2[y]`) tied with `bit32` for variable shifts. The two are not interchangeable: `bit32` works on unsigned 32-bit integers and wraps, arithmetic works on doubles. They differ for negative numbers and for values of 2^32 and above.

## Strings

Every string is interned: creating one hashes it and looks it up in a global table, and only allocates when it does not exist yet.
- `a .. b .. c` compiles to one `CONCAT` instruction that measures all the pieces and copies them once. Numbers among the pieces are converted to strings first: each one costs about 40 ns, more than the rest of a short `..`, and allocates when that string does not exist yet.
- `string.format("%s vs %s", a, b)` took 2.8x longer than `a .. " vs " .. b` (134 ns against 47 ns) when the result already existed, and formatting a number with `%.1f` took 441 ns. With constant pieces the compiler folds `..` away entirely, which makes it look free in a careless benchmark. Use `..` in hot code and `string.format` where clarity matters more. When every result is a new string and a piece is a number, the order flips: `'item' .. id` with an id that always grew took about 1.8x longer than `` `item{id}` `` (median 725 ns against 421 ns), since the number becomes a new string of its own for the collector to free.
- An interpolated string compiles to `string.format` with `%*`, which skips the slow printing. Per iteration of a small loop, `'item' .. i` took 94 ns, `` `item{i}` `` 109 ns and `string.format('item%d', i)` 199 ns. With a fraction, `` `x={v}` `` took 148 ns and `string.format('x=%.1f', v)` 482 ns.
- The hash reads strings under 32 bytes one byte at a time and longer ones 12 bytes at a time, so a 32-byte result costs less to build than a 30-byte one. Short keys still win: each byte is about 1.6 ns.
- `s = s .. piece` in a loop copies the whole string each time. Collect the pieces in a table and call `table.concat` once.

## Calls

A Lua call and return costs 13 to 19 ns. A vararg function adds about 8 ns. Inside a function most calls compile to `CALLFB`, a `CALL` with a slot that native code uses to record its target; the interpreter runs it like `CALL`. `pcall(f)` compiles to its own instruction (`FASTPCALL`) that calls `f` without looking `pcall` up, and of an empty function it costs about 42 ns. `coroutine.wrap` and `coroutine.create` allocate a whole thread with its own stack; creating one per call is very slow.

## Garbage collector

The collector is incremental: it runs in small steps during allocation, as allocation debt builds up. In stock Luau it is tuned to let the heap grow to twice the live data before finishing a cycle, and to do twice as much collection work as allocation (Roblox can tune these). Every allocated byte is eventually traced and freed, so allocation costs more than the allocation itself, and the work lands wherever the step happens to run. See [data.md](data.md) for what to do about it.

## Native code

`--!native` at the top of a script, or `@native` before a function, compiles the code to machine code. Roblox runs it for server scripts and for client scripts on Android; on other clients the same code runs in the interpreter, so client code must stay fast without it.

What changes:
- There is no dispatch between instructions. Arithmetic on numbers and `vector`, comparisons and numeric loops become a few machine instructions each. Everything in this skill that is priced in VM cycles shrinks, and the cost order between forms can change: a cubic polynomial becomes much cheaper than `math.sin`, buffer reads become plain memory reads, and the dependency-chain and unrolling effects of [cpu.md](cpu.md) start to matter as they do in C.
- What does not change: table lookups still hash, allocation and the collector cost the same, and engine calls cost the same. Code dominated by Instances, strings or allocation gains little.
- Type annotations matter. A parameter annotated `vector`, `buffer` or `number` lets the compiler skip type checks; without them, every operation is guarded, and a value of an unexpected type falls back to slower code.
- Native code memory is limited per game. `debug.dumpcodesize()` shows how much each script uses. Mark only the hot modules or functions.
This skill has no native measurements: `lms` models the interpreter, and code loaded with `loadstring` with `--!native` ran no faster than without it in Studio, so it cannot be tested that way. Measure native versions with `Bench` in a server Script, or with the Script Profiler.