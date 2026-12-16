# Methodology

How the content of this skill was produced: where each kind of claim in the references and solutions comes from, how it was checked, what it cannot tell you, and how to make a new measurement that holds up.

## Three kinds of claim

Every statement in the references is one of these:
- Measured. A number with its conditions: "1.36 ms against 0.55 ms with 4 players", "37x slower". It was timed in Roblox Studio, either with the opcode harness or with `Bench`.
- Read from the source. How the compiler and VM behave: when a call is inlined, what `DUPCLOSURE` checks, how a table grows. It was read in the Luau 0.750 source (`Compiler/src/Compiler.cpp`, `VM/src/lvmexecute.cpp`, `ltable.cpp`, `lbuiltins.cpp`, `lgc.cpp`, `Common/include/Luau/Bytecode.h`), not taken from blog posts or forum answers.
- From the Roblox API reference. Engine behaviour that cannot be measured from Lua: thread safety labels, size limits, the deferred `Transform` batch, payload limits of remotes. Quoted or paraphrased from the reference pages.
Advice without one of these behind it was left out. Where something was not measured (phones, native code, Actor overhead, engine work in a running place), the references say so.

## The machine

- Roblox Studio on a Pentium G3250 (Haswell, 3.2 GHz, two cores), Windows, Edit mode.
- The interpreter. No `--!native`.
- Engine calls on Instances outside the DataModel. This captures the Lua side of each call. Work the engine does afterwards (physics, the spatial index, joint solving, replication, rendering, change events on parts in the Workspace) is not included.
- Unit: 1 VM cycle = one `LOADNIL`. Timed alone with the opcode harness, `LOADNIL` takes 1.25 ns on that machine, and that is the unit of [costs.md](references/costs.md). The harness reads every instruction about 11% higher than real code made of the same instructions runs, so `lms`, which predicts whole programs, converts cycles to time at 1.117 ns. Both numbers are kept in `tools/lms/data/model.json` (`loadnil_isolated_ns` and `unit_ns`).
So a number here is a good estimate of the Lua-side cost on a desktop CPU, and an order of magnitude elsewhere. Rankings between two versions travel better than absolute numbers, except under native code or on a very different CPU.

## The cost table

[costs.md](references/costs.md) was measured one instruction at a time. Each snippet was repeated many times inside a loop, the cost of the empty loop was subtracted, and the minimum of 15 trials was kept. The bytecode of every snippet was checked with the compiler, and every input was reassigned before the loop so the compiler could not fold it into a constant. Repeating the whole table gave a median difference of 1.3%. Measured again under Luau 0.750, the median instruction moved by 0.2%; the rows that did move (`CONCAT`, `GETIMPORT`, `ADDK`, generalized iteration over a hash part) were regenerated from the new runs. The Roblox API rows were measured the same way on detached Instances.

The table is generated from the measurements by a script, never edited by hand, so a number in it always matches a measurement. The scripts, the raw Studio results and the steps to recalibrate are in [tools/calibration](tools/calibration/README.md).

## The model behind lms

`lms` does not add up the table. Instructions overlap on a real CPU, and the sum is wrong exactly where two versions of the same code differ: chains of dependent operations, a value written and immediately read back, allocation, unpredictable branches. So `lms` runs the file in an instrumented Luau 0.750 VM, with the compiler and VM flags Roblox Studio turns on, which records how often each instruction ran, which branches were mispredicted, what was allocated and which engine calls were made, and feeds that to a small simulator of the interpreter: each opcode has an issue cost, a latency and a share of the division unit, inside a window of six instructions in flight, plus a stall when a value written in pieces is read whole right after.
- The simulator's parameters were fitted on 458 random instruction sequences and 73 structured tests measured in Studio.
- It was validated on code it was never fitted on: 40 realistic implementations in 15 groups of equivalent versions (the order inside a group was right for 94% of the pairs, median error 6%) and 22 Roblox cases using Instances, CFrames and attributes (91%, median error 9%).
- The verdict's uncertainty comes from the error of each cost category (VM work, stalls, calls, allocation, branches), with one multiplier calibrated on 63 measured pairs. Every pair it called `SIGNIFICANTLY_FASTER` was right.
- Both validation suites are run again against the built tool after every change to the model or the tool, including the changes made for this release.
- The fit and most validation timings date from Luau 0.743. Under 0.750, the first 11 validation cases (loops, powers, distances) were timed again: 2% slower on average, every group in the same order.
The model's known blind spots are listed in [tools.md](references/tools.md): no CPU cache, no native code, Roblox calls priced from detached measurements.

## How the references were written and checked

