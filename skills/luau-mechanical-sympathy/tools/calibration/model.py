"""Build tools/lms/data/model.json from the measured data.

Inputs, all measured in Roblox Studio on the calibration machine:
  data/opcode_costs.json   cost per opcode and variant (suite.py solve)
  data/studio_api.txt      Roblox API costs, ns per body copy
  data/simulator.json      the simulator's fitted issue costs, latencies and window
  data/verdict.json        the verdict's uncertainty multiplier (validate.py --calibrate)
The opcode costs come from a later Studio session than the simulator fit, so they are rescaled to the fit's
session by the median ratio over opcodes both measured. Unit: 1 VM cycle = LOADNIL, the cheapest bytecode.

usage: python model.py [--status calibrated|provisional]
"""
from datetime import date
import json, statistics, sys

import common

# Provenance written into model.json (see lms --version). Update it with each calibration.
META = {
    "schema_version": 2,
    "min_lms_version": "1.1.0",
    "luau_tag": "0.750",
    "studio_version": "0.750",
    "calibrated": "2026-12-14",
    "machine": "Intel Pentium G3250 3.2 GHz, Windows 10",
    "status": "calibrated",
}

oc = json.load(open(common.data("opcode_costs.json")))["cost_ns"]
fit = json.load(open(common.data("simulator.json")))

SHARED_OPS = ["MOVE", "LOADN", "LOADK", "ADD", "SUB", "MUL", "ADDK", "SUBK", "MULK", "MINUS", "SUBRK",
          "GETTABLEN", "SETTABLEN", "GETTABLEKS", "SETTABLEKS", "GETTABLE", "SETTABLE"]
scale = statistics.median(fit["ops"][k]["I"] / oc[k] for k in SHARED_OPS if k in fit["ops"] and k in oc)
S = lambda v: round(v * scale, 3)

api_raw = {}
for line in open(common.data("studio_api.txt")):
    if line.startswith("#"):
        continue
    for item in line.strip().split(";"):
        if "=" in item:
            k, v = item.rsplit("=", 1)
            api_raw[k] = float(v)
# tests whose body holds two operations
TWO = {k for k in api_raw if k.startswith(("get ", "set "))}
api = {k: S(v / (2 if k in TWO else 1)) for k, v in api_raw.items()}

# alloc without GC as a min-of-trials microbenchmark sees it (0.30 ns/B + 35 ns/extra block): removed from
# the opcode costs of allocating instructions, because the scorer charges allocation separately.
NOGC_B = 0.30

# A Lua call+return costs 13.3 ns in the unrolled opsuite (8 independent calls per iteration: the CPU overlaps
# their dispatch) but 19-21 ns inside real loops (robloxcases plain:get(), M.f(i); realcases obj:get()), where
# each call result feeds the loop. Agents' code looks like the latter, so the scorer uses the in-context value.
CALL_CONTEXT_NS = 19.0

# The generalized loop step (for k, v in t) is the same case. With an empty body the harness reads it at 7.3 ns,
# above pairs (5.5) and ipairs (5.2), but loops that do work rank it first: summing 64 items in Studio 0.750 took
# 510.4 ns generalized, 529.4 pairs, 556.6 ipairs (497.8 / 523.1 / 544.3 under 0.743). The scorer charges the
# in-context step: the pairs step minus that measured gap per item.
GEN_VS_PAIRS_NS = (529.4 - 510.4) / 64

