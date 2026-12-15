"""Anchors: real-code benchmarks timed in Studio and in lms, that rescale the model without a full recalibration.

  python anchors.py all FILE            every validation case as an anchors file, to time with
                                        `lms anchors time --anchors FILE --json` before choosing anchors
  python anchors.py correlate TIMES     how native lms times of every case follow the Studio ones
                                        (TIMES: the JSON `lms anchors time --json` printed)
  python anchors.py write [TIMES]       ../lms/data/anchors.json: the chosen anchors with their Studio times and,
                                        from TIMES, their native times on the calibration machine

The Studio times are the median of the A: lines in data/studio_anchors.txt, one Studio session that timed every anchor.
When the anchors or their order change, time them again with `lms anchors studio` and replace that file.
After a Luau release, `lms anchors studio` prints the script that times them in Studio and `lms anchors fit` turns its
output into category factors; `python model.py --anchors FIT` writes them into the model.
"""
import json, math, os, statistics, sys
from datetime import date

import cases, common, validate

# One or two per kind of work: arithmetic and dispatch, table reads and writes, calls, builtins, allocation.
ANCHORS = [
	# VM work: arithmetic, table reads, builtins, method calls. Nothing with % or //: the open-source build on the calibration machine calls floor() for them, Roblox does not, and they would read as a CPU difference.
	("sum", "numeric for t[i]"),
	("sum", "generalized iter"),
	("square", "x*x"),
	("dist", "math.sqrt"),
	("fields", "repeated obj.x"),
	("divconst", "x * 0.25"),
	("clamp", "math.clamp"),
	("method", "obj:get()"),
	("concat", "s = s .. x"),
	# Allocation: Roblox's allocator and collector cost 1.3 to 2.8 times what the open-source build's do.
	("append", "t[#t+1]"),
	("append", "table.insert"),
	("concat", "table.concat"),
	("closure", "new closure per iter"),
	("tuple", "return {a,b}"),
	]
# String building with .., memory-bound: on four GitHub runners it ran 35 to 73% slower than their common factor, so it gets its own group, and the group needs more than one anchor to be fitted. Not in REAL_CASES.
EXTRA_ANCHORS = [
	("strings", "key .. i", "", "local s = 0\nfor i = 1, 32 do local k = 'item' .. i; s += #k end\nacc += s"),
	("strings", "a .. b .. c", "local names = table.create(32)\nfor i = 1, 32 do names[i] = 'name' .. i end\n", "local s = 0\nfor i = 1, 32 do local t = names[i] .. '-' .. names[33 - i] .. '-' .. names[i]; s += #t end\nacc += s"),
	("strings", "grow by 16", "", "local s = ''\nfor i = 1, 16 do s = s .. 'abcdefghijklmnop' end\nacc += #s"),
]
K1, K2, TRIALS = 100, 500, 9
MACHINE = "Intel Pentium G3250 3.2 GHz, Windows 10, MSYS2 gcc"
ANCHORS_JSON = os.path.join(common.LMS_DIR, "data", "anchors.json")


def studio_times():
	return validate.measured(common.data("studio_realcases.txt"), validate.SERIES_REAL)


def anchor_times():
	"""(Studio version, median of the passes per anchor) from the A: lines of data/studio_anchors.txt."""
	lines = [l.strip().split(":") for l in open(common.data("studio_anchors.txt"), encoding="utf-8") if l.startswith("A:")]
	rows = [[float(v) for v in l[2].split(";")] for l in lines]
	return lines[-1][1], [statistics.median(c) for c in zip(*rows)]


def entries(chosen=None):
	times = studio_times()
	out = []
	for (group, variant, setup, body), ns in zip(cases.REAL_CASES, times):
		if chosen is None or (group, variant) in chosen:
			out.append({"name": f"{group}/{variant}", "source": cases.chunk(setup, body), "studio_ns": ns,
				"native_ns": 0})
	if chosen is not None:
		for group, variant, setup, body in EXTRA_ANCHORS:
			out.append({"name": f"{group}/{variant}", "source": cases.chunk(setup, body), "studio_ns": 0, "native_ns": 0})
	return out


def document(anchors, native_machine):
	version = anchor_times()[0]
	return {"meta": {"luau_tag": ".".join(version.split(".")[:2]), "studio_version": version, "native_machine": native_machine,
		"written": date.today().isoformat()},
		"k1": K1, "k2": K2, "trials": TRIALS, "native_trials": 30, "anchors": anchors}


def native(path):
	return {a["name"]: a["native_ns"] for a in json.load(open(path))["anchors"]}


def ranks(xs):
	order = sorted(range(len(xs)), key=lambda i: xs[i])
	r = [0] * len(xs)
	for k, i in enumerate(order):
		r[i] = k
	return r


def pearson(a, b):
	ma, mb = sum(a) / len(a), sum(b) / len(b)
	cov = sum((x - ma) * (y - mb) for x, y in zip(a, b))
	return cov / math.sqrt(sum((x - ma) ** 2 for x in a) * sum((y - mb) ** 2 for y in b))


def correlate(path):
	times = native(path)
	rows = [(e["name"], e["studio_ns"], times[e["name"]]) for e in entries() if e["name"] in times]
	s, n = [r[1] for r in rows], [r[2] for r in rows]
	ratios = sorted(x / y for x, y in zip(s, n))
	print(f"{len(rows)} cases: Pearson {pearson(s, n):.3f}, Spearman {pearson(ranks(s), ranks(n)):.3f}, "
		f"log Pearson {pearson([math.log(x) for x in s], [math.log(y) for y in n]):.3f}")
	print(f"Studio / native: median {ratios[len(ratios) // 2]:.3f}, range {ratios[0]:.3f} to {ratios[-1]:.3f}")
	for name, a, b in sorted(rows, key=lambda r: r[1] / r[2]):
		print(f"  {name:34s} studio {a:8.1f}  native {b:8.1f}  ratio {a / b:.3f}")


def main(argv):
	if argv[:1] == ["all"] and len(argv) > 1:
		json.dump(document(entries(), ""), open(argv[1], "w"), indent=1)
		print(argv[1], len(cases.REAL_CASES), "cases")
	elif argv[:1] == ["correlate"] and len(argv) > 1:
		correlate(argv[1])
	elif argv[:1] == ["write"]:
		anchors = entries(set(ANCHORS))
		assert len(anchors) == len(ANCHORS) + len(EXTRA_ANCHORS), "an anchor is missing from REAL_CASES"
		measured = anchor_times()[1]
		assert len(measured) == len(anchors), "data/studio_anchors.txt was timed with other anchors"
		for a, ns in zip(anchors, measured):
			a["studio_ns"] = round(ns, 2)
		machine = ""
		if len(argv) > 1:
			times = native(argv[1])
			for a in anchors:
				a["native_ns"] = round(times[a["name"]], 2)
			machine = MACHINE
		json.dump(document(anchors, machine), open(ANCHORS_JSON, "w"), indent=1)
		print(ANCHORS_JSON, len(anchors), "anchors", "with native times" if machine else "without native times")
	else:
		sys.exit(__doc__)


if __name__ == "__main__":
	main(sys.argv[1:])