1. A question from real code (a grass system, a spatial query, a network packet), not from a list of tricks.
2. The candidate designs or forms written out and compared with `Bench` in Studio, at small and realistic sizes, in one run.
3. The mechanism looked up in the Luau source, so the reference can say why, and when the result would flip.
4. A second pass by another model, auditing every file for wrong claims. Each objection was checked against the source or measured again, then accepted or rejected with that evidence. Several claims were corrected this way (which functions are builtins, how a table's array part grows, when closures are shared); several objections were rejected because the source said otherwise.
5. Numbers that disagree between files are re-measured, not averaged. The joint `Transform` costs, for example, were measured a second time with the CFrames built beforehand, and the first figures were replaced.

## How the solutions were checked

Each solution in [solutions/](solutions/) has a test in `tools/lms/tests/` that `lms solutions check` runs on every change and with every new Luau version: it calls the solution's functions, compares them with a plain reference implementation or known values, and fails on any mismatch. The costs in a solution's header were measured once, with `lms` on the workload they name or with `Bench` in Studio, and say when they are from Studio. When a solution changes, `lms solutions check` must pass before it is published.

## Predict, then measure

Before running anything, estimate. Count items x operations x frequency with [costs.md](references/costs.md), or run `lms score`. The estimate tells you whether the code matters at all (its share of the frame) and what result to expect.

Then measure, and compare against the prediction. A measurement far from the estimate usually means the benchmark is wrong (constant folding, an impure environment, the GC, a different data shape), not that the model is. Find out which before reporting it.

## Rules for a benchmark

1. Compare versions in the same run. Times drift about 10% between Studio sessions and with whatever else the machine does. Ratios between candidates run side by side, in shuffled order, round after round, are stable. `Bench` does this; use it instead of writing a timing loop.
2. Test the decision you are making. Each candidate does the same work with the same data and differs only in the part under question. Keep the rest of the real loop in both versions: a change that wins alone can lose in context (`x // 1` against `math.floor`).
3. Use realistic sizes. Run at the size the game will reach, and at a small size too. Layout choices tie at 256 items and differ 3x to 7x at 65,536, because only the large size leaves the CPU cache.
4. Use realistic data. Branches depend on the data: random values mispredict, sorted ones do not, and a short repeated pattern is learned by the CPU. Tables created in one burst sit together in memory; in a long session they are scattered. Build the data the way the game does.
5. Keep inputs variable. A local that is never reassigned is a constant, and the compiler folds it (`local k = 2; x ^ k` becomes `x * x`). Read inputs from a table.
6. Keep the environment clean. Do not call `loadstring`, `getfenv` or `setfenv` in the chunk that defines or runs the candidates, and do not put candidates in code loaded by `loadstring`. Builtins lose their fast path (4 ns became 47 ns). Put `--!optimize 2` at the top so inlining and unrolling happen as in a live script.
7. Watch allocation. A candidate that allocates leaves collector work that can land in another candidate's time. `Bench` reports bytes per call; time allocating candidates alone as well, and remember that the real cost of garbage grows with the live data in the game.
8. Make each sample long enough. Samples under a millisecond measure the timer. `Bench` scales the repeat count so each sample takes about 2 ms.
9. Check the result is used. Luau does not remove unused computation the way C compilers do, but a candidate that skips work (an early `break`, a loop whose bound ended up 0) will look fast. Sum the results into a variable read afterwards.
10. Run in a local place when possible; not in a Team Create session with other people, and not in the user's working place without asking. Prefer detached Instances; do not change the DataModel unless the user agrees. This is optional, but keep in mind numbers can vary.

## Engine work that happens later

Some engine costs do not happen at the call. Setting `part.CFrame` in the Workspace updates physics and the spatial index immediately; setting `Motor6D.Transform` is applied later in one parallel batch; an `EditableMesh` change is uploaded when the frame renders; parenting an Instance triggers replication. A Lua-side timer sees only the call. To compare designs whose cost is in that later work, run them in a place that is playing, with the real number of objects, and compare frame times in the MicroProfiler (the Lua-side numbers are still useful as a lower bound).

## Reading a result

- `SIGNIFICANTLY_FASTER`: at least 3% apart with at least 95% confidence. Real.
- `PROBABLY_FASTER`: more likely than not. Re-run with more rounds if the decision matters.
- `TIE`: within the noise. Keep the more readable version.
Then ask whether it matters. A significant 10% gain on code that takes 0.01% of the frame changes nothing. Report the share of the frame next to every ratio.

## Profiling a real game

Benchmarks answer "which version is faster". Finding where a frame actually goes is a different job:
- MicroProfiler (Ctrl+F6 in a running game): the frame as a timeline, including engine work. Look for long bars and for spikes.
- Script Profiler: time per function, in Studio or on a live server.
- `debug.profilebegin("label")` and `debug.profileend()` around a section make it appear by name in the MicroProfiler.
- Test on the slowest device the game targets. A phone can be several times slower than a desktop, and it does not run native code unless it is Android.

## Reporting

When telling the user a result, include:
- The cost per call or per frame, and its share of the frame.
- The ratio between versions and the verdict with its confidence.
- The conditions: data size, data shape, client or server, interpreter or native.
- What was not measured: engine work deferred past the call, phones, native code.
One sentence each is enough. A recommendation without its conditions is how a trick that won in one place gets applied where it loses.

## Adding to the skill

- A new measurement is written down with its conditions (machine, mode, sizes, the exact code compared) before it goes into a reference.
- A reference states the conditions next to the number, and says when the result would flip.
- A change to the cost data regenerates [costs.md](references/costs.md) and is checked against both validation suites before it ships.
- After changing a solution, run `lms solutions check`.