ops = {
    # loads / moves / upvalues / globals
    "LOADNIL": S(oc["LOADNIL"]), "LOADB": S(oc["LOADB"]), "LOADN": S(oc["LOADN"]), "LOADK": S(oc["LOADK"]),
    "LOADKX": S(oc["LOADK"]), "MOVE": S(oc["MOVE"]), "GETUPVAL": S(oc["GETUPVAL"]), "SETUPVAL": S(oc["SETUPVAL"]),
    "GETIMPORT": S(oc["GETIMPORT"]), "GETGLOBAL": S(oc["GETGLOBAL"]), "SETGLOBAL": S(oc["SETGLOBAL"]),
    # tables
    "GETTABLEN": S(oc["GETTABLEN"]), "SETTABLEN": S(oc["SETTABLEN"]), "GETTABLEKS": S(oc["GETTABLEKS"]),
    "SETTABLEKS": S(oc["SETTABLEKS"]), "GETTABLE": S(oc["GETTABLE"]), "SETTABLE": S(oc["SETTABLE"]),
    "LENGTH": S(oc["LENGTH"]),
    "NEWTABLE": S(max(oc["NEWTABLE"] - NOGC_B * 48, 1.0)),
    "DUPTABLE": S(max(oc["DUPTABLE"] - NOGC_B * 80, 1.0)),
    "SETLIST": S(2.0),
    "NEWCLOSURE": S(max(oc["NEWCLOSURE"] - NOGC_B * 48, 1.0)), "DUPCLOSURE": S(oc["DUPCLOSURE"]), "CAPTURE": 0.0,
    # arithmetic (fitted ones are overridden by params.json in the simulator)
    "ADD": S(oc["ADD"]), "SUB": S(oc["SUB"]), "MUL": S(oc["MUL"]), "DIV": S(oc["DIV"]), "MOD": S(oc["MOD"]),
    "IDIV": S(oc["IDIV"]), "POW": S(oc["POW"]), "ADDK": S(oc["ADDK"]), "SUBK": S(oc["SUBK"]), "MULK": S(oc["MULK"]),
    "DIVK": S(oc["DIVK"]), "MODK": S(oc["MODK"]), "IDIVK": S(oc["IDIVK"]), "POWK": S(oc["POWK[^3]"]),
    "SUBRK": S(oc["SUBRK"]), "DIVRK": S(oc["DIVRK"]), "MINUS": S(oc["MINUS"]), "NOT": S(oc["NOT"]),
    "AND": S(oc["AND"]), "OR": S(oc["OR"]), "ANDK": S(oc["ANDK"]), "ORK": S(oc["ORK"]),
    "CONCAT": S(oc["CONCAT[2 short]"]),
    # control flow (not-taken costs; taken variants below)
    "JUMP": S(oc["JUMP"]), "JUMPX": S(oc["JUMP"]), "JUMPBACK": S(oc["JUMPBACK"]),
    "JUMPIF": S(oc["JUMPIF"]), "JUMPIFNOT": S(oc["JUMPIFNOT"]), "JUMPIFEQ": S(oc["x=(a==b) JUMPIFEQ+LOADB"] - oc["LOADB"] / 2),
    "JUMPIFLT": S(oc["JUMPIFNOTLT"]), "JUMPIFLE": S(oc["JUMPIFNOTLE"]), "JUMPIFNOTEQ": S(oc["JUMPIFNOTEQ"]),
    "JUMPIFNOTLT": S(oc["JUMPIFNOTLT"]), "JUMPIFNOTLE": S(oc["JUMPIFNOTLE"]),
    "JUMPXEQKN": S(oc["JUMPXEQKN[taken]"]), "JUMPXEQKS": S(oc["JUMPXEQKS"]), "JUMPXEQKNIL": S(oc["JUMPXEQKNIL"]),
    "JUMPXEQKB": S(oc["JUMPXEQKB"]),
    "FORNPREP": S(oc["FORNPREP"]), "FORNLOOP": S(oc["FORNLOOP"]),
    "FORGPREP": S(oc["FORGPREP"]), "FORGLOOP": round(S(oc["FORGLOOP[pairs]"]) - GEN_VS_PAIRS_NS, 3),
    "FORGPREP_INEXT": S(oc["ipairs() call + FORGPREP_INEXT"] - 20.0),
    "FORGPREP_NEXT": S(oc["pairs() call + FORGPREP_NEXT"] - 20.0),
    # calls: a Lua call+return, split 60/40. In-context value (see CALL_CONTEXT_NS), not the unrolled microbench.
    "CALL": round(CALL_CONTEXT_NS * 0.6, 3), "CALLFB": round(CALL_CONTEXT_NS * 0.6, 3),
    "RETURN": round(CALL_CONTEXT_NS * 0.4, 3), "NAMECALL": S(oc["NAMECALL"]),
    "GETVARARGS": S(oc["CALL+RETURN[vararg ...]"] - oc["CALL+RETURN[Lua 1->1]"]), "PREPVARARGS": S(1.0),
    "CLOSEUPVALS": S(2.0), "NOP": 0.0, "BREAK": 0.0, "COVERAGE": 0.0,
}
CALL_NS = ops["CALL"]
# Luau 0.750: pcall(f) compiles to FASTPCALL, which calls f directly (no GETIMPORT, no C call event). The
# "pcall(f0) total" key holds FASTPCALL plus f0's RETURN; the scorer charges that RETURN on its own.
ops["FASTPCALL"] = round(S(oc["pcall(f0) total"]) - ops["RETURN"], 3)
variants = {
    "POWK_GENERIC": S((oc["POWK[^1.7 generic]"] + oc["POWK[^4 generic]"]) / 2),  # exponent not 2, 0.5 or 3
    "POWK_2": S(oc["POWK[^2]"]), "POWK_0.5": S(oc["POWK[^0.5]"]), "POWK_3": S(oc["POWK[^3]"]),
    "CONCAT_PER_EXTRA_PART": S((oc["CONCAT[14 parts, 35 chars]"] - oc["CONCAT[2 short]"]) / 12),
    "FORGLOOP_IPAIRS": S(oc["FORGLOOP[ipairs]"]), "FORGLOOP_PAIRS": S(oc["FORGLOOP[pairs]"]),
    "JUMPIF_TAKEN": S(oc["JUMPIF[taken]"]), "JUMPIFNOT_TAKEN": S(oc["JUMPIFNOT[taken]"]),
    "JUMPIFNOTLT_TAKEN": S(oc["JUMPIFNOTLT[taken]"]), "JUMPIFNOTEQ_TAKEN": S(oc["JUMPIFNOTEQ[taken]"]),
}
FC = {"math.abs": "MATH_ABS", "math.floor": "MATH_FLOOR", "math.sqrt": "MATH_SQRT", "math.max": "MATH_MAX",
      "math.max(a,1)": "MATH_MAX", "math.clamp": "MATH_CLAMP", "type": "TYPE", "typeof": "TYPEOF", "rawget": "RAWGET",
      "bit32.band": "BIT32_BAND", "math.sin": "MATH_SIN", "string.byte": "STRING_BYTE", "string.len": "STRING_LEN",
      "vector.dot": "VECTOR_DOT", "vector.magnitude": "VECTOR_MAGNITUDE", "Vector3.new": "VECTOR",
      "string.sub(s,1,2)": "STRING_SUB", "tostring(a) number": "TOSTRING", "table.clear": "TABLE_CLEAR"}
