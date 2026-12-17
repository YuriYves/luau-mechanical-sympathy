"""Checks lms_stockfish and lms_try: what each rule writes, what it refuses, and that a second search finds nothing.

  python test_stockfish.py [PATH_OF_LMS]
"""
import sys

from test_mcp import Server

POINTS = "local points = {}\nfor i = 1, 60 do points[i] = {x = i, y = i / 2} end\n"
VECTORS = "local a, b = {}, {}\nfor i = 1, 60 do a[i], b[i] = vector.create(i, 2, 3), vector.create(4, i, 1) end\n"
NUMBERS = "local numbers = {}\nfor i = 1, 60 do numbers[i] = i * 1.7 end\n"

# (rule, level it needs, code, text of the result)
RULES = [
	("iterate-values", "balanced", POINTS + "local s = 0\nfor i = 1, #points do\n\tlocal p = points[i]\n\ts += p.x\nend", "for _, p in points do\n\ts += p.x"),
	("iterate-values", "balanced", NUMBERS + "local s = 0\nfor i = 1, #numbers do\n\ts += numbers[i] * i\nend", "for i, number in numbers do\n\ts += number * i"),
	("append-index", "balanced", POINTS + "local out = {}\nfor i = 1, 60 do\n\tout[#out + 1] = points[i].x\nend", "out[i] = points[i].x"),
	("append-count", "safe", NUMBERS + "local out = {}\nfor _, n in numbers do\n\tif n > 9 then\n\t\tout[#out + 1] = n * 2\n\tend\nend", "outCount += 1\n\t\tout[outCount] = n * 2"),
	("presize", "safe", "local out = {}\nfor i = 1, 200 do\n\tout[i] = i * 2\nend", "table.create(200)"),
	("hoist", "balanced", POINTS + "local config = {move = {speed = points[3].x}}\nlocal s = 0\nfor i = 1, 60 do\n\ts += config.move.speed * i\nend", "local speed = config.move.speed\nfor i"),
	("repeated-read", "safe", POINTS + "local s = 0\nfor _, p in points do\n\ts += p.x * p.x + p.y\n\ts -= p.x\nend", "local x = p.x"),
	("join-parts", "safe", "local text = \"\"\nfor i = 1, 200 do\n\ttext = text .. i .. \";\"\nend\nprint(text)", "text ..= table.concat(textParts)"),
	("length", "balanced", "local names = {\"ab\", \"cde\"}\nlocal s = 0\nfor i = 1, 60 do\n\ts += names[i % 2 + 1]:len()\nend", "#names[i % 2 + 1]"),
	("floor-division", "safe", "local s = 0\nfor i = 1, 60 do\n\ts += math.floor((i + 1) / 4)\nend", "(i + 1) // 4"),
	("power", "safe", "local s = 0\nfor i = 1, 60 do\n\ts += math.pow(i, 2)\nend", "i ^ 2"),
	("clamp", "safe", "local s = 0\nfor i = 1, 60 do\n\ts += math.min(math.max(i, 5), 50)\nend", "math.clamp(i, 5, 50)"),
	("bits-to-arithmetic", "balanced", "local s = 0\nfor i = 1, 60 do\n\ts += bit32.band(i, 7)\nend", "i % 8"),
	("vector-function", "balanced", VECTORS + "local s = 0\nfor i = 1, 60 do\n\ts += (a[i] - b[i]).Magnitude\nend", "vector.magnitude(a[i] - b[i])"),
	("dot", "aggressive", VECTORS + "local s = 0\nfor i = 1, 60 do\n\tlocal p, q = a[i], b[i]\n\ts += p.X * q.X + p.Y * q.Y + p.Z * q.Z\nend", "vector.dot(p, q)"),
	("dot", "aggressive", VECTORS + "local s = 0\nfor i = 1, 60 do\n\tlocal p, q = a[i], b[i]\n\tlocal dx, dy, dz = p.X - q.X, p.Y - q.Y, p.Z - q.Z\n\ts += math.sqrt(dx * dx + dy * dy + dz * dz)\nend",
		"local offset = p - q\n\ts += vector.magnitude(offset)"),
	("hoist-closure", "safe", NUMBERS + "local s, scale = 0, numbers[2]\nfor i = 1, 60 do\n\tlocal function scaled(n)\n\t\treturn n * scale\n\tend\n\ts += scaled(i)\nend", "local function scaled(n)\n\treturn n * scale\nend\nfor i"),
	("constant", "safe", "local function colour(i)\n\treturn if i > 9 then CFrame.new(1, 2, 3) else CFrame.new(3, 2, 1)\nend\nlocal last\nfor i = 1, 60 do\n\tlast = colour(i)\nend", "local fixedCFrame = CFrame.new("),
	("local-name", "safe", "total = 0\nfor i = 1, 60 do\n\ttotal += i\nend\nprint(total)", "local total = 0"),
	("test-order", "aggressive", NUMBERS + "local s = 0\nfor i = 1, 60 do\n\tlocal n = numbers[i]\n\tif math.sin(n) * math.cos(n) < 2 and i < 3 then\n\t\ts += 1\n\tend\nend", "if i < 3 and math.sin"),
	("hoist", "balanced", "local model = Instance.new(\"Model\")\nlocal head = Instance.new(\"Part\")\nhead.Name = \"Head\"\nhead.Parent = model\nlocal s = 0\nfor i = 1, 60 do\n\ts += model:FindFirstChild(\"Head\").Size.Y\nend",
		"local y = model:FindFirstChild(\"Head\").Size.Y\nfor i"),
]

