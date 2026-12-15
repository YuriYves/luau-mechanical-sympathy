"""Validation suites: groups of equivalent implementations of the same task, timed in Roblox Studio.

Never used for fitting. Each case is (group, name, setup, body); the body runs once per outer iteration and
folds its result into `acc` so the compiler cannot delete it. REAL_CASES are plain Luau decisions (loops,
math, tables); ROBLOX_CASES are the ones gameplay code faces (Instances, CFrame, OOP, events). Instances are
created detached, never parented into the place.

usage: python cases.py studio [real|roblox]   write studio/<suite>_cases.luau, a script for the Studio command
                                              bar that returns "O2:ns;ns;..." (one value per case, in order)
"""
import os, sys

COMMON = """local data = table.create(64)
for i = 1, 64 do data[i] = (i * 7919) % 101 / 10 end
local acc = 0
"""

REAL_CASES = [
    # ---- sum of an array
    ("sum", "numeric for t[i]", "", "local s = 0\nfor i = 1, #data do s += data[i] end\nacc += s"),
    ("sum", "ipairs", "", "local s = 0\nfor _, v in ipairs(data) do s += v end\nacc += s"),
    ("sum", "pairs", "", "local s = 0\nfor _, v in pairs(data) do s += v end\nacc += s"),
    ("sum", "generalized iter", "", "local s = 0\nfor _, v in data do s += v end\nacc += s"),
    ("sum", "while loop", "", "local s, i, n = 0, 1, #data\nwhile i <= n do s += data[i]; i += 1 end\nacc += s"),
    # ---- squares
    ("square", "x^2", "", "local s = 0\nfor i = 1, 64 do local x = data[i]; s += x ^ 2 end\nacc += s"),
    ("square", "x*x", "", "local s = 0\nfor i = 1, 64 do local x = data[i]; s += x * x end\nacc += s"),
    ("square", "math.pow", "", "local s = 0\nfor i = 1, 64 do local x = data[i]; s += math.pow(x, 2) end\nacc += s"),
    # ---- 2D distance
    ("dist", "math.sqrt", "", "local s = 0\nfor i = 1, 63 do local dx, dy = data[i] - 1, data[i+1] - 2; s += math.sqrt(dx*dx + dy*dy) end\nacc += s"),
    ("dist", "^0.5", "", "local s = 0\nfor i = 1, 63 do local dx, dy = data[i] - 1, data[i+1] - 2; s += (dx*dx + dy*dy) ^ 0.5 end\nacc += s"),
    ("dist", "vector.magnitude", "", "local s = 0\nfor i = 1, 63 do s += vector.magnitude(vector.create(data[i] - 1, data[i+1] - 2, 0)) end\nacc += s"),
    # ---- field access hoisting
    ("fields", "repeated obj.x", "local obj = {x = 1.5, y = 2.5}\n", "local s = 0\nfor i = 1, 64 do s += data[i] * obj.x + obj.y end\nacc += s"),
    ("fields", "hoisted locals", "local obj = {x = 1.5, y = 2.5}\n", "local s = 0\nlocal ox, oy = obj.x, obj.y\nfor i = 1, 64 do s += data[i] * ox + oy end\nacc += s"),
    # ---- building an array
    ("append", "t[#t+1]", "", "local t = {}\nfor i = 1, 32 do t[#t + 1] = i end\nacc += #t"),
    ("append", "table.insert", "", "local t = {}\nfor i = 1, 32 do table.insert(t, i) end\nacc += #t"),
    ("append", "t[i] presized", "", "local t = table.create(32)\nfor i = 1, 32 do t[i] = i end\nacc += #t"),
    ("append", "t[i] no presize", "", "local t = {}\nfor i = 1, 32 do t[i] = i end\nacc += #t"),
    # ---- strings
    ("concat", "s = s .. x", "", "local s = ''\nfor i = 1, 8 do s = s .. 'ab' end\nacc += #s"),
    ("concat", "table.concat", "", "local p = table.create(8)\nfor i = 1, 8 do p[i] = 'ab' end\nacc += #table.concat(p)"),
    ("concat", "string.rep", "", "acc += #string.rep('ab', 8)"),
    # ---- closures
    ("closure", "new closure per iter", "", "local f = function(x) return x + acc end\nacc += f(1) * 0"),
    ("closure", "hoisted function", "local function f(x) return x + 1 end\n", "acc += f(1) * 0"),
    # ---- floor
    ("floor", "math.floor", "", "local s = 0\nfor i = 1, 64 do s += math.floor(data[i]) end\nacc += s"),
    ("floor", "x // 1", "", "local s = 0\nfor i = 1, 64 do s += data[i] // 1 end\nacc += s"),
    # ---- parity
    ("parity", "% 2 == 0", "", "local s = 0\nfor i = 1, 64 do if i % 2 == 0 then s += 1 end end\nacc += s"),
    ("parity", "bit32.band", "", "local s = 0\nfor i = 1, 64 do if bit32.band(i, 1) == 0 then s += 1 end end\nacc += s"),
    # ---- division by constant
    ("divconst", "x / 4", "", "local s = 0\nfor i = 1, 64 do s += data[i] / 4 end\nacc += s"),
    ("divconst", "x * 0.25", "", "local s = 0\nfor i = 1, 64 do s += data[i] * 0.25 end\nacc += s"),
    # ---- method vs function vs field
    ("method", "obj:get()", "local obj = {v = 2}\nfunction obj:get() return self.v end\n", "local s = 0\nfor i = 1, 16 do s += obj:get() end\nacc += s"),
    ("method", "get(obj) local fn", "local obj = {v = 2}\nlocal function get(o) return o.v end\n", "local s = 0\nfor i = 1, 16 do s += get(obj) end\nacc += s"),
    ("method", "obj.v direct", "local obj = {v = 2}\n", "local s = 0\nfor i = 1, 16 do s += obj.v end\nacc += s"),
    # ---- dispatch: if-chain vs lookup table
    ("dispatch", "if chain", "", "local s = 0\nfor i = 1, 64 do local k = i % 4\nif k == 0 then s += 1 elseif k == 1 then s += 2 elseif k == 2 then s += 3 else s += 4 end end\nacc += s"),
    ("dispatch", "lookup table", "local LUT = {[0] = 1, 2, 3, 4}\n", "local s = 0\nfor i = 1, 64 do s += LUT[i % 4] end\nacc += s"),
    # ---- clamp
    ("clamp", "math.clamp", "", "local s = 0\nfor i = 1, 64 do s += math.clamp(data[i], 2, 8) end\nacc += s"),
    ("clamp", "min(max())", "", "local s = 0\nfor i = 1, 64 do s += math.min(math.max(data[i], 2), 8) end\nacc += s"),
    ("clamp", "if/else", "", "local s = 0\nfor i = 1, 64 do local x = data[i]\nif x < 2 then x = 2 elseif x > 8 then x = 8 end\ns += x end\nacc += s"),
    # ---- temporary tables vs multiple returns
    ("tuple", "return {a,b}", "local function mk(a, b) return {a, b} end\n", "local s = 0\nfor i = 1, 16 do local p = mk(i, 2); s += p[1] + p[2] end\nacc += s"),
    ("tuple", "return a, b", "local function mk(a, b) return a, b end\n", "local s = 0\nfor i = 1, 16 do local x, y = mk(i, 2); s += x + y end\nacc += s"),
    # ---- unpredictable vs predictable branch on the same work
    ("branch", "data-dependent if", "", "local s = 0\nfor i = 1, 64 do if data[i] > 5 then s += 1 end end\nacc += s"),
    ("branch", "sorted-data if", "local sorted = table.clone(data)\ntable.sort(sorted)\n", "local s = 0\nfor i = 1, 64 do if sorted[i] > 5 then s += 1 end end\nacc += s"),
]


