# Tools

## lms

`lms` compiles a Luau file with the Roblox compiler settings (O2, Roblox vector library), runs it in an instrumented Luau 0.750 VM with the flags Roblox Studio turns on, and prices every executed instruction with costs measured in Studio. It also counts the things bytecode does not show: allocations, mispredicted branches, `__index` lookups, numeric keys that fall into the hash part, calls into the Roblox API. It needs no Roblox, Luau or Python installation.
```
lms static PATH        likely slow patterns, leaks and mistakes in a file or a folder, without running it (see below)
lms score FILE...      cost, hottest lines, flags; several files are ranked
lms compare A B        cost of both and a verdict with a confidence
lms stockfish FILE     search for a faster version that leaves the same results (see below)
lms try ...            price several ways to write the same thing in one run (see below)
lms bytecode FILE      bytecode per source line with execution counts
lms remarks FILE       the source with the compiler's notes: inlined calls, unrolled loops, builtins
lms trace FILE         per-instruction execution facts as JSON
lms solutions ...      the skill's catalog of tested solutions (see below)
lms flags              the Luau flags lms sets, with where each value was read
lms --version          lms, the Luau it runs, and the Luau the model was calibrated on
lms mcp                serve these tools to an agent over MCP (see below)
lms update             bring this copy of the skill up to the latest on GitHub and rebuild lms
lms build              time a few benchmarks here and predict Roblox on this computer from then on
```
Useful options:
- `--per N`: the file calls the code under test N times. The report then gives the cost per call and its share of a frame. This is the quickest way to answer "is this worth optimizing at all".
- `--hz H`: frame rate for that share (default 60).
- `--json`: machine-readable output. It includes a `provenance` object with the same versions as `--version`, `tags_behind` and `warnings`.
- `--plain`: plain Luau, without the Roblox globals.
- `--nogc`: price allocation as a short benchmark sees it, without the collector's later work.
- `--static --trip N`: do not run the file and assume every loop runs N times. Much less accurate. Use it only when the code cannot run even with the mock.

### As an MCP server

`lms mcp` serves the same analysis over MCP, so an agent sees the tools in its list and sends code as text, without writing files first. How to install it is in the repository's [README](https://github.com/YuriYves/luau-mechanical-sympathy#installation).
| Tool | What it answers |
| :-- | :-- |
| `lms_static` | what in a file or a whole project is likely to be slow, to leak or to be wrong, how often each place runs, and which functions run every frame |
| `lms_score` | what each line costs per run, how often it ran, its share of the total; allocations, mispredictions, engine calls; which functions never ran |
| `lms_compare` | which of two versions is faster, how sure that is, and where the difference comes from |
| `lms_stockfish` | a faster version of the code, as a diff, with the rule, the cost before and after, the confidence and the assumptions of each change |
| `lms_try` | which of many ways to write an expression is cheapest and where their results differ, or every combination of your alternatives inside real code |
| `lms_compiler` | the cost Luau's compiler gives each function, what it inlined, unrolled or made a builtin, and why not; bytecode on request |
| `lms_solutions` | the catalog: search by words, read one by id |
| `lms_reference` | these reference files: a topic, or the lines that match a text |

Answers come as JSON that follows the schema each tool declares, and as text for clients that do not read JSON. A whole document (a solution, a reference file) comes only as text.

The solutions and the reference files are also resources: `lms://solutions/ID` and `lms://reference/TOPIC`, with `guide` for SKILL.md and `methodology`. Not every client lets the agent read resources by itself, so the two tools above stay.

The prompts are ways of working that the user starts: `optimize` (is it worth it, other designs, proof of the gain), `line_costs` (explain the cost of each line), `design` (choose a design within a budget before writing code) and `review` (report only what the numbers support). Each takes the code or the problem, and how often it runs. In Claude Code they are slash commands.

`lms_score` and `lms_compare` take the code under test and the workload apart. The workload (`run`) goes after the code in the same scope, so it sees the code's locals; when the code is a ModuleScript, `run` gets what it returns as `module`. Code stops after 10 seconds or 1 GB.

The server speaks MCP 2026-07-28 and the revisions before it that start with `initialize`. `python tools/lms/test_mcp.py` checks both, `test_static.py` checks the rules of `lms static`, and `test_stockfish.py` checks the search.

The compiler's costs are not times. They count roughly one unit per instruction, and Luau uses them only to decide what to inline and unroll. `lms` reads them from the bytecode to explain those decisions; the times come from the measured model.

### Finding slow patterns in a project