# Code whose obvious rewrite would be wrong, and what must not appear.
TRAPS = [
	("the loop writes what it reads", "local t = {x = 1}\nlocal s = 0\nfor i = 1, 60 do\n\ts += t.x * 2\n\tt.x += 1\nend", "local x ="),
	("a call changes the field", "local t = {x = 1}\nlocal function bump() t.x += 1 end\nlocal s = 0\nfor i = 1, 60 do\n\ts += t.x\n\tbump()\n\ts += t.x\nend", "local x ="),
	("-0 is not 0", "local out = {}\nlocal function f(x) return math.floor(x) end\nfor i = 1, 60 do\n\tout[i] = f(-0.5 + i)\nend", "bit32"),
	("the array has a hole", "local t = {1, 2, 3, nil, 5, 6}\nlocal s = {}\nfor i = 1, #t do\n\ts[i] = t[i] == nil\nend", "in t do"),
	("the loop fills what it walks", "local t = {1}\nlocal s = 0\nfor i = 1, 60 do\n\tt[i + 1] = t[i] + 1\n\ts += t[i]\nend", "in t do"),
	("nil is appended", "local out = {}\nfor i = 1, 60 do\n\tlocal v = if i % 2 == 0 then i else nil\n\tout[#out + 1] = v\nend", "outCount"),
	("the value appends too", "local out = {}\nlocal function add(x) out[#out + 1] = x return x end\nfor i = 1, 60 do\n\ttable.insert(out, add(i))\nend", "] = add(i)"),
	("a global read before its definition", "print(total)\ntotal = 1\nfor i = 1, 60 do\n\ttotal += i\nend\nprint(total)", "local total"),
	("the closure keeps the loop's variable", "local out = {}\nfor i = 1, 60 do\n\tout[i] = (function() return i end)()\nend", "callback"),
]


def search(s, code, **arguments):
	s.ok("lms_stockfish", "", code=code, full=True, **arguments)
	return s.data


def rules(s):
	for rule, level, code, expected in RULES:
		for tried in ("safe", "balanced", "aggressive"):
			found = search(s, code, level=tried)
			used = [c["rule"] for c in found["changes"]]
			where = f"{rule} at {tried}: {used}\n{found['code']}"
			if tried == level:
				assert rule in used and expected in found["code"], where
				assert found["after_ns"] < found["before_ns"] and found["complete"], where
			assert all(c["level"] != "aggressive" for c in found["changes"]) or tried == "aggressive", where
			assert all(c["level"] == "safe" and not c["assumptions"] for c in found["changes"]) or tried != "safe", where
			again = search(s, found["code"], level=tried)
			assert not again["changed"] and again["code"] == found["code"], f"{where}\nagain: {again['changes']}"


def traps(s):
	for why, code, wrong in TRAPS:
		for level in ("safe", "balanced", "aggressive"):
			found = search(s, code, level=level)
			assert wrong not in found["code"], f"{why}, at {level}:\n{found['code']}"