builtins = {}
for k, v in oc.items():
    if k.startswith("FASTCALL") and "[" in k:
        name = k[k.index("[") + 1:-1]
        if name in FC:
            builtins.setdefault(FC[name], S(v))
builtins["TOSTRING"] = S(oc["FASTCALL1[tostring(a) number]"] - NOGC_B * 32)
# table.create(4) allocates a 48 B table and a 64 B array: the allocation is charged separately
builtins["TABLE_CREATE"] = S(max(oc["FASTCALL1[table.create]"] - NOGC_B * 112 - 35.0, 1.0))
# similar-cost families not measured one by one
for b in ("MATH_CEIL", "MATH_SIGN", "MATH_ROUND", "BIT32_BNOT", "RAWLEN", "RAWEQUAL", "VECTOR_NORMALIZE", "VECTOR_ABS",
          "VECTOR_FLOOR", "VECTOR_CEIL"):
    builtins.setdefault(b, builtins["MATH_ABS"])
for b in ("MATH_MIN", "BIT32_BOR", "BIT32_BXOR", "BIT32_LSHIFT", "BIT32_RSHIFT", "BIT32_ARSHIFT", "BIT32_BTEST",
          "VECTOR_CROSS", "VECTOR_MIN", "VECTOR_MAX", "RAWSET", "MATH_FMOD"):
    builtins.setdefault(b, builtins["MATH_MAX"])