`lms static PATH` reads a file or every Luau file of a folder, without running them. The other commands need a workload and judge one piece of code; this one tells you where to look.
```
lms static src                             errors and warnings, worst first
lms static src --level info                also what is small or only sometimes true
lms static src --only memory,network       some categories or rules (--skip leaves them out)
lms static src --items 500                 the size of loops whose length is not written in the code (100)
lms static src --fail-on error             exit with 1, for CI
lms static rules [RULE]                    every rule: why it matters and what to do
```
A finding looks like this:
```
Enemies.luau:23:20 warning [lookup-often] `Enemy.Model:FindFirstChild("Humanoid")` asks the engine on every turn of the loop at line 21
    every frame, in a loop; about 23 us per frame with 100 items (0.1% of it); from Heartbeat at line 33
```
The second line is what decides the level. `lms static` starts from what makes code run (frame signals, input and property changes, remotes, players joining, loops that wait) and follows the calls through functions and `require`d files, counting the loops on the way. Then it prices the finding with the cost model.

| Level | Meaning |
| :-- | :-- |
| `error` | It fails, loses data, or grows without limit |
| `warning` (default) | It costs at least 0.1% of a frame in code that runs every frame, 0.1 ms in a function whose caller it does not know, 0.5 ms on an event; or it is a likely leak or mistake |
| `info` | Small, only under some condition, or only while the script loads |

| Category | What its rules look for |
| :-- | :-- |
| `complexity` | items against items, searches and shifts inside loops, text joined piece by piece, sorting again every frame, recursion that repeats itself |
| `engine` | lookups, property reads, lists of instances, spatial queries, instances and tweens made in hot code, parts moved one by one |
| `frame` | waits, prints, JSON, closures, tables and text keys in code that runs every frame |
| `network` | messages every frame or once per player, `InvokeClient`, web and data store requests inside loops, tables that a client can fill |
| `memory` | connections, threads, bindings and per-player entries that nothing removes |
| `api` | deprecated members, removing from a table while walking it, data store calls without `pcall` or that overwrite each other, results thrown away |
| `compiler` | `getfenv` and replaced builtins, which turn off the fast paths of the VM, and variables without `local` |

After the findings comes the list of functions that run every frame. Those are the ones to give to `lms score` and `lms stockfish`, with a workload. Many rules also name the solution or the reference file to read next.

To silence a finding that you checked, write `-- lms-ignore: rule` on its line, or alone on the line above. `-- lms-ignore-file: rule` covers the file, and without a rule both cover every rule. Folders of packages (`Packages`, `_Index`, `node_modules`), tests (`.spec`, `.test`, `.story`) and definition files are skipped.

What to keep in mind:
- It guesses. It does not know the types of your values, how many items there are, or calls made through tables it cannot follow. Read the code before you repeat a finding, and give `--items` the real number when you know it.
- The costs of calls into the engine and of allocations come from the measured model. Three prices are estimates, not measurements: 2 ns per element walked by a search or a shift, 60 ns per comparison of a sort, and 30 ns per distance test.
- "Nothing removes it" means nothing in the same file. A table that another module clears is reported if the code does not show it being passed around.
- It does not repeat Luau's own linter, which Studio and luau-lsp already run.
- Names of deprecated members, and of methods that wait, come from Roblox's API dump, through [Roblox-Client-Tracker](https://github.com/MaximumADHD/Roblox-Client-Tracker). `python tools/lms/update_api.py` writes `data/api.json` again for a new Studio version.