def chunk(setup, body, n_expr="N"):
    """A chunk that defines bench(N) and returns it."""
    ind = "\n".join("    " + l for l in body.splitlines())
    return f"""{COMMON}{setup}
local function bench(N)
  for it = 1, N do
{ind}
  end
  return acc
end
return bench
"""


SETUP_OOP = """local Class = {}
Class.__index = Class
function Class.new(v) return setmetatable({v = v}, Class) end
function Class:get() return self.v end
local Base = {}
Base.__index = Base
function Base:get() return self.v end
local Derived = setmetatable({}, Base)
Derived.__index = Derived
local inst = Class.new(2)
local dinst = setmetatable({v = 2}, Derived)
local plain = {v = 2, get = Class.get}
"""
SETUP_PARTS = """local model = Instance.new("Model")
local parts = {}
for i = 1, 8 do
  local p = Instance.new("Part")
  p.Name = "P" .. i
  p.Position = Vector3.new(i, 2, 3)
  p:SetAttribute("Hp", i)
  p.Parent = model
  parts[i] = p
end
local byName = {}
for _, p in parts do byName[p.Name] = p end
local names = {"P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8"}
"""
SETUP_VEC = """local vs = table.create(16)
for i = 1, 16 do vs[i] = Vector3.new(i, i * 0.5, 3 - i) end
local target = Vector3.new(1, 2, 3)
"""
SETUP_CF = """local cf = CFrame.new(1, 2, 3) * CFrame.Angles(0.1, 0.2, 0.3)
local offset = CFrame.new(0, 0, -5)
"""
SETUP_STR = """local words = table.create(16)
for i = 1, 16 do words[i] = string.rep("x", i) end
"""
SETUP_MOD = """local M = {}
function M.f(x) return x * 2 + 1 end
"""