for b in ("MATH_COS", "MATH_TAN", "MATH_ASIN", "MATH_ACOS", "MATH_ATAN", "MATH_ATAN2", "MATH_EXP", "MATH_LOG",
          "MATH_LOG10", "MATH_SINH", "MATH_COSH", "MATH_TANH", "MATH_POW"):
    builtins.setdefault(b, builtins["MATH_SIN"])
builtins["MATH_POW"] = variants["POWK_GENERIC"]
builtins["TABLE_INSERT"] = S(13.0)
builtins["_default"] = S(9.0)

cfun = {  # extra cost of the C function body beyond the CALL instruction
    "next": S(oc["CALL[C next]"] - CALL_NS / scale), "select": S(oc["CALL[C select]"] - CALL_NS / scale),
    "ipairs": S(20.0 - CALL_NS / scale), "pairs": S(20.0 - CALL_NS / scale),
    "pcall": S(oc["pcall(f0) total"] - oc["CALL+RETURN[Lua 1->1]"]),
    "len": S(oc["NAMECALL+CALL[string :len]"] - oc["NAMECALL"] - CALL_NS / scale),
    "byte": S(oc["NAMECALL+CALL[string :byte]"] - oc["NAMECALL"] - CALL_NS / scale),
    "rep": S(55.0), "concat": S(95.0), "clear": S(2.0), "create": 0.0, "print": S(3000.0), "_default": S(25.0),
}

A = api
api_cat = {
    "get": {"Name": A["get Name"], "Transparency": A["get Transparency"], "Anchored": A["get Anchored"],
            "Position": A["get Position"], "CFrame": A["get CFrame"], "Size": A["get Size"], "Parent": A["get Parent"],
            "Color": A["get Color"], "_child": A["get child by name model.C5"], "_event": A["get event part.Touched"],
            "_default": S(120.0)},
    "set": {"Transparency": A["set Transparency"], "Anchored": A["set Anchored"], "Position": A["set Position"],
            "CFrame": A["set CFrame"], "Name": A["set Name"], "Color": A["set Color"], "_default": S(200.0)},
    "call": {"FindFirstChild": A["FindFirstChild hit"], "FindFirstChildOfClass": A["FindFirstChildOfClass"],
             "GetChildren": A["GetChildren (11)"], "GetDescendants": A["GetDescendants (11)"], "IsA": A["IsA BasePart"],
             "GetAttribute": A["GetAttribute"], "SetAttribute": A["SetAttribute"], "GetService": A["GetService"],
             "GetFullName": A["GetFullName"], "Clone": A["Clone part"], "WaitForChild": A["FindFirstChild hit"],
             "FindFirstChildWhichIsA": A["FindFirstChildOfClass"], "_default": S(250.0)},
    "ctor": {"Instance_new": A["Instance.new Part"], "CFrame_new": A["CFrame.new(a,2,3)"],
             "CFrame_Angles": A["CFrame.Angles"], "Color3_new": A["Color3.new"], "Color3_fromRGB": A["Color3.fromRGB"],
             "_default": S(60.0)},
    "cframe_call": {"Inverse": A["cf:Inverse()"], "Lerp": A["cf:Lerp(cf2,0.5)"],
                    "PointToObjectSpace": A["cf:PointToObjectSpace(v)"], "ToObjectSpace": A["cf:ToObjectSpace(cf2)"],
                    "_default": S(60.0)},
    "cframe_get": S(A["cf.Position"] - oc["GETTABLEKS"]),
    "arith": S(api_raw["cf * cf2"]),                          # CFrame * CFrame (new CFrame)
    "arith_v": S((api_raw["cf * v"] + api_raw["cf + v"]) / 2),   # CFrame * Vector3, CFrame + Vector3
    "_note": "get/set by member name (per access), call by method name (whole obj:M(...) statement), ctor by mock "
             "function name; property costs on detached Parts in Edit mode (parented parts may cost more to write)",
}
events = {
    "index_table": S(oc["GETTABLEKS[__index]"] - oc["GETTABLEKS"]),       # per __index level, GET*
    "index_table_namecall": S(oc["NAMECALL[__index]"] - oc["NAMECALL"]),   # NAMECALL, exactly one __index level
    # NAMECALL with >= 2 __index levels leaves the fast path: charged index_table per level (robloxcases dinst:get())
    "index_fn": S(oc["CALL+RETURN[Lua 1->1]"]),                            # __index function call overhead
    "key_miss": S(oc["GETTABLEKS[miss]"] - oc["GETTABLEKS"]),
    "vector_prop": S(oc["GETTABLEKS[vector .Magnitude]"] - oc["GETTABLEKS"]),
    "vector_namecall": S(oc["NAMECALL+CALL[vector :Dot]"] - oc["NAMECALL"] - CALL_NS / scale),
    "len_string": S(oc["LENGTH[str]"] - oc["LENGTH"]),
}

