"""What building strings costs with `..`, string.format (which interpolation compiles to) and table.concat: by length, by number of pieces, and with numbers among them.

  python strings.py studio        prints the script to run in Studio (Edit mode, a blank place); save its S: lines in data/studio_strings.txt
  python strings.py solve         fits data/strings.json from those lines; run model.py afterwards
  python strings.py check         the same cases and the held-out ones against the model lms is built with

CONCAT copies its pieces into a buffer, hashes the result and looks it up in the table of interned strings. The hash takes one byte at a time under 32 bytes; longer strings go 12 bytes at a time until fewer than 32 are left. A number among the pieces is converted to a string first, which is hashed and looked up too. string.format and table.concat end the same way, after copying into their own buffer. lms counts that work for every execution (StringWork in Runtime.h) and this script fits a cost for each kind: first those of `..`, then, with them fixed, the ones only the two functions have.
"""
import json, statistics, sys

import numpy as np

import cases, common, validate

K1, K2, TRIALS = 50, 250, 9
# The breakdown of lms score is in VM cycles.
UNIT_NS = json.load(open(common.MODEL_JSON))["unit_ns"]
# "base" is the CONCAT itself; the others are the names lms trace gives each StringWork.
CONCAT_WORK = ["base", "piece", "byte", "block", "number", "fraction"]
BUILDER_WORK = ["format", "format_number", "format_integer", "format_float", "join", "join_number", "copy"]


# Before every setup. P(k, n): 32 different strings of n bytes.
HELPER = """local function P(k, n)
  local out = {}
  for i = 1, 32 do out[i] = string.sub(string.rep(string.char(97 + k) .. i * 7919 + k .. 'xyz', 99), 1, n) end
  return out
end
"""


def loop(setup, expression):
	return setup, f"local s = 0\nfor i = 1, 32 do local t = {expression}; s += #t end\nacc += s"


def pair(length):
	"""Two pieces of `length` bytes, different for every i."""
	return loop(f"local p, q = P(0, {length}), P(1, {length})\n", "p[i] .. q[i]")


def repeated(n, length):
	"""n times the same piece, read once, so that only the number of pieces grows."""
	return f"local p = P(0, {length})\n", f"local s = 0\nfor i = 1, 32 do local x = p[i]; local t = {' .. '.join(['x'] * n)}; s += #t end\nacc += s"


def number_case(values, expression):
	return loop(f"local v = {{}}\nfor i = 1, 32 do v[i] = {values} end\n", expression)


FIT_CASES = [(f"2 pieces, {2 * n} bytes", *pair(n)) for n in (3, 4, 6, 8, 12, 15, 16, 21, 22, 32, 64, 128, 240)]
FIT_CASES += [(f"{n} pieces of {size}", *repeated(n, size)) for n, size in ((2, 2), (4, 2), (8, 2), (14, 2), (2, 8), (3, 8), (8, 8), (16, 8))]
FIT_CASES += [(name, *number_case(values, expression)) for name, values, expression in (
	("'k' .. 1 digit", "i % 10", "'k' .. v[i]"),
	("'k' .. 3 digits", "100 + i * 7", "'k' .. v[i]"),
	("'k' .. 6 digits", "100000 + i * 7919", "'k' .. v[i]"),
	("'k' .. 9 digits", "100000000 + i * 791901", "'k' .. v[i]"),
	("'k' .. x.5", "i + 0.5", "'k' .. v[i]"),
	("'k' .. 17 digits", "i / 7", "'k' .. v[i]"),
	("two numbers", "100 + i * 7", "v[i] .. ',' .. v[33 - i]"))]

NUMBERS = "local v = {}\nfor i = 1, 32 do v[i] = 100 + i * 7 end\n"
BUILDER_CASES = [
	("`item{i}`", *loop("", "`item{i}`")),
	("`{i},{j}`", *loop("", "`{i},{33 - i}`")),
	("`x={fraction}`", *loop("", "`x={data[i]}`")),
	("`{a}-{b}`, 17 bytes", *loop("local p = P(0, 8)\n", "`{p[i]}-{p[33 - i]}`")),
	("`{a}-{b}`, 81 bytes", *loop("local p = P(0, 40)\n", "`{p[i]}-{p[33 - i]}`")),
	("format %d", *loop("", "string.format('item%d', i)")),
	("format %d,%d", *loop("", "string.format('%d,%d', i, 33 - i)")),
	("format %.1f", *loop("", "string.format('x=%.1f', data[i])")),
	("format %s-%s", *loop("local p = P(0, 8)\n", "string.format('%s-%s', p[i], p[33 - i])")),
	("join 32 of 2", "local p = P(0, 2)\n", "acc += #table.concat(p)"),
	("join 32 of 8", "local p = P(0, 8)\n", "acc += #table.concat(p)"),
	("join 32 of 2, ','", "local p = P(0, 2)\n", "acc += #table.concat(p, ',')"),
	("join 8 of 8", "local p, q = P(0, 8), {}\nfor i = 1, 8 do q[i] = p[i] end\n", "acc += #table.concat(q)"),
	("join 32 numbers", NUMBERS, "acc += #table.concat(v, ',')"),
	("join 4 numbers", NUMBERS, "acc += #table.concat(v, ',', 1, 4)"),
]

