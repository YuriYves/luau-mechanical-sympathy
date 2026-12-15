"""Per-opcode suite: what each Luau instruction costs in Roblox Studio.

Each test is (name, body, U). Studio runs `for i = 1, N do <body x U> end` inside a function and subtracts the
same loop with an empty body, giving ns per copy of the body. lms runs the same chunk locally (N = 40 minus
N = 10, minus the empty loop, divided by U) to get the exact opcodes each copy executes, branches included.
`solve` fits a cost per opcode (and per measured variant) by least squares on relative error.

usage:
  python suite.py export                write studio/opcode_tests.luau (load it into the harness, see README)
  python suite.py comp [--fresh]        executed opcodes per test, cached in data/opcode_comp.json
  python suite.py solve [RESULTS...]    fit data/opcode_costs.json from Studio results (default data/studio_opcodes.txt)
"""
import json, os, sys

import numpy as np

import common

OUTER = """local u1, u2 = 1, 2
u1, u2 = u1, u2
__lms_g = 1
local function f0() end
local function f1(x) return x end
local function f2(x, y) return x, y end
local function f3(x, y, z) return x end
local function fv(...) return ... end
local function fvn(...) local p, q = ... return p end
local obj = {v = 1}
function obj:m() return self.v end
local Proto = {v = 1}
Proto.__index = Proto
function Proto.m(self) return self.v end
"""

INNER = """local a, b, c, d = 1.5, 2.25, 3, 7
local k1, k2, ks, ksy = 2, 5, "x", "y"
local s, s2 = "abc", "de"
local t = {1, 2, 3, 4, 5, 6, 7, 8, x = 1, y = 2}
local t4 = {1, 2, 3, 4}
local e = {}
local bt, bf, nl = true, false, nil
local v, w = Vector3.new(1, 2, 3), Vector3.new(4, 5, 6)
local inst = setmetatable({}, Proto)
local x1, x2, x3, x4 = 0, 0, 0, 0
a, b, c, d, k1, k2, ks, ksy, s, s2, t, t4, e, bt, bf, nl, v, w, inst = a, b, c, d, k1, k2, ks, ksy, s, s2, t, t4, e, bt, bf, nl, v, w, inst
"""

T = []


def t(name, body, U=8):
    T.append((name, body, U))