# Measured separately (Bench runs and the opsuite's allocation tests), not refitted per version.
ALLOC_GC = {"per_byte": 1.39, "per_extra_block": 45.0}   # amortized, collector included, long-run mean
ALLOC_NOGC = {"per_byte": 0.30, "per_extra_block": 35.0}  # what a min-of-trials microbenchmark sees
MISPREDICT_NS, SUBNORMAL_NS, HASH_NUMERIC_KEY_NS = 13.0, 55.0, 14.0
SLOW_PATH_NS = 25.0  # metamethod or non-fast-path arithmetic and indexing, per occurrence, without the metamethod body
SIGNALS = ["Activated", "AncestryChanged", "ChildAdded", "ChildRemoved", "CharacterAdded", "Changed",
           "DescendantAdded", "DescendantRemoving", "Destroying", "Died", "Event", "Heartbeat", "InputBegan",
           "InputEnded", "MouseButton1Click", "OnClientEvent", "OnServerEvent", "PlayerAdded", "PlayerRemoving",
           "PostSimulation", "PreSimulation", "RenderStepped", "Stepped", "TouchEnded", "Touched"]
# Relative uncertainty of each cost category before the verdict's multiplier: VM throughput is the best-measured
# part; allocation, branch prediction and the Roblox API are noisier. NONCANCEL: the share of a cost two versions
# have in common that does not cancel between them.
REL_SIGMA = {"vm_issue": 0.04, "vm_stall": 0.10, "alloc": 0.30, "calls": 0.12, "roblox_api": 0.12, "branch": 0.30,
             "data": 0.30, "index": 0.12}
NONCANCEL = {"vm_issue": 0.3, "vm_stall": 0.3, "alloc": 1.0, "calls": 0.3, "roblox_api": 0.3, "branch": 0.7,
             "data": 0.5, "index": 0.3}


