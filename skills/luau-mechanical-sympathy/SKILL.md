---
name: luau-mechanical-sympathy
description: Decide when and how to make Luau and Roblox code faster, using measured costs. Use when writing or reviewing code that runs every frame or over large data (Heartbeat/RenderStepped handlers, simulations, spatial queries, pathing, procedural generation, many Instances), when the user asks to optimize, profile or compare the speed of Luau code, when a frame budget or server tick is being exceeded, or before writing a common performance structure (spatial grid, activity list, spring bank, priority queue, network snapshot, EditableMesh grass), which may already exist as a tested solution. Not for ordinary gameplay scripts that run on events a few times per second.
---

# Luau mechanical sympathy

This skill helps you decide whether a piece of Luau code is worth making faster, what kind of change will actually help, and how sure you can be that one version beats another. It comes with a cost model calibrated in Roblox Studio, two tools that use it, and a catalog of tested solutions for problems that come up again and again.

Most code does not need any of this. A function that runs once per click can be written for clarity and left alone. The techniques here pay off in code that runs thousands of times per frame or touches thousands of items, and even there the right change depends on the data, the call site and the rest of the frame. A trick that wins in one place loses in another (there are several examples below), so treat every rule here as "usually, under these conditions", and measure when it matters.

## Setup

The tools live in `tools/` inside this skill.
- `lms` runs Luau code in an instrumented Luau 0.750 VM and predicts its cost in Roblox. If `lms_static`, `lms_score`, `lms_compare`, `lms_stockfish`, `lms_try`, `lms_compiler`, `lms_solutions` and `lms_reference` are in your tool list, its MCP server is running: use those, and skip the command line. They take code as text and show the cost of every line. Where this file says `lms compare`, use `lms_compare`, and so on.
- Without those tools, use the command line: `tools/lms/build/lms` (`lms.exe` on Windows). If it is missing, tell the user that the [releases](https://github.com/YuriYves/luau-mechanical-sympathy/releases/latest) have it already built, or run `bash tools/lms/build.sh`, which needs git, CMake, Ninja and a C++17 compiler. If any of these is missing, install it before building, and tell the user what you installed. When lms warns that its model is older than the Luau it runs, `lms update` brings the latest copy of the skill from GitHub. To predict Roblox on this computer instead of the calibration machine, run `lms build` once.
- `tools/Bench.luau`: a module for timing real code inside Studio. It needs Studio and a way to run code there (the Command Bar, a plugin, or the Studio MCP server).
Usage is in [tools.md](references/tools.md).

## Solutions

`solutions/` holds short functions that were written for this skill, tested and measured: activity lists, spatial queries, damped springs, time slicing, priority queues, signed distances, joints and mesh batching, network snapshots, packed directions, and a complete interactive grass chunk. Each is one file: what it is for, when to avoid it, what it costs, an example, and the code.

Before writing one of these structures yourself, look for it:
```
lms solutions list                 everything, one line each
lms solutions list grass           filter by words in the id, title, summary or tags
lms solutions get ID               when to use it, what it costs, an example and the code
```
Read what it says to avoid first: that is often the answer. Then copy the functions into the script that calls them and change them to fit: names, fields, constants, the body of the loop. They are plain functions over arrays so that Luau can inline them and you can see every line you pay for; a module would put a call and a table lookup in front of each. They need no benchmark of their own, but a version you changed is new code: score it. Add `--sync` to read the newest version from the skill's GitHub repository when this copy may be old. The full list of commands is in [tools.md](references/tools.md#solutions), and the generated catalog is [solutions/INDEX.md](solutions/INDEX.md).

## How to work

1. Find out if the code is hot. Ask how often it runs and on how much data. At 60 FPS a frame is ~16.7 ms, and the scripts usually get a few ms of that. A function that costs 2 µs and runs once per frame uses 0.01% of the frame; leave it alone. The same function called for 5,000 parts each frame uses 60% of it. In a project, start with `lms static FOLDER`: without running anything, it follows the calls from Heartbeat, remotes and other signals, lists the functions that run every frame, and points at likely problems (loops inside loops, engine calls and allocations in hot code, leaks, data store mistakes). Read the code behind a finding before acting on it. If you cannot tell, say so and suggest the Script Profiler or `lms score --per N`.
2. Question the design before the code. Write down what the system must produce, then list at least two other designs that produce the same thing and estimate each: inverting the query, working only on what changed, updating less often, laying the data out for the loop, a batch engine API, other cores. A tuned version of the wrong design loses to a plain version of the right one, often by 10× or more. Do not start tuning until this step is done. See [optimizing.md](references/optimizing.md), and [simulation.md](references/simulation.md) for systems that update thousands of things per frame. If one of the designs matches a solution (`lms solutions list WORDS`), start from it.
3. Question the work. Can it run less often, only when something changed, or spread across frames? Can it be prepared once at load time? See [time.md](references/time.md).
4. Look at data and allocation. How the data is laid out and how much garbage each call leaves decides most of the remaining cost on large data. See [data.md](references/data.md).
5. Look at calls into the engine. Reading `part.Position` costs about 105 ns, and a Lua table field costs about 4.5 ns. Caching engine values in Lua and batching writes is often the biggest win in Roblox code. See [roblox.md](references/roblox.md).
6. Only then look at instructions. Builtins, iteration, inlining, arithmetic forms. Check what the compiler already does with `lms remarks` before rewriting anything by hand. See [vm.md](references/vm.md), [cpu.md](references/cpu.md) and [costs.md](references/costs.md).
   Leave the search over small forms to `lms stockfish`: it tries many rewrites and their combinations, and keeps those that cost less and leave the same results. When you wonder which of several ways to write a line is cheapest, ask `lms try` about all of them in one call. Then review every change as if a colleague had sent it: check each assumption it lists against the real callers, and drop what costs more in reading than it saves. It does not inline functions or change the design; those stay with you. See [tools.md](references/tools.md#searching-for-a-faster-version).
7. Measure the decision. Write the candidate versions and compare them with `lms compare`. Confirm with `Bench` in Studio when the verdict is `PROBABLY_FASTER` or `TIE`, when the code touches the engine, when the data is large enough to leave the CPU cache, or when the code will run as native code. Follow the rules in [METHODOLOGY.md](METHODOLOGY.md): a benchmark that folds constants, runs in an impure environment or uses unrealistic data measures the wrong thing.
Stop when the remaining cost is spread evenly over unavoidable instructions, when the alternatives tie (under 3% apart), or when the code is no longer a noticeable share of the frame. Past that point, readability is worth more.

## Keep the whole function in view

An optimization in one line is often undone by the line next to it. If you introduce a length counter, the `#t` two lines below should use it too. If you hoist a property read out of a loop, check that nothing else in the loop reads it again. A loop that avoids allocation but calls `string.format` per element has not gained much. Before suggesting a change, read the whole hot path and describe it as one change, not as a list of single-line tips.

The same goes for reviews. Do not walk through code pointing out micro-optimizations line by line. Name the one or two changes that matter for this code, with the expected gain, and say plainly when nothing is worth changing.

## Results that depend on context

These were all measured in Studio (interpreter, no `--!native`). Each one is a case where the commonly repeated advice is right in some places and wrong in others.
| Claim | When it holds | When it does not |
| :-- | :-- | :-- |
| `x // 1` is faster than `math.floor(x)` | In isolation (`IDIVK` 5.2 ns, `math.floor` 7.6 ns in [costs.md](references/costs.md)) | In a loop that also does other arithmetic, `math.floor` won by 6 to 17%, since `//` is a real division |
| Branchless code is faster | On unpredictable data (8,192 random values: `math.max` beat `if` by 11%) | On predictable data, or short loops the CPU learns: `if` beat `math.max` by 30%, since the builtin costs more than a predicted branch |
| Struct of arrays beats array of structs | The usual case for bulk data: loop reading 2 of 10 fields of 65,536 entities was 3x faster, 7x when the records were scattered in memory | Small records whose every field is used: an array record `{a, b, c, d}` matched or beat SoA. A flat interleaved array `t[o + k]` lost to both |
| Caching a method in a local is faster | `Random.NextInteger`: 1.28x | Instance methods such as `FindFirstChild` and `IsA`: a tie; `GetAttribute`: 8% slower |
| A lookup table beats computing | When the computation is a long chain of operations | `math.sin` is a builtin; a 1,024-entry table was 25% slower |
| Object pools avoid GC cost | Instances (`Instance.new` costs about 2.6 µs, `Clone` about 20 µs) | Small Lua tables: the pool's bookkeeping was 35% slower than allocating |
| `bit32` is slow, use arithmetic | Constant shift: `x * 4` beat `bit32.lshift(x, 2)` by 1.32x | Variable shift: `bit32.lshift(x, y)` beat `x * 2 ^ y` by 2.6x |
| Moving many parts means writing their CFrames | Parts that must move independently in physics: `BulkMoveTo` beat per-part `CFrame` writes | Parts that only follow a formula (a sea of parts, swaying props): write `Motor6D.Transform`; the write costs the same as a CFrame write (about 200 ns), but the engine applies all of them later in one parallel batch |
| `buffer` is fast | Compact storage, serialization, native code | Interpreted element access: 1.4x slower than a plain table |
| Generalized iteration is the fastest loop | Over an array that is full: 1.4x to 1.7x faster than `for i = 1, #t` | Over a table emptied with `table.clear` that once held 8,192 items: 37x slower than a fresh one, since it walks the old capacity |
| Time slicing with a time budget is safe | Work whose cost per item varies a lot | Cheap uniform items: checking `os.clock()` per item made the job 2.9x slower than a fixed count per frame |

## Reading the tools' verdicts

`lms compare` and `Bench.compare` both answer with one of three verdicts and a confidence.
- `SIGNIFICANTLY_FASTER`: at least 3% apart and at least 95% confident. In calibration, `lms` was right in 37 of 37 such cases.
- `PROBABLY_FASTER`: more likely than not (75% or more). Right about 88% of the time.
- `TIE`: the difference is within the error. Pick the more readable version.
`lms` predicts, so it can explain where the time goes, but it simulates the Roblox API and was calibrated on one CPU. `Bench` measures the real engine, but it's noisy and only reports time. Use `lms` to explore and `Bench` to settle close calls.

## References

- [tools.md](references/tools.md): running `lms` and `Bench`, writing a file `lms` can score.
- [time.md](references/time.md): frame budgets, doing less work, time slicing, precomputing at load.
- [data.md](references/data.md): data layout, allocation and the garbage collector.
- [roblox.md](references/roblox.md): the cost of the engine API, caching, Parallel Luau.
- [vm.md](references/vm.md): what the Luau compiler and VM do with your code.
- [cpu.md](references/cpu.md): branches, dependency chains, arithmetic forms, lookup tables.
- [optimizing.md](references/optimizing.md): the order of decisions, comparing designs before tuning one.
- [simulation.md](references/simulation.md): grass, foliage, particles, crowds: activity sets, update tiers, Actors, writing results to the engine.
- [spatial.md](references/spatial.md): grids, fields, signed distance functions, sorted orders, trees, culling.
- [numeric.md](references/numeric.md): integrators, springs, recurrences, approximations, deformation weights.
- [encoding.md](references/encoding.md): quantization, bit fields, buffers, network and saved data.
- [costs.md](references/costs.md): cost of the common bytecodes and API calls, in VM cycles.
- [solutions/INDEX.md](solutions/INDEX.md): the catalog of tested solutions (read it with `lms solutions`).
How each number and claim in these files was measured or checked, and how to measure your own, is in [METHODOLOGY.md](METHODOLOGY.md).