# Written like real code and left out of the fit.
HELD_OUT = [
	("'item' .. i", "", "local s = 0\nfor i = 1, 32 do local k = 'item' .. i; s += #k end\nacc += s"),
	("a .. '-' .. b .. '-' .. c", "local names = table.create(32)\nfor i = 1, 32 do names[i] = 'name' .. i end\n", "local s = 0\nfor i = 1, 32 do local t = names[i] .. '-' .. names[33 - i] .. '-' .. names[i]; s += #t end\nacc += s"),
	("grow by 16, 16 times", "", "local s = ''\nfor i = 1, 16 do s = s .. 'abcdefghijklmnop' end\nacc += #s"),
	("grow by 2, 8 times", "", "local s = ''\nfor i = 1, 8 do s = s .. 'ab' end\nacc += #s"),
	("grid key x .. ',' .. y", "", "local s = 0\nfor x = 1, 6 do for y = 1, 6 do local k = x .. ',' .. y; s += #k end end\nacc += s"),
	("'Player_' .. id .. ':' .. hp", "local ids = {}\nfor i = 1, 16 do ids[i] = 10000000 + i * 48271 end\n", "local s = 0\nfor i = 1, 16 do local k = 'Player_' .. ids[i] .. ':' .. 100 - i; s += #k end\nacc += s"),
	("csv line, s .. i .. ','", "", "local s = ''\nfor i = 1, 24 do s = s .. i .. ',' end\nacc += #s"),
	("path of 2 numbers", "", "local s = 0\nfor i = 1, 16 do local k = 'Workspace.Map.Zones.Zone' .. i .. '.Buildings.Part' .. i + 20; s += #k end\nacc += s"),
	("prepend 1 char, 40 times", "", "local s = ''\nfor i = 1, 40 do s = 'z' .. s end\nacc += #s"),
	("label 'x=' .. v", "", "local s = 0\nfor i = 1, 32 do local k = 'x=' .. data[i]; s += #k end\nacc += s"),
	("new string every time", "local id = 0\n", "local s = 0\nfor i = 1, 16 do id += 1; local k = 'id' .. id; s += #k end\nacc += s"),
]
BUILDER_HELD_OUT = [
	("`{name}: {hp}/{max}`", "local names = {}\nfor i = 1, 16 do names[i] = 'Guest' .. i * 931 end\n", "local s = 0\nfor i = 1, 16 do local t = `{names[i]}: {100 - i}/{100}`; s += #t end\nacc += s"),
	("format '%02d:%02d'", "", "local s = 0\nfor i = 1, 16 do local t = string.format('%02d:%02d', i // 60, i % 60); s += #t end\nacc += s"),
	("format '%s has %d coins'", "local p = P(0, 8)\n", "local s = 0\nfor i = 1, 16 do local t = string.format('%s has %d coins', p[i], i * 250); s += #t end\nacc += s"),
	("csv line, table.concat", "", "local t = table.create(24)\nfor i = 1, 24 do t[i] = i end\nacc += #table.concat(t, ',')"),
	("words, table.concat ' '", "local p = P(0, 6)\n", "acc += #table.concat(p, ' ', 1, 12)"),
	("format '%.2f%%'", *loop("", "string.format('%.2f%%', data[i] * 3.7)")),
	("format '%.1f, %.1f'", "", "local s = 0\nfor i = 1, 16 do local t = string.format('%.1f, %.1f', data[i], data[i + 16]); s += #t end\nacc += s"),
	("format '%s: %.3f'", "", "local s = 0\nfor i = 1, 16 do local t = string.format('%s: %.3f', 'speed', i / 7); s += #t end\nacc += s"),
]
SUITES = [FIT_CASES, BUILDER_CASES, HELD_OUT, BUILDER_HELD_OUT]