def op_table():
    """Every opcode key lms prices: the fitted ones from the simulator, the rest serial (issue = latency)."""
    table = {k: v for k, v in fit["ops"].items() if k != "_sf"}
    for op, c in ops.items():
        table.setdefault(op, {"I": c, "L": c, "O": 0.0})
    for k in ("POWK_GENERIC", "POWK_2", "POWK_0.5", "POWK_3", "FORGLOOP_IPAIRS", "FORGLOOP_PAIRS"):
        table[k] = {"I": variants[k], "L": variants[k], "O": 0.0}
    # Builtins by name, so a Luau release that renumbers them keeps their costs. The fit names them by id.
    names = common.builtin_names()
    for k in list(table):
        base, sep, tail = k.partition("#")
        if sep and tail.isdigit():
            table[base + "#" + names[int(tail)]] = table.pop(k)
    for name in filter(None, names):
        c = builtins.get(name, builtins["_default"])
        for fc in ("FASTCALL", "FASTCALL1", "FASTCALL2", "FASTCALL2K", "FASTCALL3"):
            table.setdefault(f"{fc}#{name}", {"I": c, "L": c, "O": 0.0})
    return {k: [round(v["I"], 6), round(v["L"], 6), round(v.get("O", 0.0), 6)] for k, v in table.items()}


def main(argv):
    """python model.py [--status STATUS] [--anchors FIT]: writes ../lms/data/model.json."""
    meta = dict(META)
    if "--status" in argv:
        meta["status"] = argv[argv.index("--status") + 1]
    anchored = json.load(open(argv[argv.index("--anchors") + 1])) if "--anchors" in argv else None
    if anchored:
        # A Luau release rescaled from the anchors (lms anchors fit --json): category factors on top of the costs
        # calibrated on META's Luau version, which an older lms would ignore.
        meta.update(status="anchored", min_lms_version="1.3.0", luau_tag=anchored["luau_tag"],
                    studio_version=anchored["studio_version"],
                    anchored=f"{date.today().isoformat()}, {len(anchored['anchors'])} anchors in Studio "
                             f"{anchored['studio_version']}, costs calibrated on Luau {META['luau_tag']}")
    unit_ns = ops["LOADNIL"]
    model = {
        "unit": "1 VM cycle = the cost of LOADNIL, the cheapest bytecode. unit_ns is that cycle in nanoseconds of real "
                "code on the calibration machine, the scale every cost in this file uses and the one lms prints times "
                "with. Timed alone with the per-instruction harness, LOADNIL reads loadnil_isolated_ns: that harness "
                "reads every instruction about 11% higher than real code built from the same instructions runs "
                "(harness_scale), so both numbers describe the same machine.",
        "unit_ns": unit_ns,
        "loadnil_isolated_ns": round(json.load(open(common.data("opcode_costs.json")))["unit_ns"], 3),
        "harness_scale": round(scale, 4),
        "meta": meta,
        "window": fit["W"],
        "store_forward_ns": fit["ops"]["_sf"]["L"],
        "slow_path_ns": SLOW_PATH_NS,
        "mispredict_ns": MISPREDICT_NS,
        "subnormal_ns": SUBNORMAL_NS,
        "hash_numeric_key_ns": HASH_NUMERIC_KEY_NS,
        "alloc_gc": ALLOC_GC,
        "alloc_nogc": ALLOC_NOGC,
        "ops": op_table(),
        "cfunctions": cfun,
        "events": events,
        "variants": variants,
        "api": {k: v for k, v in api_cat.items() if k != "_note"},
        "signals": sorted(SIGNALS),
        **({"category_scale": {k: round(v, 4) for k, v in anchored["category_scale"].items()}} if anchored else {}),
        "verdict": {"k": json.load(open(common.data("verdict.json")))["k"], "noise": 0.02, "rel_sigma": REL_SIGMA,
                    "noncancel": NONCANCEL},
    }
    json.dump(model, open(common.MODEL_JSON, "w"), indent=1)
    print(f"{common.MODEL_JSON}: {len(model['ops'])} op entries, 1 VM cycle = {unit_ns} ns, scale {scale:.4f}")


if __name__ == "__main__":
    main(sys.argv[1:])