The idea comes from [luau-perf](https://codeberg.org/rresident/luau-perf) (MIT), a performance linter for Luau with about 260 rules and automatic fixes. No code was taken from it. It judges each pattern by itself and covers more of them; `lms static` has fewer rules, and spends its effort on how often the code runs and what that costs. They work well together.

### Searching for a faster version

`lms stockfish FILE` is named after the chess engine because it works like one. The position is the program, the moves are small rewrites, and the cost model says who is ahead. It runs every move alone, plays the ones that pay from best to worst, tries the gains that are too small to count alone all at once, looks one move further after a move that pays nothing, and starts again until nothing helps. If the budget ends first, you get the best version found so far and `complete: false`.

After each move it runs the program and compares what it leaves behind: what it printed and returned, and the final value of its top-level locals and globals. A version that fails or leaves another result is thrown out, and the answer says why. So the workload matters twice. It gives the costs their weights, and it is the only test of the rewrite: give it the sizes, the odd values and the empty lists that the real callers have, and make it keep or print what the code computes.
```
lms stockfish enemies.luau --run enemies_run.luau
lms stockfish enemies.luau --run enemies_run.luau --level safe --write
lms stockfish enemies.luau --swap 'dist < r => dist * dist < r * r | near(dist, r)'
```
| Level | What it may change |
| :-- | :-- |
| `safe` | Only what follows from the source itself (types it can prove, loops whose body is all in view). Every value must come out with the same digits |
| `balanced` (default) | Also what rests on an assumption it can name, such as "`enemies` is an array without holes". `-0` counts as `0` |
| `aggressive` | Also changes that round differently (up to 1 part in 100,000) or run conditions in another order |

Every change carries its `rule`, `before_cost`, `after_cost` (with `_ns` in the JSON), `confidence` and `assumptions`. The workload can only show that an assumption held this time. Whether it always holds is for the reviewer to check.

`--budget N` limits the programs it runs (300) and `--time S` the seconds (30). Most functions need fewer than 60 runs and a few seconds. A second search of a complete answer, with the same workload, level and alternatives, changes nothing.

Your own ideas can join the search: `--swap 'OLD => NEW | NEW'`, or `alternatives` over MCP. They face the same test as the built-in rules and combine with them. Nothing proves them beyond that test, so they are marked `unproven` at every level: `d < r * r` in place of `math.sqrt(d) < r` passes any workload where `r` is positive, and is wrong for a negative one. Under "for you to decide" it lists what it will not do by itself: functions the compiler did not inline, loops over pairs that a grid would shorten, engine calls that a cache would save, and the solution that covers each.

`lms try` answers "which of these is cheapest" for as many forms as you like:
```
lms try 'math.floor(x)' 'x // 1' 'x - x % 1' --with x=number

      3.7 ns  math.floor(x)
      4.7 ns  x // 1
      8.1 ns  x - x % 1   differs at the edges (x = inf: nan, not inf; x = -inf: nan, not -inf)
```
`--with` says what a variable holds: `number`, `positive`, `integer`, `index`, `unit`, `string`, `vector`, `boolean`, or Luau code for an array of values. Results are compared on 256 ordinary values and on edge cases such as `-0`, NaN and infinity. An expression alone is not the same as one inside a loop, so for a close call use `lms try FILE --swap ... --swap ...`, which runs every combination of the alternatives inside the real code. Over MCP, one `lms_try` call takes several `questions`.

Two limits to remember. The search sees what the model sees, so cache effects and native code are outside it. And it only knows small moves: a version with a better design beats whatever it finds in the old one.

### Writing a file lms can score

`lms` runs the file, so the file has to do the work you want priced, with data shaped like the real data. A function definition alone costs almost nothing.
```lua
local function step(positions, velocities, dt)
	for i, p in positions do
		positions[i] = p + velocities[i] * dt
	end
end

local positions, velocities = table.create(500), table.create(500)
for i = 1, 500 do
	positions[i] = vector.create(i, 0, 0)
	velocities[i] = vector.create(0, 1, 0)
end

local frameTimes = table.create(60, 1 / 60) -- read from a table so dt stays a variable

for frame = 1, 60 do
	step(positions, velocities, frameTimes[frame])
end
```
Then `lms score step.luau --per 60` reports the cost of one `step` call. To compare two versions, make two files that differ only in the code under test and run `lms compare a.luau b.luau`.

`step` is a local function, so at level 2 the compiler inlines it into the loop, exactly as it would in the game. Passing `1 / 60` as a literal would also let the compiler fold `dt` into a constant, which the real code would not get.

A file can `require("./Other")` another file by a path relative to itself, with or without `.luau`. The required module's lines show up in the report as `Other.luau:N`, so the hottest lines point into the module.

Setup code is priced too. Keep it small next to the workload, or run the workload enough times that setup does not matter, or use `--per` with a large N.

`game`, `workspace`, `Instance`, services, `CFrame`, `Vector3`, `Color3`, `Enum`, `task`, `Random` and `SharedTable` are mocked. Instances work detached from the DataModel: properties, children, attributes, `FindFirstChild`, signals (which never fire). API calls are priced from Studio measurements, and the mock's own Lua code is not counted.

### Limits

- It models the interpreter. `--!native` code is not modeled.
- The model is calibrated on one Luau release. When lms runs a newer one, or the model is marked anything but `calibrated`, it prints a warning (and fills `warnings` in `--json`); `lms update` brings a newer model when the repository has one. Rankings between versions of the same code usually survive a few releases; absolute times are approximate until the model is recalibrated.
- Costs were measured on a Haswell Pentium in Studio. On other desktop CPUs the absolute numbers shift and the ranking of versions mostly holds; `lms build` measures the shift for this computer. On phones, and under native code, rankings can change; confirm there when it matters.
- It prices instructions; it does not model the CPU cache. Layout effects that only appear when data outgrows the cache (SoA against AoS at 65,536 entities) need `Bench`.
- String building (`..`, `string.format`, interpolation, `table.concat`) is priced by the length of the result, the number of pieces and the numbers converted. On 19 loops left out of the fit the median error is 7%, and the worst three are off by 15 to 31%. Other string functions (`gsub`, `find`, `split`) get a flat price per call, whatever the length. `--static` assumes 16-byte results without numbers.
- API members that were never measured get an average price. Physics, replication, rendering and property-changed events are not simulated.
- `SharedTable` runs as a plain table, so its real cost (11x a plain table per read, 27x per write) is not in the model. `Random` methods are priced as generic engine calls.
- Allocation and GC cost carry about ±30% error for short-lived garbage. The collector's real cost also grows with the amount of live data it traces, which a small test file does not have.

### Keeping lms current

`lms update` replaces this copy of the skill with the latest one on GitHub and rebuilds lms. The model, the Studio flags, the Luau version, the references and the solutions only make sense together, so they move together, as the repository tested them; files the repository ignores (the build, the Luau checkout) stay. It downloads through git, which checks every file against its hash. `lms update --check` shows the versions on both sides and the files that would change, without touching anything. In a git checkout of the repository it only reports: use `git pull` there. A new Luau version recompiles Luau from scratch, which takes a few minutes.

Opcode and builtin names come from the Luau checkout at build time, so a new Luau release builds without code changes. Builtins are priced by name, so renumbering them keeps their costs; opcodes the model has never seen get a generic cost.

The Luau flags live in `data/flags.json`. `update_flags.sh` regenerates it from Roblox's public client settings and rebuilds lms. That endpoint only lists the flags Roblox overrides, and it has disagreed with Studio (it reported `LuauOptimizeExportTable` off while Studio had it on), so values read inside Studio win: `lms flags --studio-script` prints a one-line snippet for the command bar, and `./update_flags.sh dump.json` merges its output. A value read in Studio is kept until a newer dump replaces it.

A copy installed from a release has no need for a compiler, so update it the same way: `claude plugin update` for the plugin, the new zip for the others. `lms update` there fetches the files and then needs the build tools for lms itself.

To publish a release, raise the version in `CMakeLists.txt`, and in `.claude-plugin/plugin.json` both `version` and the address of the server, and push to `main`. The `lms` workflow builds it, installs it on the three systems, and publishes it. Until it finishes, about ten minutes later, a new install of the plugin gets the skill without the server.

### Other computers

`lms build` times 17 anchors, benchmarks built like real code, with the open-source Luau that lms runs, and compares them with the same run on the calibration machine. It fits one factor per kind of work (VM work, allocation, string building, and table indexing and calls, which the model mostly folds into VM work), pulled toward a common factor so that a group few anchors exercise cannot run away. The result goes to `build/profile.json`, and every prediction uses it from then on; `--version` says so, `--reference` ignores it, `lms build --remove` deletes it. It takes a few seconds.

What it found on four GitHub runners (the `lms` workflow runs it on each push): the common factor was 0.52 to 0.71 against the calibration machine, and string building ran slower than that on every one (factor 0.76 to 0.99): it is bound by memory more than by the core. With its own factor, the string anchors are predicted within 4.5 to 11% at the median, against 29 to 53% with the common factor alone, and all anchors within 2.6 to 6.2%, with the worst one off by 13 to 24%. The deviations follow the CPU more than the compiler: two AMD runners, one built with gcc and one with clang, moved the anchors the same way (Spearman 0.96). On another computer, expect rankings between versions closer than about 10% to change.

On the calibration machine, lms (MSYS2 gcc) and Studio agree within about 10% on VM work, Studio allocates 1.3 to 2.8 times slower, and lms runs `%` and `//` up to twice as slowly because gcc calls `floor()` for them. The anchors avoid those operators, and the factors are ratios between two runs of lms, so those differences cancel.

Recalibrating the costs themselves needs Studio; `tools/calibration/README.md` has the steps. After a Luau release without new opcodes, the anchors are enough: `lms anchors studio` prints a script for the command bar, and `lms anchors fit` turns what it prints into factors for the model.

## Solutions

`solutions/` holds short tested functions for problems that come up again and again: activity lists, spatial queries, springs, time slicing, packing state for the network, grass. Each solution is one Luau file: a header that says what it is for, when to avoid it, what it costs and how to call it, then the functions, to copy into the script that uses them.
```
lms solutions list [WORDS...]      every solution, or those whose id, title, summary or tags match all the words
lms solutions list --tag TAG       only solutions with that tag
lms solutions get ID               when to use it, what it costs, an example and the code
lms solutions get ID --code        only the code, ready to paste
lms solutions get ID --doc         only the explanation and the example
lms solutions check                validate every solution and run its test
lms solutions index                rewrite solutions/INDEX.md from the headers
```
`--json` works with `list` and `get`. `get` with an unknown id suggests the closest ones.

`--sync` makes `list` and `get` read the latest version from the GitHub repository instead of this copy. The first run makes a small sparse clone next to `lms` (only the `solutions` folder); later runs fetch the newest commit. `list --sync` marks each solution `[new]` when only the repository has it and `[changed]` when its file differs from this copy, and names those only this copy has. `--repo URL` points at a fork. Use it when the local skill may be old; without network access, leave it out.

`grass-chunk` calls functions of `influence-field` and `spring-bank`. `get` puts their code first, so what it prints is complete.

### Adding a solution

A solution is `solutions/ID.luau`. It starts with a `--[[ ]]` header of `key: value` lines, one line each:
- `title`, `summary` and `tags` (separated by commas), which `list` and the index show;
- `use` and `avoid`: the cases it is for, and the ones where something else is better, with that something named;
- `cost`: the number, the size of the workload and what it was compared with. It comes from `lms` or from Studio, and says when it is from Studio;
- `notes` (optional): what the reader needs to change it safely;
- `needs` (optional): other solutions whose functions it calls, and `see` (optional): reference files it relies on;
- `example`: the calls in context, on the lines below, indented once more.

The code after the header is only what gets pasted: plain functions over arrays, without a module table, a return or a workload. Keep it as short as the problem allows.

The test is `tools/lms/tests/ID.luau`. `lms solutions check` runs it right after the code of the solution, in the same chunk, so it calls the functions as a script that pasted them would. It must fail with an error when the code is wrong: compare with a plain version or with known values. It runs with the Roblox mock, so Instance code needs a stand-in for what the mock lacks.

Then run `lms solutions index` and `lms solutions check`. `check` fails on a missing or unknown key, a `see` or `needs` that names nothing, an example that does not compile, a missing or failing test, and an `INDEX.md` that is out of date.

## Bench

`tools/Bench.luau` measures real code in Studio. Load it as a ModuleScript and `require` it. From the Command Bar or the Studio MCP `execute_luau` tool, you can instead load its source with `loadstring` once, store it in `_G`, and run the candidates from a separate chunk (see below for why).
```lua
local Bench = require(path.to.Bench)

local data = table.create(64)
for i = 1, 64 do data[i] = i * 0.37 end

Bench.print(Bench.compare({
	Numeric = function(Count)
		for _ = 1, Count do
			local s = 0
			for i = 1, #data do s += data[i] end
		end
	end,
	Generalized = function(Count)
		for _ = 1, Count do
			local s = 0
			for _, v in data do s += v end
		end
	end,
}))
```
Each candidate receives a count and must repeat its work that many times. Bench picks the count so one sample takes about 2 ms. It then runs the candidates in shuffled order for 31 rounds and judges each pair by the median ratio, with a bootstrap for the confidence.

Options go in a second table: `Rounds`, `TargetSeconds`, `Resamples`, `Yield` (wait a frame between rounds, default true), `FrameHz`, `Seed`.

Things to keep in mind:
- Run it in a local place, not in a Team Create session with other people, and not in a place where the user is working on something heavy.
- A candidate that allocates leaves work for the collector, and that work can land in another candidate's timing. The report notes when a candidate allocates. Confirm such results in a separate run.
- Locals that are never reassigned are constants to the compiler. A "dynamic" value written as `local k = 2` will be folded. Read inputs from a table to keep them dynamic.
- Never define or run candidates in a chunk that calls `loadstring`, `getfenv` or `setfenv`, and never put candidates inside code loaded by `loadstring`. Any of these marks the environment impure, and builtins lose their fast path: `math.abs` went from 4 ns to 47 ns per call. Bench itself may live in a `loadstring` chunk, since only the candidates are timed.
- Code typed into the Command Bar or `execute_luau` may compile at a lower optimization level than a live script. Put `--!optimize 2` at the top when inlining or unrolling is part of what you test.
- Instances outside the DataModel measure the Lua side of an engine call. Work the engine does later (physics, joint updates, replication, rendering) is not in the number; check it with the MicroProfiler in a running place.
- Studio's speed drifts by about 10% between sessions. Compare ratios inside one run, not times across runs.