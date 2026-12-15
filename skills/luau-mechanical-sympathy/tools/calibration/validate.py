"""Check lms against the validation suites timed in Studio, and calibrate the verdict of `lms compare`.

Per case, lms scores the bench at K2 and K1 outer iterations; the difference divided by K2 - K1 is its
prediction in ns per iteration. Within each group of equivalent implementations it reports how often lms
orders a pair the way Studio did (pairs Studio measured within 3% of each other are ties and not counted), and
the absolute error. The Roblox suite is compared after one global factor, the session's speed.

--calibrate: for every pair, the error of lms's log-ratio against the pair's predicted uncertainty (from the two
cost breakdowns) gives the multiplier k such that 90% of errors fall within 1.645 k sigma. It writes
data/verdict.json; run model.py afterwards.

usage: python validate.py [--calibrate]
"""
import itertools, json, math, sys

import cases
import common

K1, K2 = 10, 40
SERIES_REAL = "O2med:"   # median of the passes; the file also holds O1 and minimum series
SERIES_ROBLOX = "O2p"    # one line per pass; the minimum over passes is used


def measured(path, prefix):
    rows = [[float(v) for v in l.split(":", 1)[1].split(";") if v.strip()]
            for l in open(path, encoding="utf-8") if l.startswith(prefix)]
    return [min(c) for c in zip(*rows)]


def driver(setup, body, k):
    return cases.chunk(setup, body).replace("return bench\n", f"bench({k})\n")


def predict(setup, body):
    """(ns per outer iteration, cost breakdown per iteration) predicted by lms."""
    a, c = (next(iter(common.lms_json(["score"], driver(setup, body, k))["files"].values())) for k in (K1, K2))
    breakdown = {k: (c["breakdown"].get(k, 0) - a["breakdown"].get(k, 0)) / (K2 - K1)
                 for k in set(a["breakdown"]) | set(c["breakdown"])}
    return (c["ns"] - a["ns"]) / (K2 - K1), breakdown


def report(label, suite, meas, pred):
    groups = {}
    for (g, n, _, _), m, p in zip(suite, meas, pred):
        groups.setdefault(g, []).append((n, m, p))
    agree = total = 0
    print(f"{'group':9s} {'case':30s} {'studio ns':>10s} {'lms ns':>10s} {'err%':>7s}")
    for g, items in groups.items():
        for n, m, p in items:
            print(f"{g:9s} {n:30s} {m:10.1f} {p:10.1f} {100 * (p - m) / m:7.1f}")
        for (n1, m1, p1), (n2, m2, p2) in itertools.combinations(items, 2):
            if abs(m1 - m2) / max(m1, m2) < 0.03:
                continue
            total += 1
            agree += (m1 < m2) == (p1 < p2)
            if (m1 < m2) != (p1 < p2):
                print(f"   ORDER MISS: {n1} ({m1:.0f}, lms {p1:.0f}) / {n2} ({m2:.0f}, lms {p2:.0f})")
    errs = sorted(abs(p - m) / m * 100 for m, p in zip(meas, pred))
    print(f"\n[{label}] within-group order: {agree}/{total} = {100 * agree / max(total, 1):.1f}%")
    print(f"[{label}] abs error: median {errs[len(errs) // 2]:.1f}%  p90 {errs[int(len(errs) * .9)]:.1f}%  "
          f"max {errs[-1]:.1f}%\n")
    return {"order": [agree, total], "median_error": round(errs[len(errs) // 2], 1)}


def pair_sigma(ba, bb, model):
    """1-sigma uncertainty of ln(B/A) from two cost breakdowns, before the multiplier k (same as lms)."""
    rel, nc = model["verdict"]["rel_sigma"], model["verdict"]["noncancel"]
    ta, tb = sum(max(v, 0) for v in ba.values()), sum(max(v, 0) for v in bb.values())
    if not ta or not tb:
        return 0.05
    var = 0.0
    for c, s in rel.items():
        xa, yb = max(ba.get(c, 0), 0), max(bb.get(c, 0), 0)
        common_part = min(xa, yb)
        var += (s * (xa - common_part) / ta) ** 2 + (s * (yb - common_part) / tb) ** 2 \
            + (s * nc[c] * common_part) ** 2 * (1 / ta ** 2 + 1 / tb ** 2)
    return math.sqrt(var + model["verdict"]["noise"] ** 2)


def calibrate(pairs):
    model = json.load(open(common.MODEL_JSON))
    errs = []
    for (m1, p1, b1), (m2, p2, b2) in pairs:
        lp, lm = math.log(p1 / p2), math.log(m1 / m2)
        errs.append((abs(lp - lm), pair_sigma(b1, b2, model), lp, lm))
    ratios = sorted(e / s for e, s, _, _ in errs)
    k = ratios[int(0.9 * len(ratios))] / 1.645
    right = {"significant": [0, 0], "probable": [0, 0], "tie": [0, 0]}
    for _, s, lp, lm in errs:
        z = abs(lp) / (k * s)
        label = "significant" if z >= 1.645 and abs(lp) >= math.log(1.03) else "probable" if z >= 0.674 else "tie"
        right[label][0] += (lp > 0) == (lm > 0) or abs(lm) < math.log(1.03)
        right[label][1] += 1
    print(f"verdict: {len(errs)} pairs, k = {k:.4f}")
    for label, (ok, n) in right.items():
        print(f"  {label:12s} n={n:2d}  order right (or measured tie) {100 * ok / max(n, 1):.0f}%")
    json.dump({"k": round(k, 4), "pairs": len(errs)}, open(common.data("verdict.json"), "w"), indent=1)
    print("wrote data/verdict.json: run model.py and rebuild lms")


def main(argv):
    """Prints the reports and returns {suite: {"order": [right, counted], "median_error": %}}."""
    pairs, summary = [], {}
    for label, suite, meas, normalize in (
            ("real", cases.REAL_CASES, measured(common.data("studio_realcases.txt"), SERIES_REAL), False),
            ("roblox", cases.ROBLOX_CASES, measured(common.data("studio_robloxcases.txt"), SERIES_ROBLOX), True)):
        preds = [predict(s, b) for _, _, s, b in suite]
        ns = [p for p, _ in preds]
        if normalize:  # Studio's speed drifts about 10% between sessions; rankings only need relative costs
            f = sorted(m / p for m, p in zip(meas, ns))[len(ns) // 2]
            print(f"session factor (median measured/lms): {f:.3f}")
            ns = [p * f for p in ns]
        summary[label] = report(label, suite, meas, ns)
        groups = {}
        for (g, *_), m, (p, br) in zip(suite, meas, preds):
            groups.setdefault(g, []).append((m, p, br))
        for items in groups.values():
            pairs += itertools.combinations(items, 2)
    if "--calibrate" in argv:
        calibrate(pairs)
    return summary


if __name__ == "__main__":
    main(sys.argv[1:])
