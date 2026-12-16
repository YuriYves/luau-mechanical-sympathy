# Luau Mechanical Sympathy
[![Luau](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fflags.json&query=%24.meta.luau_tag&label=Luau&color=00A2FF&logo=luau&logoColor=white)](https://github.com/luau-lang/luau/releases) [![Roblox Studio](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fflags.json&query=%24.meta.studio_version&label=Roblox%20Studio&color=393B3D&logo=robloxstudio&logoColor=white)](https://create.roblox.com/docs/studio) [![Cost model](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fmodel.json&query=%24.meta.status&label=cost%20model&color=4C9A2A)](skills/luau-mechanical-sympathy/METHODOLOGY.md) [![lms](https://github.com/YuriYves/luau-mechanical-sympathy/actions/workflows/lms.yml/badge.svg)](https://github.com/YuriYves/luau-mechanical-sympathy/actions/workflows/lms.yml) [![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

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
| `references/` | Topic files: time budgets, data layout, engine API costs, VM, CPU, spatial structures, simulation, numerics, encoding, cost table |
| `solutions/` | Tested modules for common problems, each with when to use it, when not to, and what it costs |
| `tools/lms` | The cost predictor (C++, embeds Luau 0.750 and a Roblox mock) |
| `tools/Bench.luau` | A benchmark module for Studio |
| `tools/calibration` | The scripts and Studio measurements behind the cost model, and how to recalibrate it |

## Usage
`lms` runs a Luau file in an instrumented Luau VM and predicts its cost in Roblox, in *VM cycles* (we measure 1 cycle as the cost of `LOADNIL`, about 1.25 ns on the calibration machine). `lms score FILE --per N` gives the cost per call and its share of a frame. `lms compare A B` says whether one version is significantly faster, with a confidence. `Bench.luau` does the same comparison by timing the real code inside Roblox Studio.

`lms mcp` offers the same as an [MCP server](skills/luau-mechanical-sympathy/references/tools.md#as-an-mcp-server), so any agent that speaks MCP finds the tools by itself: the cost of each line, comparing two versions, what the compiler did, the solutions and the reference files.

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

## Contributions
The processing time for all instructions was based on my own processor (a *Intel(R) Pentium(R) CPU G3250 @ 3.20GHz*). For more precise values, the same methodology would need to be applied, in some consistent way, to other processors, in order to determine a median value (agreed upon by everyone).

Furthermore, none of the measured values were obtained using the directive to compile natively, since my processor does not support it.

**Contributions are highly welcome**, as are new approaches to the methodology.

Based on my initial idea and the overall concept, the Claude Opus 5.5 model with High capability was used to advance and speed up my research. The version in question that was worked on was Luau 0.743 (since updated to 0.750), but it would still be necessary to think of a better way to approach this skill, given that Luau evolves quickly, and some instructions may become outdated faster than others.

Currently, the solutions in the solutions folder were generated by Opus 5.5. I won't go into details about how I would expect it to work, but these solutions serve as a "compiler" for the agent (that was the idea), so that it can find the solution and embed it into the code being developed. Contributions to the solutions are also welcome.

Finally, this project isn't even ready to begin with. There's a lot to improve. What I wanted was to make my agent think the same way I do, and I came up with this idea.

## Ports

| Project | Language | Repository | Maintainer |
|---|---|---|---|
| Mechanical Sympathy for roblox-ts | TypeScript | [rbxts-mechanical-sympathy](https://github.com/oieusounetin/rbxts-mechanical-sympathy) | oieusounetin |
> Ports and adaptations of Luau Mechanical Sympathy. These projects may have different implementations, features and compatibility requirements.

## License
This is licensed under the MIT License.
