"""Write references/costs.md from the measured data: the opcode table, the Roblox API table, string building and the runtime
penalties, in VM cycles (1 VM cycle = LOADNIL timed alone).

usage: python costs.py
"""
import json, os

import common

oc = json.load(open(common.data("opcode_costs.json")))
COST, UNIT_RAW = oc["cost_ns"], oc["unit_ns"]
UNIT = round(UNIT_RAW, 3)
NEWTABLE_NS = COST["NEWTABLE"]
MODEL = json.load(open(common.MODEL_JSON))

RENAME = {"lat": "dependent chain", "mix": "alternating", "str": "string key", "t4": "small table",
	"gen": "for k, v in t, empty body", "gen, 8 array + 2 hash": "for k, v in t, 8 array + 2 hash items", "miss": "missing key", "taken": "taken", "4": "{a, b, c, d}"}

PENALTIES = [
	("`__index` table, per level", 16.8),
	("`__index` on NAMECALL, first level", 6.3),
	("`__index` function (plus its body)", 11.9),
	("Vector3 member through its metatable (`.Magnitude`, `:Dot`)", 26.7),
	("numeric key outside the array part", 14.0),
	("mispredicted branch", 13.0),
	("subnormal float operand", 55.0),
	("Lua call inside a real loop (CALL + RETURN)", 19.0),
	]


STRING_STEPS = [
	("one `..` expression, however many pieces", "base"),
	("each piece", "piece"),
	("hashing the result, per byte, when it is under 32 bytes", "byte"),
	("hashing a longer result, per 12 bytes (the last 20 to 31 go byte by byte)", "block"),
	("a number among the pieces, before hashing it", "number"),
	("a number that is not an integer, extra", "fraction"),
	("one `string.format` or interpolated string", "format"),
	("a number inserted with `{n}`, `%s` or `%*`", "format_number"),
	("a value printed with `%d`, `%x`, `%c`", "format_integer"),
	("a value printed with `%f`, `%g`, `%e`", "format_float"),
	("one `table.concat`", "join"),
	("a number in the table, before hashing it", "join_number"),
	("each string copied by `string.format` or `table.concat`, separators included", "copy"),
	]


def split(k):
	""""GETTABLEKS[miss]" -> ("GETTABLEKS", "miss"); composite names stay whole."""
	if "[" in k and k[0].isupper() and not k.startswith(("x=", "ipairs", "pairs")) and " " not in k.split("[")[0]:
		i = k.index("[")
		return k[:i], k[i + 1:-1]
	return k, ""


def api_costs():
	api = {}
	for line in open(common.data("studio_api.txt"), encoding="utf-8"):
		if line.startswith("#"):
			continue
		for item in line.strip().split(";"):
			if "=" in item:
				k, v = item.rsplit("=", 1)
				api[k] = float(v) / (2 if k.startswith(("get ", "set ")) else 1)  # those bodies hold two operations
	return api


out = ["# Costs", "",
	f"1 VM cycle = `LOADNIL` = {UNIT} ns. Roblox Studio (Luau {MODEL['meta']['luau_tag']}), interpreter (no `--!native`), measured in a Pentium G3250 3.2 GHz.",
	f"That is `LOADNIL` timed alone, like every row below. Real code built from the same instructions runs about {round((1 - MODEL['harness_scale']) * 100)}% faster than the sum of its rows, so `lms`, which predicts whole programs, converts cycles to time at {MODEL['unit_ns']} ns per cycle. Both numbers come from the same machine.",
	"DUR. is the best throughput time of many runs, measured with the instruction in a realistic short sequence. VM cycles are the same numbers divided by `LOADNIL`, so they move less between machines than nanoseconds do, but the ratios are not fixed: memory, branch prediction and engine calls scale differently on other CPUs, especially phones.", "",
	"How to read it:",
	"- Use it for orders of magnitude and for pricing a hot loop, not to choose between two operations that differ by less than about 1 ns. Rows were measured in separate runs, so small inversions (`Enum.Material.Plastic` below `GETIMPORT`, which is what it compiles to) are noise.",
	f"- Allocating instructions (`NEWTABLE`, `DUPTABLE`, `NEWCLOSURE`, `CONCAT`) exclude the collector. Add the allocation row of the last table for the real cost: for an empty table (48 bytes), creating it costs about {NEWTABLE_NS:.0f} ns and the collector's share adds several times that.",
	"- Loops with an empty body rank generalized iteration (`for k, v in t`) last, but loops that do work rank it first: summing 64 items took 510 ns that way, 529 ns with `pairs` and 557 ns with `ipairs`. `lms` charges the in-context step.",
	"- `FASTCALL` rows price the builtin when it succeeds, which skips the argument setup and the fallback `CALL` that follow it.",
	"- `Vector3` members (`.Magnitude`, `:Dot`) go through handlers the engine registers for the `vector` type; the `vector.*` library is a VM builtin. That difference is Roblox's, not Luau's.",
	"- The interpreter only. Under `--!native` most rows shrink and their order changes.", "",
	"## Bytecode", "", "| OP | DUR. (≤) | VM Cycles |", "| :-- | --: | --: |"]

for k, v in sorted(COST.items(), key=lambda kv: kv[1]):
	op, var = split(k)
	var = "string" if (op == "LENGTH" and var == "str") else RENAME.get(var, var)
	name = f"`{op}` ({var})" if var else f"`{op}`"
	out.append(f"| {name} | {v:.2f} ns | {v / UNIT_RAW:.3f} |")
	if op.startswith("CONCAT") and "14" in var:
		break  # the rows past it are composite tests, priced in the sections below

out += ["", "## Roblox API", "", "Per operation on Instances outside the DataModel, in Edit mode, including the bytecode of the expression. Writes to parts in the Workspace cost more: physics, the spatial index, replication and change events react to them.",
	"| Operation | DUR. (≤) | VM Cycles |", "| :-- | --: | --: |"]
for k, v in sorted(api_costs().items(), key=lambda kv: kv[1]):
	out.append(f"| `{k}` | {v:.2f} ns | {v / UNIT_RAW:.1f} |")

strings = json.load(open(common.data("strings.json")))
out += ["", "## Building strings", "",
	f"What each step of building a string costs, fitted on 43 loops timed in Studio and already in the scale of real code (hence {MODEL['unit_ns']} ns per cycle). They add up: `'item' .. i` with a 2-digit number is one `..`, two pieces, one number and 8 bytes hashed (the number's 2 and the result's 6). Allocating the string, when it did not exist yet, comes on top.",
	"| Step | Extra | VM Cycles |", "| :-- | --: | --: |"]
for name, key in STRING_STEPS:
	out.append(f"| {name} | {strings[key]:.1f} ns | {strings[key] / MODEL['unit_ns']:.1f} |")

out += ["", "## Runtime penalties", "", "Costs the bytecode does not show. `lms` detects them while it runs the code.",
	"| Event | Extra | VM Cycles |", "| :-- | --: | --: |"]
for name, ns in PENALTIES:
	out.append(f"| {name} | {ns:.1f} ns | {ns / UNIT:.1f} |")
alloc = MODEL["alloc_gc"]
out.append(f"| allocation, GC included | {alloc['per_byte']} ns per byte + {alloc['per_extra_block']:.0f} ns per extra block | |")
open(common.COSTS_MD, "w", encoding="utf-8").write("\n".join(out))  # no final newline, as the file is kept
print(os.path.normpath(common.COSTS_MD), len(out), "lines")