def searching(s):
	slow = NUMBERS + "local out = {}\nfor i = 1, #numbers do\n\tout[#out + 1] = math.floor(numbers[i] / 4) % 8\nend\nprint(#out)"
	whole = search(s, slow)
	assert whole["compared_values"] > 60 and len(whole["changes"]) >= 3
	costs = [(c["before_cost_ns"], c["after_cost_ns"]) for c in whole["changes"]]
	assert all(a > b for a, b in costs) and all(x[1] == y[0] for x, y in zip(costs, costs[1:])), costs
	# A small budget gives a part of the answer, and says so.
	part = search(s, slow, budget=6)
	assert not part["complete"] and part["evaluations"] <= 6 and part["after_ns"] <= part["before_ns"]
	s.fails("lms_stockfish", "at least two runs", code=slow, budget=1)
	# The same question has the same answer.
	assert search(s, slow)["code"] == whole["code"]
	# The caller's own alternatives take part, and a wrong one is thrown out with the reason.
	code = NUMBERS + "local s = 0\nfor _, n in numbers do\n\ts += slow(n)\nend"
	code = "local function slow(n)\n\tlocal x = 0\n\tfor i = 1, 9 do x += n end\n\treturn x\nend\n" + code
	found = search(s, code, level="balanced", alternatives=[{"find": "+= slow(n)", "options": ["+= n * 8", "+= nothing(n)"]}])
	assert [r["reason"].split(" is ")[0].split(" to ")[0] for r in found["rejected"] if r["rule"] == "yours"][0] == "changes the result: s", found["rejected"]
	assert "fails" in [r["reason"] for r in found["rejected"]][1]
	found = search(s, "local s = 0\nfor i = 1, 60 do\n\ts += string.len(string.rep(\"a\", i))\nend", alternatives=[{"find": "string.len(string.rep(\"a\", i))", "options": ["i"]}])
	assert "s += i" in found["code"] and found["changes"][0]["rule"] == "yours"
	assert found["changes"][0]["level"] == "unproven" and "only this workload" in found["changes"][0]["assumptions"][0], found["changes"]
	# A module and its workload: the workload is not rewritten, and what it keeps is compared.
	module = "local M = {}\nfunction M.sum(t)\n\tlocal s = 0\n\tfor i = 1, #t do\n\t\ts += t[i]\n\tend\n\treturn s\nend\nreturn M"
	found = search(s, module, run="local t = table.create(50, 2)\nlocal total = 0\nfor i = 1, #t do total += module.sum(t) end")
	assert "in t do" in found["code"] and "total" not in found["code"] and found["hints"] == [], found
	# Nothing to compare is worth a warning.
	assert any("nothing to compare" in w for w in search(s, "for i = 1, 9 do local x = math.sin(i) end")["warnings"])
	hints = search(s, POINTS + "local near = 0\nfor i, p in points do\n\tfor j, q in points do\n\t\tif vector.magnitude(vector.create(p.x - q.x, 0, p.y - q.y)) < 4 then\n\t\t\tnear += 1\n\t\tend\n\tend\nend")["hints"]
	assert [h["solution"] for h in hints if "solution" in h] == ["spatial-grid"], hints
	s.fails("lms_stockfish", "line 1", code="local = 1")
	s.fails("lms_stockfish", "use safe, balanced or aggressive", code="local x = 1", level="wild")
	s.fails("lms_stockfish", "the source has no", code="local x = 1", alternatives=[{"find": "y", "options": ["z"]}])


def trying(s):
	s.ok("lms_try", "which is faster?", questions=[
		{"options": ["math.floor(x)", "x // 1", "x - x % 1", "nonsense.field(x)"], "inputs": {"x": "number"}},
		{"options": ["a .. b", "`{a}{b}`", "string.format('%s%s', a, b)"], "inputs": {"a": "string", "b": "index"}},
		{"options": ["if kind == 'Walk' then 1 elseif kind == 'Run' then 2 else 3", "speeds[kind]"], "inputs": {"kind": "{'Walk', 'Run', 'Jump'}"}, "setup": "local speeds = {Walk = 1, Run = 2, Jump = 3}"},
		{"options": ["local y = x * 2\nreturn y + 1", "x * 2 + 1", "x * 2"], "inputs": {"x": "integer"}},
	])
	floor, text, kind, steps = s.data["questions"]
	assert [o["same"] for o in floor["options"]] == ["always", "always", "ordinary_values", "fails"], floor
	assert any("inf" in d for d in floor["options"][2]["differences"]) and floor["fastest"] in ("math.floor(x)", "x // 1")
	assert [o["same"] for o in text["options"]] == ["always"] * 3 and text["options"][2]["ns"] > text["options"][0]["ns"], text
	assert [o["same"] for o in kind["options"]] == ["always"] * 2, kind
	assert [o["same"] for o in steps["options"]] == ["always", "always", "no"] and steps["fastest"] == "x * 2 + 1", steps
	code = NUMBERS + "local s = 0\nfor i = 1, 60 do\n\tlocal cell = math.floor(numbers[i])\n\ts += cell ^ 2\nend"
	s.ok("lms_try", "CHANGES THE RESULT (s is", code=code, alternatives=[
		{"find": "math.floor(numbers[i])", "options": ["numbers[i] // 1", "numbers[i] - numbers[i] % 1", "numbers[i]"]}, {"find": "cell ^ 2", "options": ["cell * cell"]}])
	assert s.data["combinations"] == 8 and len(s.data["attempts"]) == 7
	same = [a for a in s.data["attempts"] if a["same_result"]]
	assert len(same) == 5 and s.data["attempts"][:5] == same and [a["ns"] for a in same] == sorted(a["ns"] for a in same)
	s.ok("lms_try", "The budget ended after", code=code, budget=4, alternatives=[{"find": "cell ^ 2", "options": ["cell * cell", "cell * cell * 1", "cell * cell + 0", "1 * cell * cell"]}])
	# A local whose register the compiler gives away, one it folds and a global are compared too.
	for dead in ("local a = {}\na[1] = 5 * #a\nlocal n = #a + 2\nlocal b = {}", "local n = 2 + 2\nlocal b = {}", "for i = 1, 3 do\n\ttotal = i + 2\nend",
			"local function f(x) return x + 2 end\nlocal n = f(os.clock())\nfor i = 1, 3 do local b = {i} end"):
		s.ok("lms_try", "CHANGES THE RESULT", code=dead, alternatives=[{"find": "+ 2", "options": ["+ 3"]}])
	s.fails("lms_try", "give `questions`")


if __name__ == "__main__":
	server = Server()
	for check in (rules, traps, searching, trying):
		check(server)
		print("ok", check.__name__)