ROBLOX_CASES = [
    # ---- OOP method dispatch
    ("oop", "inst:get() __index", SETUP_OOP, "local s = 0\nfor i = 1, 16 do s += inst:get() end\nacc += s"),
    ("oop", "dinst:get() 2 levels", SETUP_OOP, "local s = 0\nfor i = 1, 16 do s += dinst:get() end\nacc += s"),
    ("oop", "plain:get() own field", SETUP_OOP, "local s = 0\nfor i = 1, 16 do s += plain:get() end\nacc += s"),
    ("oop", "inst.v field", SETUP_OOP, "local s = 0\nfor i = 1, 16 do s += inst.v end\nacc += s"),
    # ---- function in a module table (not inlined) vs written out
    ("modcall", "M.f(i)", SETUP_MOD, "local s = 0\nfor i = 1, 16 do s += M.f(i) end\nacc += s"),
    ("modcall", "inline i*2+1", SETUP_MOD, "local s = 0\nfor i = 1, 16 do s += i * 2 + 1 end\nacc += s"),
    # ---- vector length
    ("vlen", "(v-t).Magnitude", SETUP_VEC, "local s = 0\nfor i = 1, 16 do s += (vs[i] - target).Magnitude end\nacc += s"),
    ("vlen", "vector.magnitude(v-t)", SETUP_VEC, "local s = 0\nfor i = 1, 16 do s += vector.magnitude(vs[i] - target) end\nacc += s"),
    ("vlen", "manual sqrt(dx*dx...)", SETUP_VEC, "local s = 0\nfor i = 1, 16 do local v = vs[i]\nlocal dx, dy, dz = v.X - target.X, v.Y - target.Y, v.Z - target.Z\ns += math.sqrt(dx * dx + dy * dy + dz * dz) end\nacc += s"),
    # ---- dot product
    ("vdot", "v:Dot(t)", SETUP_VEC, "local s = 0\nfor i = 1, 16 do s += vs[i]:Dot(target) end\nacc += s"),
    ("vdot", "vector.dot(v,t)", SETUP_VEC, "local s = 0\nfor i = 1, 16 do s += vector.dot(vs[i], target) end\nacc += s"),
    # ---- string length
    ("strlen", "s:len()", SETUP_STR, "local s = 0\nfor i = 1, 16 do s += words[i]:len() end\nacc += s"),
    ("strlen", "#s", SETUP_STR, "local s = 0\nfor i = 1, 16 do s += #words[i] end\nacc += s"),
    # ---- powers
    ("cube", "x^3", "", "local s = 0\nfor i = 1, 64 do local x = data[i]\ns += x ^ 3 end\nacc += s"),
    ("cube", "x*x*x", "", "local s = 0\nfor i = 1, 64 do local x = data[i]\ns += x * x * x end\nacc += s"),
    ("pow15", "x^1.5", "", "local s = 0\nfor i = 1, 64 do local x = data[i]\ns += x ^ 1.5 end\nacc += s"),
    ("pow15", "x*math.sqrt(x)", "", "local s = 0\nfor i = 1, 64 do local x = data[i]\ns += x * math.sqrt(x) end\nacc += s"),
    # ---- append
    ("append2", "table.insert", "", "local t = {}\nfor i = 1, 32 do table.insert(t, i) end\nacc += #t"),
    ("append2", "t[#t+1]", "", "local t = {}\nfor i = 1, 32 do t[#t + 1] = i end\nacc += #t"),
    ("append2", "counter n+=1", "", "local t = {}\nlocal n = 0\nfor i = 1, 32 do n += 1\nt[n] = i end\nacc += #t"),
    # ---- Instance property reads
    ("props", "p.Position each use", SETUP_PARTS, "local s = 0\nfor _, p in parts do s += p.Position.X + p.Position.Y end\nacc += s"),
    ("props", "local pos = p.Position", SETUP_PARTS, "local s = 0\nfor _, p in parts do local pos = p.Position\ns += pos.X + pos.Y end\nacc += s"),
    # ---- finding children
    ("find", "FindFirstChild(name)", SETUP_PARTS, "local s = 0\nfor i = 1, 8 do if model:FindFirstChild(names[i]) then s += 1 end end\nacc += s"),
    ("find", "cached byName[name]", SETUP_PARTS, "local s = 0\nfor i = 1, 8 do if byName[names[i]] then s += 1 end end\nacc += s"),
    # ---- class test
    ("isa", "p:IsA('BasePart')", SETUP_PARTS, "local s = 0\nfor _, p in parts do if p:IsA(\"BasePart\") then s += 1 end end\nacc += s"),
    ("isa", "p.ClassName == 'Part'", SETUP_PARTS, "local s = 0\nfor _, p in parts do if p.ClassName == \"Part\" then s += 1 end end\nacc += s"),
    # ---- attributes
    ("attr", "GetAttribute each time", SETUP_PARTS, "local s = 0\nfor _, p in parts do s += p:GetAttribute(\"Hp\") end\nacc += s"),
    ("attr", "Lua table cache", SETUP_PARTS + "local hp = {}\nfor _, p in parts do hp[p] = p:GetAttribute(\"Hp\") end\n",
     "local s = 0\nfor _, p in parts do s += hp[p] end\nacc += s"),
    # ---- CFrame offset point
    ("cfpoint", "(cf*offset).Position", SETUP_CF, "local s = 0\nfor i = 1, 16 do s += (cf * offset).Position.X end\nacc += s"),
    ("cfpoint", "cf*Vector3", SETUP_CF, "local s = 0\nfor i = 1, 16 do s += (cf * Vector3.new(0, 0, -5)).X end\nacc += s"),
    ("cfpoint", "pos + look*5", SETUP_CF, "local s = 0\nfor i = 1, 16 do s += (cf.Position + cf.LookVector * 5).X end\nacc += s"),
]


def studio_script(cases, opt=2):
    def q(s):
        return "[==[" + s + "]==]"
    srcs = ",\n".join(q(f"--!optimize {opt}\n" + chunk(st, b)) for _, _, st, b in cases)
    return f"""local SRC = {{
{srcs}
}}
local K1, K2, TR = 100, 500, 9
local out = {{}}
for i, src in SRC do
  local bench = loadstring(src)()
  bench(50)
  local function best(k)
    local m = math.huge
    for _ = 1, TR do local t0 = os.clock(); bench(k); m = math.min(m, os.clock() - t0) end
    return m
  end
  out[i] = string.format("%.1f", (best(K2) - best(K1)) / (K2 - K1) * 1e9)
  if i % 4 == 0 then task.wait() end
end
return "O{opt}:" .. table.concat(out, ";")
"""


if __name__ == "__main__":
    if sys.argv[1:2] != ["studio"]:
        sys.exit(__doc__)
    suite = sys.argv[2] if len(sys.argv) > 2 else "roblox"
    cases = REAL_CASES if suite == "real" else ROBLOX_CASES
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "studio", f"{suite}_cases.luau")
    open(path, "w", encoding="utf-8").write(studio_script(cases))
    print(path, len(cases), "cases")