# ---------------- loads / moves
t("LOADNIL", "x1 = nil x2 = nil x3 = nil x4 = nil")
t("LOADB", "x1 = true x2 = false x3 = true x4 = false")
t("LOADN", "x1 = 1 x2 = 2 x3 = 3 x4 = 4")
t("LOADK num", "x1 = 0.5 x2 = 1.5 x3 = 2.5 x4 = 3.5")
t("LOADK str", "x1 = 'p' x2 = 'q' x3 = 'r' x4 = 's'")
t("MOVE", "x1 = a x2 = b x3 = c x4 = d")
t("MOVE chain", "x1 = a a = x1 x1 = a a = x1")
t("GETUPVAL", "x1 = u1 x2 = u2 x3 = u1 x4 = u2")
t("SETUPVAL", "u1 = a u2 = b u1 = c u2 = d")
t("GETIMPORT", "x1 = math x2 = print x3 = math.abs x4 = string.len")
t("GETIMPORT math.pi", "x1 = math.pi x2 = math.huge x3 = math.pi x4 = math.huge")
t("GETGLOBAL", "x1 = __lms_g x2 = __lms_g x3 = __lms_g x4 = __lms_g")
t("SETGLOBAL", "__lms_g = a __lms_g = b __lms_g = c __lms_g = d")
# ---------------- tables
t("GETTABLEN", "x1 = t[1] x2 = t[2] x3 = t[3] x4 = t[4]")
t("SETTABLEN", "t[1] = a t[2] = b t[3] = c t[4] = d")
t("GETTABLEKS", "x1 = t.x x2 = t.y x3 = t.x x4 = t.y")
t("SETTABLEKS", "t.x = a t.y = b t.x = c t.y = d")
t("GETTABLEKS miss", "x1 = t.zz x2 = t.ww x3 = t.zz x4 = t.ww")
t("GETTABLEKS __index tbl", "x1 = inst.v x2 = inst.v x3 = inst.v x4 = inst.v")
t("GETTABLE num", "x1 = t[k1] x2 = t[k2] x3 = t[k1] x4 = t[k2]")
t("SETTABLE num", "t[k1] = a t[k2] = b t[k1] = c t[k2] = d")
t("GETTABLE str", "x1 = t[ks] x2 = t[ksy] x3 = t[ks] x4 = t[ksy]")
t("SETTABLE str", "t[ks] = a t[ksy] = b t[ks] = c t[ksy] = d")
t("LENGTH table", "x1 = #t x2 = #t4 x3 = #t x4 = #t4")
t("LENGTH string", "x1 = #s x2 = #s2 x3 = #s x4 = #s2")
t("NEWTABLE {}", "x1 = {}", 4)
t("DUPTABLE {x=1,y=2}", "x1 = {x = 1, y = 2}", 4)
t("DUPTABLE {x=a}", "x1 = {x = a}", 4)
t("SETLIST {a,b,c,d}", "x1 = {a, b, c, d}", 4)
t("DUPCLOSURE", "x1 = function() return 1 end", 4)
t("NEWCLOSURE+CAPTURE ref", "x2 = a x1 = function() return x2 end", 4)
# ---------------- arithmetic: throughput (independent) and latency (chain)
for op, sym in [("ADD", "+"), ("SUB", "-"), ("MUL", "*"), ("DIV", "/"), ("MOD", "%"), ("IDIV", "//"), ("POW", "^")]:
    t(op, f"x1 = a {sym} b x2 = c {sym} d x3 = a {sym} c x4 = b {sym} d")
    t(op + "K", f"x1 = a {sym} 3 x2 = b {sym} 3 x3 = c {sym} 3 x4 = d {sym} 3")
    t(op + " chain", f"x1 = a {sym} b x1 = x1 {sym} b x1 = x1 {sym} b x1 = x1 {sym} b")
