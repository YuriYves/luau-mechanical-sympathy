# Luau Mechanical Sympathy
A skill for agents designed for optimization.

It teaches an agent when Roblox Luau code is worth making faster, which change will help in that context, and how sure it can be that one version beats another. It comes with a cost model calibrated in Roblox Studio, two tools that use it, and a catalog of tested solutions.

> [!NOTE]
> How every number in the skill was measured or checked, how the cost model was fitted and validated, and how to measure your own code are in [`METHODOLOGY.md`](skills/luau-mechanical-sympathy/METHODOLOGY.md).

## Installation
Copy `skills/luau-mechanical-sympathy` into your agent's skills folder. The first time the skill runs, the agent builds the `lms` tool with `tools/lms/build.sh` (git, CMake, Ninja and a C++17 compiler are needed).

## What's inside

| Path | What it is |
| :-- | :-- |
| `SKILL.md` | The entry point is how to decide whether code is hot, the order of decisions, results that flip with context |
| `METHODOLOGY.md` | How the skill was measured and checked, and the rules for benchmarking |
| `references/` | Topic files: time budgets, data layout, engine API costs, VM, CPU, spatial structures, simulation, numerics, encoding, the cost table |
| `solutions/` | Tested modules for common problems, each with when to use it, when not to, and what it costs |
| `tools/lms` | The cost predictor (C++, embeds Luau 0.743 and a Roblox mock) |
| `tools/Bench.luau` | A benchmark module for Studio |

## Usage
`lms` runs a Luau file in an instrumented Luau VM and predicts its cost in Roblox, in *VM cycles* (we measure 1 cycle as the cost of `LOADNIL`, about 1.2 ns on the calibration machine). `lms score FILE --per N` gives the cost per call and its share of a frame. `lms compare A B` says whether one version is significantly faster, with a confidence. `Bench.luau` does the same comparison by timing the real code inside Roblox Studio.

## Solutions
`solutions/` is a catalog of modules for problems that come up again and again in Roblox performance work: sparse sets for activity lists, a spatial hash grid, an influence field, a bank of damped springs solved in closed form, time slicer, priority queue for update scheduling, signed distance functions, Motor6D-driven parts, batched EditableMesh writes, network snapshots packed into buffers, and interactive grass chunk built from several of them.

Each solution is a folder with the module, a `SOLUTION.md`, a test, and usually a benchmark. The agent reads them through `lms` instead of opening files one by one:
```
lms solutions list [WORDS...]   list every solution, or those matching the words
lms solutions get ID            explanation and source
lms solutions get ID --code     only the source
lms solutions get ID --doc      only the explanation
lms solutions list --sync       the latest catalog from this repository, marking new and changed solutions
lms solutions check             validate every solution and run its tests and benchmarks
lms solutions index             regenerate solutions/INDEX.md
```
`--sync` keeps a small sparse clone of this repository's `solutions` folder next to `lms`, so an installed copy of the skill can use solutions added after it was installed. To add a solution, follow the format in [`references/tools.md`](skills/luau-mechanical-sympathy/references/tools.md#adding-a-solution) and run `lms solutions check` before committing.

## License
This is licensed under the MIT License.