# Luau Mechanical Sympathy
[![Luau](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fflags.json&query=%24.meta.luau_tag&label=Luau&color=00A2FF&logo=luau&logoColor=white)](https://github.com/luau-lang/luau/releases) [![Roblox Studio](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fflags.json&query=%24.meta.studio_version&label=Roblox%20Studio&color=393B3D&logo=robloxstudio&logoColor=white)](https://create.roblox.com/docs/studio) [![Version](https://img.shields.io/github/v/release/YuriYves/luau-mechanical-sympathy?label=version&color=8A2BE2)](https://github.com/YuriYves/luau-mechanical-sympathy/releases/latest) [![Cost model](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2FYuriYves%2Fluau-mechanical-sympathy%2Fmain%2Fskills%2Fluau-mechanical-sympathy%2Ftools%2Flms%2Fdata%2Fmodel.json&query=%24.meta.status&label=cost%20model&color=4C9A2A)](skills/luau-mechanical-sympathy/METHODOLOGY.md) [![lms](https://github.com/YuriYves/luau-mechanical-sympathy/actions/workflows/lms.yml/badge.svg)](https://github.com/YuriYves/luau-mechanical-sympathy/actions/workflows/lms.yml) [![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

A skill for agents designed for optimization.

It teaches an agent when Roblox Luau code is worth making faster, which change will help in that context, and how sure it can be that one version beats another. It comes with a cost model calibrated in Roblox Studio, two tools that use it, and a catalog of tested solutions.

> [!NOTE]
> How every number in the skill was measured or checked, how the cost model was fitted and validated, and how to measure your own code are in [`METHODOLOGY.md`](skills/luau-mechanical-sympathy/METHODOLOGY.md).

## Installation
There are two parts: the skill, which teaches the agent when and how to optimize, and an MCP server (`lms`), which gives it the tools. Every way below installs both, except the one for the Claude Desktop chat.

### Claude Code
In the terminal, in VS Code or in the Code tab of Claude Desktop:
```
/plugin install luau-mechanical-sympathy --marketplace YuriYves/luau-mechanical-sympathy
```
This installs the skill and downloads the server for Windows, macOS or Linux, with nothing to compile. Run `/reload-plugins` or start a new session, and `/mcp` should list `lms`. Before Claude Code 2.1.275, use two commands:
```
/plugin marketplace add YuriYves/luau-mechanical-sympathy
/plugin install luau-mechanical-sympathy@luau-mechanical-sympathy
```
To update it later, run `/plugin marketplace update luau-mechanical-sympathy` in a session, so that Claude Code sees the new version, and then update it on the plugin's page. In the terminal, `claude plugin update luau-mechanical-sympathy@luau-mechanical-sympathy` does both.

### Claude Desktop (chat)
Download `luau-mechanical-sympathy.mcpb` from the [latest release](https://github.com/YuriYves/luau-mechanical-sympathy/releases/latest) and open it with Claude Desktop. It brings the server with its tools, the solutions and the reference files.

### Codex, Cursor and other agents
1. Download the zip for your system from the [latest release](https://github.com/YuriYves/luau-mechanical-sympathy/releases/latest) and extract it in your agent's skills folder. `lms` is already built inside it.
2. Register the server in your agent's MCP settings, with the full path of the folder you extracted (`lms.exe` on Windows):
```json
{"mcpServers": {"lms": {"command": "/path/to/luau-mechanical-sympathy/tools/lms/build/lms", "args": ["mcp"]}}}
```
In Codex, `codex mcp add lms -- /path/to/luau-mechanical-sympathy/tools/lms/build/lms mcp` does the same.

The binaries are not signed. If macOS blocks `lms`, run `xattr -dr com.apple.quarantine luau-mechanical-sympathy` in the folder where you extracted it.

### From source
Copy `skills/luau-mechanical-sympathy` into your agent's skills folder and run `tools/lms/build.sh` (git, CMake, Ninja and a C++17 compiler are needed). Then register the server as above.

## What's inside

| Path | What it is |
| :-- | :-- |
| `SKILL.md` | The entry point is how to decide whether code is hot, the order of decisions, results that flip with context |
| `METHODOLOGY.md` | How the skill was measured and checked, and the rules for benchmarking |
| `references/` | Topic files: time budgets, data layout, engine API costs, VM, CPU, spatial structures, simulation, numerics, encoding, cost table |
| `solutions/` | Short tested functions for common problems, each with when to use it, when to avoid it, and what it costs |
| `tools/lms` | The cost predictor (C++, embeds Luau 0.750 and a Roblox mock) |
| `tools/Bench.luau` | A benchmark module for Studio |
| `tools/calibration` | The scripts and Studio measurements behind the cost model, and how to recalibrate it |

## Usage
`lms` runs a Luau file in an instrumented Luau VM and predicts its cost in Roblox, in *VM cycles* (we measure 1 cycle as the cost of `LOADNIL`, about 1.25 ns on the calibration machine). `lms score FILE --per N` gives the cost per call and its share of a frame. `lms compare A B` says whether one version is significantly faster, with a confidence. `Bench.luau` does the same comparison by timing the real code inside Roblox Studio.

As an [MCP server](skills/luau-mechanical-sympathy/references/tools.md#as-an-mcp-server) (`lms mcp`), the agent finds all of this by itself:
- Tools, which answer in JSON: `lms_static` (finds slow patterns and leaks in a whole project, without running it), `lms_score` (the cost of each line), `lms_compare`, `lms_stockfish` (searches for a faster version), `lms_try` (prices many ways to write one thing), `lms_compiler` (what Luau inlined, unrolled or made a builtin), `lms_solutions` and `lms_reference`.
- Resources: every solution and reference file, such as `lms://solutions/sdf` and `lms://reference/costs`.
- Prompts, which you start yourself (in Claude Code they are slash commands): `optimize`, `line_costs`, `design` and `review`.

### Static
`lms static PATH` reads a file or a whole project without running it and lists what is likely to be slow, to leak or to be wrong, with the place in the code. It is the first step, and the other tools measure what it points at.
```
lms static src
lms static src --items 500 --only complexity,memory
lms static rules
```
It has 58 rules: loops that grow with the square of the items, engine calls, allocations, remotes and waits in code that runs every frame, connections, threads and tables that only grow, data store mistakes, deprecated API. What each one is worth depends on where the code runs. `lms static` follows the calls from each signal (`Heartbeat`, `PlayerAdded`, a remote) through functions and `require`d files, and prices what it finds with the same cost model, so the same line can be a warning in a loop on Heartbeat and nothing at all when the script loads. Details are in [`tools.md`](skills/luau-mechanical-sympathy/references/tools.md#finding-slow-patterns-in-a-project).

The idea of a performance linter for Luau comes from [luau-perf](https://codeberg.org/rresident/luau-perf), by resident, which has many more rules, can fix some of them by itself, and works well next to this one.

### Stockfish
`lms stockfish FILE` looks for a faster version of a file the way a chess engine looks for a move. It knows about 30 small rewrites (walk the values of an array, hoist a read out of a loop, join strings once), plays them alone and combined, and runs the program after each one. A change stays only when the predicted cost goes down and the program leaves the same results. It stops when nothing in reach helps, so running it on its own answer changes nothing.
```
lms stockfish FILE --run WORKLOAD --level safe|balanced|aggressive
lms try 'math.floor(x)' 'x // 1' 'x - x % 1' --with x=number
```
Each change comes with its rule, its cost before and after, a confidence and what it assumes about the code. The review is left to the agent, and so are the changes that need judgment, such as inlining a function or choosing another design. Details are in [`tools.md`](skills/luau-mechanical-sympathy/references/tools.md#searching-for-a-faster-version).

## Solutions
`solutions/` is a catalog of short functions for problems that come up again and again in Roblox performance work: sparse sets for activity lists, a spatial hash grid, an influence field, a bank of damped springs solved in closed form, time slicer, priority queue for update scheduling, signed distance functions, Motor6D-driven parts, batched EditableMesh writes, network snapshots packed into buffers, directions packed in 4 bytes, and interactive grass chunk built from several of them.

Each solution is one file: what it is for, when to avoid it, what it costs, an example, and the functions to copy into the script that needs them. The tests are kept apart, in `tools/lms/tests`, and run with every new Luau version. The agent reads the solutions through `lms` instead of opening files one by one:
```
lms solutions list [WORDS...]   list every solution, or those matching the words
lms solutions get ID            explanation, example and code
lms solutions get ID --code     only the code
lms solutions get ID --doc      only the explanation
lms solutions list --sync       the latest catalog from this repository, marking new and changed solutions
lms solutions check             validate every solution and run its test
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