t("POWK ^2", "x1 = a ^ 2 x2 = b ^ 2 x3 = c ^ 2 x4 = d ^ 2")
t("POWK ^0.5", "x1 = a ^ 0.5 x2 = b ^ 0.5 x3 = c ^ 0.5 x4 = d ^ 0.5")
t("SUBRK", "x1 = 1 - a x2 = 1 - b x3 = 1 - c x4 = 1 - d")
t("DIVRK", "x1 = 1 / a x2 = 1 / b x3 = 1 / c x4 = 1 / d")
t("MINUS", "x1 = -a x2 = -b x3 = -c x4 = -d")
t("NOT", "x1 = not a x2 = not bt x3 = not nl x4 = not bf")
t("AND", "x1 = a and b x2 = c and d x3 = bt and a x4 = bf and b")
t("OR", "x1 = nl or b x2 = bf or d x3 = a or b x4 = c or d")
t("ANDK", "x1 = a and 1 x2 = b and 2 x3 = c and 1 x4 = d and 2")
t("ORK", "x1 = nl or 1 x2 = bf or 2 x3 = a or 1 x4 = b or 2")
t("CONCAT 2", "x1 = s .. s2 x2 = s2 .. s", 4)
t("CONCAT 3", "x1 = s .. s2 .. s", 4)
# ---------------- vectors (Roblox native Vector3)
t("ADD vector", "x1 = v + w x2 = w + v x3 = v + w x4 = w + v")
t("MUL vector*num", "x1 = v * a x2 = w * b x3 = v * a x4 = w * b")
t("GETTABLEKS vector .X", "x1 = v.X x2 = w.Y x3 = v.Z x4 = w.X")
t("Vector3.new", "x1 = Vector3.new(a, b, c) x2 = Vector3.new(b, c, d)")
# ---------------- branches (predictable)
t("JUMPIFNOT fall", "if bt then x1 = 1 end if bt then x2 = 1 end")
t("JUMPIFNOT taken", "if bf then x1 = 1 end if bf then x2 = 1 end")
t("JUMPIF fall", "if not bf then x1 = 1 end if not bf then x2 = 1 end")
t("JUMPIF taken", "if not bt then x1 = 1 end if not bt then x2 = 1 end")
t("JUMPIFNOTLT fall", "if a < b then x1 = 1 end if c < d then x2 = 1 end")
t("JUMPIFNOTLT taken", "if b < a then x1 = 1 end if d < c then x2 = 1 end")
t("JUMPIFNOTLE fall", "if a <= b then x1 = 1 end if c <= d then x2 = 1 end")
t("JUMPIFNOTEQ fall", "if a == a then x1 = 1 end if c == c then x2 = 1 end")
t("JUMPIFNOTEQ taken", "if a == b then x1 = 1 end if c == d then x2 = 1 end")
t("JUMPXEQKN", "if a == 1 then x1 = 1 end if c == 1 then x2 = 1 end")
t("JUMPXEQKS", "if s == 'abc' then x1 = 1 end if s2 == 'abc' then x2 = 1 end")
t("JUMPXEQKNIL", "if nl == nil then x1 = 1 end if a == nil then x2 = 1 end")
t("JUMPXEQKB", "if bt == true then x1 = 1 end if bf == true then x2 = 1 end")
t("JUMP (if/else)", "if bt then x1 = 1 else x1 = 2 end if bt then x2 = 1 else x2 = 2 end")
# ---------------- loops
t("inner for 1,2 (empty)", "for j = 1, 2 do end", 4)
t("inner for 1,4 (empty)", "for j = 1, 4 do end", 4)
t("while j<2 (JUMPBACK)", "local j = 0 while j < 2 do j += 1 end", 4)
t("for in t4 (generalized)", "for _, q in t4 do end", 2)
t("for in ipairs(t4)", "for _, q in ipairs(t4) do end", 2)
t("for in pairs(t4)", "for _, q in pairs(t4) do end", 2)
# ---------------- calls
t("CALL f0()", "f0() f0()", 4)
t("CALL f1(a)", "x1 = f1(a) x2 = f1(b)", 4)
t("CALL f2(a,b) 2 ret", "x1, x2 = f2(a, b)", 4)
t("CALL f3(a,b,c)", "x1 = f3(a, b, c)", 4)
t("CALL vararg fv(a)", "x1 = fv(a)", 4)
t("CALL vararg fvn(a,b)", "x1 = fvn(a, b)", 4)
t("NAMECALL obj:m()", "x1 = obj:m()", 4)
t("NAMECALL inst:m() __index", "x1 = inst:m()", 4)
t("C call next(e)", "x1 = next(e) x2 = next(e)", 4)
t("C call select('#',a,b)", "x1 = select('#', a, b)", 4)
t("pcall(f0)", "pcall(f0)", 4)
t("FASTCALL1 math.abs", "x1 = math.abs(a) x2 = math.abs(b)", 4)
t("FASTCALL1 math.floor", "x1 = math.floor(a) x2 = math.floor(b)", 4)
t("FASTCALL1 math.sqrt", "x1 = math.sqrt(a) x2 = math.sqrt(b)", 4)
t("FASTCALL2 math.max", "x1 = math.max(a, b) x2 = math.max(c, d)", 4)
t("FASTCALL2K math.max(a,1)", "x1 = math.max(a, 1) x2 = math.max(c, 1)", 4)
t("FASTCALL3 math.clamp", "x1 = math.clamp(a, b, d) x2 = math.clamp(c, b, d)", 4)
t("FASTCALL1 type", "x1 = type(a) x2 = type(t)", 4)
t("FASTCALL1 typeof", "x1 = typeof(a) x2 = typeof(v)", 4)
t("FASTCALL2 rawget", "x1 = rawget(t, k1) x2 = rawget(t, k2)", 4)
t("FASTCALL2 bit32.band", "x1 = bit32.band(c, d) x2 = bit32.band(d, c)", 4)
t("FASTCALL1 math.sin", "x1 = math.sin(a) x2 = math.sin(b)", 4)
t("FASTCALL2 string.byte", "x1 = string.byte(s, 1) x2 = string.byte(s2, 1)", 4)
t("FASTCALL1 string.len", "x1 = string.len(s) x2 = string.len(s2)", 4)
t("FASTCALL1 table.create", "x1 = table.create(4)", 4)  # FASTCALL since Luau 0.744
t("FASTCALL1 table.clear", "table.clear(e)", 4)
t("vector.dot", "x1 = vector.dot(v, w) x2 = vector.dot(w, v)", 4)
t("vector.magnitude", "x1 = vector.magnitude(v) x2 = vector.magnitude(w)", 4)
t("v.Magnitude (property)", "x1 = v.Magnitude x2 = w.Magnitude", 4)
t("v:Dot(w) (method)", "x1 = v:Dot(w) x2 = w:Dot(v)", 4)
# ---------------- second batch (separating loop prep/step, strings, comparisons as values)
t("for in t (generalized, 10)", "for _, q in t do end", 2)
t("for in ipairs(t) (8)", "for _, q in ipairs(t) do end", 2)
t("for in pairs(t) (10)", "for _, q in pairs(t) do end", 2)
t("for in e (generalized, empty)", "for _, q in e do end", 2)  # separates FORGPREP from the per-item step
t("inner for 1,8 (empty)", "for j = 1, 8 do end", 4)
t("s:len() NAMECALL string", "x1 = s:len() x2 = s2:len()", 4)
t("s:byte(1) NAMECALL string", "x1 = s:byte(1) x2 = s2:byte(1)", 4)
t("string.sub(s,1,2)", "x1 = string.sub(s, 1, 2) x2 = string.sub(s2, 1, 1)", 4)
t("x = a == b (bool value)", "x1 = a == b x2 = c == d", 8)
t("x = a < b (bool value)", "x1 = a < b x2 = c < d", 8)
t("t4[#t4] last elem", "x1 = t4[#t4] x2 = t4[#t4]", 8)
t("tostring(a) number", "x1 = tostring(a)", 4)
t("x = if bt then a else b", "x1 = if bt then a else b x2 = if bf then a else b", 8)
t("local multiple assign", "x1, x2, x3, x4 = a, b, c, d", 8)
t("swap", "a, b = b, a", 8)
t("POWK ^1.7", "x1 = a ^ 1.7 x2 = b ^ 1.7 x3 = c ^ 1.7 x4 = d ^ 1.7", 8)
t("POWK ^4", "x1 = a ^ 4 x2 = b ^ 4 x3 = c ^ 4 x4 = d ^ 4", 8)
t("POW int exp var", "x1 = a ^ k1 x2 = b ^ k1 x3 = c ^ k1 x4 = d ^ k1", 8)
t("CONCAT 2 long", "x1 = s .. s2 .. s .. s2 .. s .. s2 .. s .. s2 .. s .. s2 .. s .. s2 .. s .. s2", 4)
t("MOVE indep 8", "x1 = a x2 = b x3 = c x4 = d x1 = b x2 = c x3 = d x4 = a", 8)


