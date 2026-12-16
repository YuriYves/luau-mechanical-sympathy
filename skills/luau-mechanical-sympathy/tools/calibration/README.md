# Calibration

The scripts that turn Roblox Studio measurements into `lms/data/model.json` and `references/costs.md`, and check `lms` against code timed in Studio. They are for maintaining the skill; using it needs none of this.

They need Python 3 with NumPy, and a built `lms` (`../lms/build.sh`), which they use to trace what each test executes and to score the validation suites.

## A new Luau release

The workflow in `.github/workflows/luau-update.yml` does the first pass every day. It reads Studio's version from Roblox's public endpoint and, once luau-lang/luau has tagged that release, moves `LUAU_TAG`, refreshes the flags, rebuilds `lms`, marks the model provisional and runs `release.py report`: opcodes and builtins added or removed, opcodes without a cost, the solution tests and both validation suites against `data/baseline.json`. The result is a draft pull request, labelled `needs-calibration` when something points to a cost change. A flag that changes value opens one too. For it to open pull requests, the repository must allow it (Settings, Actions, General, "Allow GitHub Actions to create and approve pull requests").

Most releases need no recalibration: `lms` takes opcode and builtin names from the Luau it is built with, and `../lms/update_flags.sh` refreshes the Studio flags. By hand, move `LUAU_TAG` in `../lms/build.sh`, rebuild, and run `python validate.py`. If the orderings hold, mark the model provisional (`python model.py --status provisional`) and keep going. Recalibrate when they do not, when a new opcode shows up in real code, or when the release notes change how the VM runs something.

## Rescaling from the anchors

A release that adds no opcode and no flag that changes code generation can keep its costs and only be rescaled. `lms anchors studio > anchors.luau` writes a script that times the 17 anchors (`python anchors.py` chooses 14 from the validation cases and adds three of string building). Paste it in the command bar of a blank place in Edit mode, a few times, and save the `A:` lines it prints. `lms anchors fit FILE` fits one factor per kind of work against the Studio times the anchors shipped with (the median of the passes in `data/studio_anchors.txt`), so the factors hold what the release changed and not the model's own errors, with the error of each anchor predicted from the others; `--json` saves it, `python model.py --anchors FIT` writes the factors and marks the model `anchored`, and `python validate.py` checks the result. It takes minutes in Studio, against an afternoon for a recalibration.

`anchors.py write TIMES` also stores the anchors' native times on the calibration machine, which `lms build` compares other computers with. Run it again, with the output of `lms anchors time --json` on the calibration machine, whenever the anchors or the Luau version change.

## Recalibrating

Measure in a blank place, never in one other people are editing. Everything below runs from the command bar and only computes.

1. `python suite.py export` writes `studio/opcode_tests.luau`. In Studio, install `studio/harness.luau` as `_G.LMS2`, load the tests into it, and run them in slices (`_G.LMS2.run(1, 15)`, then 16 to 30, and so on). Save every slice's output, one line each, to `data/studio_opcodes.txt`.
2. `python suite.py comp` traces each test with `lms` to get the opcodes it executes. Results are cached in `data/opcode_comp.json`; `--fresh` recomputes them after a Luau update.
3. `python suite.py solve` fits a cost per opcode and writes `data/opcode_costs.json`. Check the residuals it prints: a test off by more than 5% usually means a composition changed.
4. `python cases.py studio real` and `python cases.py studio roblox` write two scripts that time the validation suites. Run each in Studio a few times and append the output lines to `data/studio_realcases.txt` (as `O2med:`) and `data/studio_robloxcases.txt` (as `O2p1:`, `O2p2:` and so on).
5. Update `META` in `model.py` (Luau tag, Studio version, date), then `python model.py` and rebuild `lms`.
6. `python strings.py studio` prints the script that times string building (`..`, `string.format`, `table.concat`) by length, pieces and numbers. Save its `S:` lines to `data/studio_strings.txt`, then `python strings.py solve`, `python model.py`, rebuild `lms` and `python strings.py check`. The fit takes the other costs as given, so it comes after them.
7. `python validate.py --calibrate` compares `lms` with the suites and recalibrates the verdict of `lms compare`. Then `python model.py` again and rebuild.
8. `python costs.py` regenerates `references/costs.md`.

## What is fixed

Some inputs are not remeasured on each pass:
- `data/simulator.json`: the simulator's issue costs, latencies and window, fitted once on 458 random instruction sequences and 73 structured tests (Luau 0.743). `model.py` rescales the newer opcode costs to it. Refitting needs a simulator of its own and thousands of Studio timings; it has not been needed between releases.
- `data/studio_api.txt`: Roblox API costs, measured on detached Instances with the same harness.
- The allocation, misprediction and subnormal costs at the top of `model.py`'s second half, measured with `Bench`.

`model.py` also holds the judgement calls behind some rows. A Lua call costs 13 ns unrolled and 19 ns inside a real loop; generalized iteration looks slow with an empty body and fast in real loops; allocation is charged apart from the instruction that allocates. Each has a comment with the measurement behind it.