def studio():
	rows = ",\n".join("{%s, %s}" % (json.dumps(s), json.dumps(b)) for suite in SUITES for _, s, b in suite)
	head, tail = cases.chunk(HELPER + "\0", "\1").split("\0")
	before, after = tail.split("\1")
	return f"""local CASES = {{
{rows}
}}
local HEAD, BEFORE, AFTER = {json.dumps("--!optimize 2" + chr(10) + head)}, {json.dumps(before)}, {json.dumps(after)}
local K1, K2, TR = {K1}, {K2}, {TRIALS}
local lines = {{}}
for pass = 1, 5 do
	local out = {{}}
	for i, c in CASES do
		local bench = loadstring(HEAD .. c[1] .. BEFORE .. c[2] .. AFTER)()
		bench(50)
		local function best(k)
			local m = math.huge
			for _ = 1, TR do local t0 = os.clock(); bench(k); m = math.min(m, os.clock() - t0) end
			return m
		end
		out[i] = string.format("%.1f", (best(K2) - best(K1)) / (K2 - K1) * 1e9)
		task.wait()
	end
	lines[pass] = "S:" .. table.concat(out, ";")
end
print(table.concat(lines, "\\n"))
return table.concat(lines, "\\n")
"""


def facts(setup, body):
	"""The work per outer iteration: {name: amount}."""
	def run(k):
		total = dict.fromkeys(CONCAT_WORK + BUILDER_WORK, 0.0)
		for proto in common.lms_json(["trace"], validate.driver(HELPER + setup, body, k))["protos"]:
			for row in proto["ins"]:
				total["base"] += row[2] if row[1] == "CONCAT" else 0
				for name, amount in row[-1].items():
					if name in total:
						total[name] += amount
		return total
	low, high = run(validate.K1), run(validate.K2)
	return {name: (high[name] - low[name]) / (validate.K2 - validate.K1) for name in high}


def measured():
	"""The median of the passes, split by suite."""
	rows = [[float(v) for v in l[2:].split(";")] for l in open(common.data("studio_strings.txt"), encoding="utf-8") if l.startswith("S:")]
	assert len(rows[0]) == sum(map(len, SUITES)), "data/studio_strings.txt was timed with other cases"
	times = iter([statistics.median(c) for c in zip(*rows)])
	return [[next(times) for _ in suite] for suite in SUITES]


def rest(setup, body):
	"""What the model charges for everything but the strings, ns per outer iteration."""
	ns, breakdown = validate.predict(HELPER + setup, body)
	return ns - breakdown.get("strings", 0.0) * UNIT_NS, ns


def fit(suite, times, names, known):
	"""Least squares on relative error. The strings' share is what Studio took minus what the model charges for the rest and what `known` explains."""
	work = [facts(s, b) for _, s, b in suite]
	A = np.array([[f[n] for n in names] for f in work])
	y = np.array([ns - rest(s, b)[0] - sum(f[n] * c for n, c in known.items()) for (_, s, b), ns, f in zip(suite, times, work)])
	w = 1 / np.array(times)
	cost, *_ = np.linalg.lstsq(A * w[:, None], y * w, rcond=None)
	assert (cost > 0).all(), f"a negative cost: {dict(zip(names, cost))}"
	return {n: round(float(c), 3) for n, c in zip(names, cost)}


def solve():
	times = measured()
	costs = fit(FIT_CASES, times[0], CONCAT_WORK, {})
	costs |= fit(BUILDER_CASES, times[1], BUILDER_WORK, costs)
	json.dump(costs, open(common.data("strings.json"), "w"), indent=1)
	print(common.data("strings.json"), costs)


def check():
	for label, suite, times in zip(("fit, ..", "fit, format and table.concat", "held out, ..", "held out, format and table.concat"), SUITES, measured()):
		errors = []
		for (name, s, b), m in zip(suite, times):
			p = rest(s, b)[1]
			errors.append(100 * (p - m) / m)
			print(f"{name:30s} studio {m:8.1f}  lms {p:8.1f}  {errors[-1]:+6.1f}%")
		print(f"[{label}] abs error: median {np.median(np.abs(errors)):.1f}%  max {np.abs(errors).max():.1f}%\n")


if __name__ == "__main__":
	if sys.argv[1:2] == ["studio"]:
		print(studio())
	elif sys.argv[1:2] == ["solve"]:
		solve()
	elif sys.argv[1:2] == ["check"]:
		check()
	else:
		sys.exit(__doc__)