def chunk(body, U):
    rep = "\n".join([body] * U) if body else ""
    inner = "\n".join("  " + l for l in INNER.splitlines())
    return (f"{OUTER}return function(N)\n{inner}\n  for i = 1, N do\n{rep}\n  end\n"
            f"  return x1, x2, x3, x4\nend\n")


def export(path):
    rows = ",\n".join("{%s,%s,%d}" % (json.dumps(n), json.dumps(b), U) for n, b, U in T)
    src = ("-- generated by suite.py export\nlocal OUTER = %s\nlocal INNER = %s\nreturn {\n%s\n}, OUTER, INNER\n"
           % (json.dumps(OUTER), json.dumps(INNER), rows))
    open(path, "w", encoding="utf-8").write(src)


def trace_counts(body, U, N):
    """{opcode: [executions, mispredictions, allocated bytes]} for one run of the chunk with N iterations."""
    src = "--!optimize 1\nlocal f = (function()\n" + chunk(body, U) + "end)()\nf(%d)\n" % N
    out = {}
    for proto in common.lms_json(["trace", "-O1"], src)["protos"]:
        for row in proto["ins"]:
            ev = out.setdefault(row[1], [0, 0, 0])
            ev[0] += row[2]
            ev[1] += row[4]
            ev[2] += row[7]
    return out


def composition(body, U):
    hi, lo = trace_counts(body, U, 40), trace_counts(body, U, 10)
    ehi, elo = trace_counts("", 1, 40), trace_counts("", 1, 10)
    zero = [0] * 3
    comp, mis, alloc = {}, 0.0, 0.0
    for op in set(hi) | set(lo) | set(ehi):
        n = (hi.get(op, zero)[0] - lo.get(op, zero)[0]) - (ehi.get(op, zero)[0] - elo.get(op, zero)[0])
        n /= 30.0 * U
        if abs(n) > 1e-9:
            comp[op] = round(n, 4)
        mis += (hi.get(op, zero)[1] - lo.get(op, zero)[1]) / (30.0 * U)
        alloc += (hi.get(op, zero)[2] - lo.get(op, zero)[2]) / (30.0 * U)
    return comp, round(mis, 3), round(alloc, 1)


# Tests lms cannot run (Vector3 members the mock does not implement): composition read from the bytecode.
MANUAL = {"v.Magnitude (property)": {"GETTABLEKS": 2.0},
          "v:Dot(w) (method)": {"MOVE": 2.0, "NAMECALL": 2.0, "CALL": 2.0}}


def comp_all(path, fresh=False):
    res = {} if fresh or not os.path.exists(path) else json.load(open(path))
    for n, b, U in T:
        if n in res:
            continue
        if n in MANUAL:
            res[n] = {"comp": MANUAL[n], "mispredict": 0.0, "alloc": 0.0, "manual": True}
        else:
            comp, mis, alloc = composition(b, U)
            res[n] = {"comp": comp, "mispredict": mis, "alloc": alloc}
        print(f"{n:30s} {res[n]['comp']}")
    json.dump(res, open(path, "w"), indent=1)


# Which executed opcodes of a test are a *variant* (own cost key) instead of the generic opcode.
def keymap(name, op):
    n = name
    if op == "CALLFB":  # Luau >= 0.750: executes as CALL in the interpreter (feedback slot sealed on first call)
        op = "CALL"
    if n.endswith(" chain"):
        return op + "[lat]"
    special = {
        "GETTABLEKS miss": {"GETTABLEKS": "GETTABLEKS[miss]"},
        "GETTABLEKS __index tbl": {"GETTABLEKS": "GETTABLEKS[__index]"},
        "GETTABLE str": {"GETTABLE": "GETTABLE[str]"},
        "SETTABLE str": {"SETTABLE": "SETTABLE[str]"},
        "LENGTH string": {"LENGTH": "LENGTH[str]"},
        "DUPTABLE {x=1,y=2}": {"DUPTABLE": "DUPTABLE[2 const]"},
        "SETLIST {a,b,c,d}": {"NEWTABLE": "NEWTABLE+SETLIST[4]", "SETLIST": "NEWTABLE+SETLIST[4]"},
        "POWK": {"POWK": "POWK[^3]"},
        "POWK ^2": {"POWK": "POWK[^2]"},
        "POWK ^1.7": {"POWK": "POWK[^1.7 generic]"},
        "POWK ^4": {"POWK": "POWK[^4 generic]"},
        "POW int exp var": {"POW": "POW[a^k, k=2 var]"},
        "CONCAT 2": {"CONCAT": "CONCAT[2 short]"},
        "CONCAT 3": {"CONCAT": "CONCAT[3 short]"},
        "CONCAT 2 long": {"CONCAT": "CONCAT[14 parts, 35 chars]"},
        "POWK ^0.5": {"POWK": "POWK[^0.5]"},
        "ADD vector": {"ADD": "ADD[vector]"},
        "MUL vector*num": {"MUL": "MUL[vector]"},
        "GETTABLEKS vector .X": {"GETTABLEKS": "GETTABLEKS[vector .X]"},
        "Vector3.new": {"FASTCALL3": "FASTCALL3[Vector3.new]"},
        "JUMPIFNOT taken": {"JUMPIFNOT": "JUMPIFNOT[taken]"},
        "JUMPIF taken": {"JUMPIF": "JUMPIF[taken]"},
        "JUMPIFNOTLT taken": {"JUMPIFNOTLT": "JUMPIFNOTLT[taken]"},
        "JUMPIFNOTEQ taken": {"JUMPIFNOTEQ": "JUMPIFNOTEQ[taken]"},
        "JUMPXEQKN": {"JUMPXEQKN": "JUMPXEQKN[taken]"},
        "while j<2 (JUMPBACK)": {"JUMPIFNOTLT": "JUMPIFNOTLT[mix]"},
        "for in t4 (generalized)": {"FORGLOOP": "FORGLOOP[gen]"},
        "for in e (generalized, empty)": {"FORGLOOP": "FORGLOOP[gen]"},
        # t holds 8 array items and 2 hash keys. Under Luau 0.750 this test went from 76.7 to 81.1 ns while the
        # array-only t4 test did not move, so the mixed walk gets its own key and FORGLOOP[gen] stays an array step.
        "for in t (generalized, 10)": {"FORGLOOP": "FORGLOOP[gen, 8 array + 2 hash]"},
        "for in ipairs(t4)": {"FORGLOOP": "FORGLOOP[ipairs]", "CALL": "ipairs() call + FORGPREP_INEXT", "FORGPREP_INEXT": "ipairs() call + FORGPREP_INEXT"},
        "for in ipairs(t) (8)": {"FORGLOOP": "FORGLOOP[ipairs]", "CALL": "ipairs() call + FORGPREP_INEXT", "FORGPREP_INEXT": "ipairs() call + FORGPREP_INEXT"},
        "for in pairs(t4)": {"FORGLOOP": "FORGLOOP[pairs]", "CALL": "pairs() call + FORGPREP_NEXT", "FORGPREP_NEXT": "pairs() call + FORGPREP_NEXT"},
        "for in pairs(t) (10)": {"FORGLOOP": "FORGLOOP[pairs]", "CALL": "pairs() call + FORGPREP_NEXT", "FORGPREP_NEXT": "pairs() call + FORGPREP_NEXT"},
        "CALL f0()": {"CALL": "CALL+RETURN[Lua 0->0]", "RETURN": "CALL+RETURN[Lua 0->0]"},
        "CALL f1(a)": {"CALL": "CALL+RETURN[Lua 1->1]", "RETURN": "CALL+RETURN[Lua 1->1]"},
        "CALL f2(a,b) 2 ret": {"CALL": "CALL+RETURN[Lua 2->2]", "RETURN": "CALL+RETURN[Lua 2->2]"},
        "CALL f3(a,b,c)": {"CALL": "CALL+RETURN[Lua 3->1]", "RETURN": "CALL+RETURN[Lua 3->1]"},
        "CALL vararg fv(a)": {"CALL": "CALL+RETURN[vararg ...]", "RETURN": "CALL+RETURN[vararg ...]", "GETVARARGS": "CALL+RETURN[vararg ...]"},
        "CALL vararg fvn(a,b)": {"CALL": "CALL+RETURN[vararg local p,q=...]", "RETURN": "CALL+RETURN[vararg local p,q=...]", "GETVARARGS": "CALL+RETURN[vararg local p,q=...]"},
        "NAMECALL obj:m()": {"CALL": "CALL+RETURN[Lua 1->1]", "RETURN": "CALL+RETURN[Lua 1->1]"},
        "NAMECALL inst:m() __index": {"CALL": "CALL+RETURN[Lua 1->1]", "RETURN": "CALL+RETURN[Lua 1->1]",
                                      "NAMECALL": "NAMECALL[__index]", "GETTABLEKS": "GETTABLEKS[__index]"},
        "C call next(e)": {"CALL": "CALL[C next]"},
        "C call select('#',a,b)": {"CALL": "CALL[C select]"},
        "pcall(f0)": {"CALL": "pcall(f0) total", "RETURN": "pcall(f0) total", "FASTPCALL": "pcall(f0) total"},
        "v.Magnitude (property)": {"GETTABLEKS": "GETTABLEKS[vector .Magnitude]"},
        "v:Dot(w) (method)": {"NAMECALL": "NAMECALL+CALL[vector :Dot]", "CALL": "NAMECALL+CALL[vector :Dot]"},
        "s:len() NAMECALL string": {"NAMECALL": "NAMECALL+CALL[string :len]", "CALL": "NAMECALL+CALL[string :len]"},
        "s:byte(1) NAMECALL string": {"NAMECALL": "NAMECALL+CALL[string :byte]", "CALL": "NAMECALL+CALL[string :byte]"},
        "x = a == b (bool value)": {"LOADB": "x=(a==b) JUMPIFEQ+LOADB", "JUMPIFEQ": "x=(a==b) JUMPIFEQ+LOADB"},
        "x = a < b (bool value)": {"LOADB": "x=(a<b) JUMPIFLT+LOADB", "JUMPIFLT": "x=(a<b) JUMPIFLT+LOADB"},
        "t4[#t4] last elem": {"LENGTH": "LENGTH[t4]"},
    }
    if n in special and op in special[n]:
        return special[n][op]
    if op.startswith("FASTCALL"):
        return f"{op}[{n.split(' ', 1)[1] if n.startswith('FASTCALL') else n}]"
    return op


def solve(files, comp_path):
    comp = json.load(open(comp_path))
    meas = common.read_results(files)
    rows, ys, names = [], [], []
    keys = []
    for name, info in comp.items():
        if name not in meas:
            continue
        r = {}
        for op, n in info["comp"].items():
            k = keymap(name, op)
            # several opcodes merged into one key (e.g. CALL+RETURN): count the event once
            r[k] = max(r.get(k, 0), n)
        rows.append(r)
        ys.append(meas[name])
        names.append(name)
        for k in r:
            if k not in keys:
                keys.append(k)
    A = np.array([[r.get(k, 0.0) for k in keys] for r in rows])
    y = np.array(ys)
    w = 1.0 / np.maximum(y, 1.0)  # relative error
    x, *_ = np.linalg.lstsq(A * w[:, None], y * w, rcond=None)
    pred = A @ x
    resid = {n: (p - m) / m * 100 for n, p, m in zip(names, pred, y)}
    return dict(zip(keys, x)), resid, {k: int((A[:, i] > 0).sum()) for i, k in enumerate(keys)}


def main(argv):
    cmd = argv[0] if argv else "export"
    if cmd == "export":
        path = os.path.join(common.HERE, "studio", "opcode_tests.luau")
        export(path)
        print(path, len(T), "tests")
    elif cmd == "comp":
        comp_all(common.data("opcode_comp.json"), "--fresh" in argv)
    elif cmd == "solve":
        files = argv[1:] or [common.data("studio_opcodes.txt")]
        cost, resid, nt = solve(files, common.data("opcode_comp.json"))
        unit = cost["LOADNIL"]  # 1 VM cycle = the cheapest directly measured bytecode (pure dispatch)
        print(f"VM cycle = LOADNIL = {unit:.3f} ns")
        for k, v in sorted(cost.items(), key=lambda kv: kv[1]):
            print(f"{k:36s} {v:8.2f} ns {v / unit:8.2f} cyc   tests={nt[k]}")
        print("residuals > 5%:", {n: round(r, 1) for n, r in resid.items() if abs(r) > 5})
        json.dump({"unit_ns": unit, "cost_ns": cost}, open(common.data("opcode_costs.json"), "w"), indent=1)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
