"""Talks to `lms mcp` as a client would, in both protocol eras, and checks every tool.

  python test_mcp.py [PATH_OF_LMS]
"""
import json, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
LMS = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "build", "lms")
MODERN = {"_meta": {"io.modelcontextprotocol/protocolVersion": "2026-07-28", "io.modelcontextprotocol/clientCapabilities": {}}}

STEP = """local function step(positions, velocities, dt)
	for i, p in positions do
		positions[i] = p + velocities[i] * dt
	end
end
"""
STEP_RUN = """local positions, velocities = table.create(500), table.create(500)
for i = 1, 500 do
	positions[i] = vector.create(i, 0, 0)
	velocities[i] = vector.create(0, 1, 0)
end
local times = table.create(60, 1 / 60)
for frame = 1, 60 do
	step(positions, velocities, times[frame])
end"""


TYPES = {"object": dict, "array": list, "string": str, "boolean": bool, "number": (int, float), "integer": int}


def conforms(value, schema, where):
	"""The part of JSON Schema the tools use. Unknown members are errors here: they would be missing from the schema."""
	assert isinstance(value, TYPES[schema["type"]]), f"{where}: {value!r} is not {schema['type']}"
	assert value in schema.get("enum", [value]), f"{where}: {value!r}"
	if schema["type"] == "array":
		for i, item in enumerate(value):
			conforms(item, schema["items"], f"{where}[{i}]")
	if schema["type"] == "object":
		missing = [k for k in schema.get("required", []) if k not in value]
		assert not missing, f"{where} has no {missing}"
		for k, v in value.items():
			member = schema.get("properties", {}).get(k) or schema.get("additionalProperties")
			assert member, f"{where}.{k} is not in the schema"
			conforms(v, member, f"{where}.{k}")


class Server:
	def __init__(self):
		self.process = subprocess.Popen([LMS, "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
		self.id = 0
		self.schemas = None

	def raw(self, line):
		self.process.stdin.write(line.encode("utf-8") + b"\n")
		self.process.stdin.flush()
		reply = self.process.stdout.readline()
		assert reply.endswith(b"\n") and not reply.endswith(b"\r\n"), reply
		return json.loads(reply.decode("utf-8"))

	def request(self, method, **params):
		self.id += 1
		reply = self.raw(json.dumps({"jsonrpc": "2.0", "id": self.id, "method": method, "params": params}))
		assert reply["id"] == self.id and reply["jsonrpc"] == "2.0"
		return reply

	def tool(self, name, **arguments):
		if not self.schemas:
			self.schemas = {t["name"]: t.get("outputSchema") for t in self.request("tools/list")["result"]["tools"]}
		result = self.request("tools/call", name=name, arguments=arguments, **MODERN)["result"]
		assert result["resultType"] == "complete"
		self.data = result.get("structuredContent")
		if self.schemas[name] and not result["isError"]:
			conforms(self.data, self.schemas[name], name)
		return result["isError"], result["content"][0]["text"]

	def ok(self, name, *expected, **arguments):
		failed, text = self.tool(name, **arguments)
		assert not failed, text
		for part in expected:
			assert part in text, f"{part!r} is not in:\n{text}"
		return text

	def fails(self, name, expected, **arguments):
		failed, text = self.tool(name, **arguments)
		assert failed and expected in text, text


def protocol(s):
	# Without a handshake.
	found = s.request("server/discover", **MODERN)["result"]
	assert found["supportedVersions"] == ["2026-07-28"] and "tools" in found["capabilities"]
	assert len(found["instructions"]) < 4096  # Claude Code cuts them there
	listed = s.request("tools/list", **MODERN)["result"]
	assert listed["ttlMs"] > 0 and listed["cacheScope"] == "public" and listed["resultType"] == "complete"
	for tool in listed["tools"]:
		assert tool["inputSchema"]["type"] == "object" and len(tool["description"]) < 4096
	wrong = s.request("tools/list", _meta={"io.modelcontextprotocol/protocolVersion": "1900-01-01"})["error"]
	assert wrong["code"] == -32022 and wrong["data"] == {"supported": ["2026-07-28"], "requested": "1900-01-01"}
	# With one.
	for version, expected in (("2025-06-18", "2025-06-18"), ("2024-11-05", "2024-11-05"), ("1999-01-01", "2025-11-25")):
		hello = s.request("initialize", protocolVersion=version, capabilities={}, clientInfo={"name": "test", "version": "0"})["result"]
		assert hello["protocolVersion"] == expected and hello["serverInfo"]["name"] == "luau-mechanical-sympathy"
	s.process.stdin.write(b'{"jsonrpc":"2.0","method":"notifications/initialized"}\n')  # no answer: the next request would read it
	assert s.request("ping")["result"] == {}
	old = s.request("tools/list")["result"]
	assert old["tools"] == listed["tools"] and "resultType" not in old
	# Errors.
	assert s.request("tasks/list", **MODERN)["error"]["code"] == -32601
	assert s.request("tools/call", name="nothing")["error"]["code"] == -32602
	assert s.raw("{nonsense")["error"]["code"] == -32700
	assert s.raw("[]")["error"]["code"] == -32600


def tools(s):
	text = s.ok("lms_score", "step (line 1): inlined in its callers", "per call over 60 calls", "run:1", code=STEP, run=STEP_RUN, calls=60)
	assert "     30000" in text, text  # 500 items, 60 frames
	line = next(l for l in s.data["lines"] if l["line"] == "3")
	assert line["runs"] == 30000 and line["source"] == "positions[i] = p + velocities[i] * dt", line
	assert s.data["calls"] == 60 and abs(s.data["ns_per_call"] * 60 / s.data["total_ns"] - 1) < 0.01
	assert abs(sum(l["percent"] for l in s.data["lines"]) - 100) < 1
	assert s.data["functions"] == [{"name": "step", "line": 1, "compiler_cost": 15, "state": "inlined"}], s.data["functions"]
	s.ok("lms_score", "never ran", "step (line 1): about", code=STEP)
	assert s.data["functions"][0]["state"] == "never_ran" and s.data["functions"][0]["estimated_ns_per_call"] > 0
	module = "--!strict\nlocal M = {}\nfunction M.double(x)\n\treturn x * 2\nend\nreturn M"
	text = s.ok("lms_score", "3 | function M.double(x)", "1 | --!strict", "run:2", code=module, run="local s = 0\nfor i = 1, 10 do s += module.double(i) end")
	assert "never ran" not in text, text
	# A comment on the last line does not swallow what comes after it.
	s.ok("lms_score", "run:1", code=module + " -- end", run="module.double(1)")
	s.ok("lms_score", "\u00e7\u00e3o \U0001f600", "\treturn", code="local function f()\n\treturn 1 -- \u00e7\u00e3o \U0001f600\nend", run="f()")
	s.ok("lms_compare", "SIGNIFICANTLY_FASTER (B)", run="local s = 0\nfor i = 1, 1000 do s += f(i) end",
		code_a="local function f(x) return string.format('%d', x) and x end", code_b="local function f(x) return x end")
	assert s.data["verdict"] == "SIGNIFICANTLY_FASTER" and s.data["faster"] == "B" and s.data["a"]["ns_per_call"] > s.data["b"]["ns_per_call"]
	s.ok("lms_compare", "TIE", code_a=STEP, code_b=STEP, run=STEP_RUN)
	assert "faster" not in s.data
	s.ok("lms_compiler", "f (line 1): ", "if argument 2 is constant", "inlining succeeded", "FASTCALL", "loop unroll succeeded", bytecode=True,
		code="local function f(a, b) return math.max(a, b * 2 + 1) end\nlocal s = 0\nfor i = 1, 4 do s += f(i, 3) end\nlocal function g(x) return math.abs(x) end\nprint(g)")
	remarks = {(r["line"], r["remark"].split(" (")[0]) for r in s.data["remarks"]}
	assert {(1, "builtin math.max/2"), (3, "loop unroll succeeded"), (3, "inlining succeeded")} <= remarks, remarks
	assert s.data["functions"][0]["saved_by_constant_arguments"][0]["argument"] == 2 and "FASTCALL" in s.data["bytecode"]
	# A line of the source that looks like a remark stays a line of the source.
	s.ok("lms_compiler", "remark", code="-- remark: mine\nlocal t = {}")
	assert [r["line"] for r in s.data["remarks"]] == [2], s.data["remarks"]
	# test_static.py checks every rule.
	s.ok("lms_static", "warning [print-often]", "from Heartbeat at line 1", code="game:GetService('RunService').Heartbeat:Connect(function() print(1) end)")
	assert [(f["rule"], f["line"]) for f in s.data["findings"]] == [("print-often", 1)] and s.data["hot"], s.data
	s.ok("lms_static", "0 errors, 0 warnings", code=STEP)
	# test_stockfish.py checks these two in depth.
	s.ok("lms_stockfish", "faster", "assumes", code="local t = {}\nfor i = 1, 99 do t[i] = i end\nlocal s = 0\nfor i = 1, #t do s += t[i] end")
	assert s.data["changed"] and s.data["complete"] and "in t do" in s.data["diff"]
	s.ok("lms_try", "which is faster?", "differs at the edges", questions=[{"options": ["math.floor(x)", "x - x % 1"], "inputs": {"x": "number"}}])
	s.ok("lms_solutions", "spring-bank:", query="spring grass")
	assert s.data["matched"] and len(s.data["solutions"]) >= 2
	s.ok("lms_solutions", "No solution matches", "sdf:", query="zzz")
	assert not s.data["matched"]
	s.ok("lms_solutions", "Avoid it for: ", "```luau", "const function ADD(", id="sparse-set")
	assert "Avoid" not in s.ok("lms_solutions", "const function ADD(", id="sparse-set", part="code")
	# The code of the solutions it needs comes with it.
	s.ok("lms_solutions", "const function SPLAT(", "const function COEFFICIENTS(", "const function UPDATE(", id="grass-chunk", part="code")
	s.ok("lms_reference", "vm: ", "costs: ")
	assert {"vm", "costs", "guide"} <= {t["topic"] for t in s.data["topics"]}
	s.ok("lms_reference", "get Position", find="Position", topic="costs")
	assert all(m["topic"] == "costs" and "position" in m["text"].lower() for m in s.data["matches"])
	s.ok("lms_reference", "## Strings", topic="vm")


def resources(s):
	listed = s.request("resources/list", **MODERN)["result"]
	assert listed["ttlMs"] > 0 and listed["cacheScope"] == "public"
	uris = {r["uri"] for r in listed["resources"]}
	assert {"lms://reference/costs", "lms://reference/guide", "lms://solutions/sdf"} <= uris, uris
	for r in listed["resources"]:
		assert r["title"] and r["description"] and r["mimeType"] == "text/markdown", r
		contents = s.request("resources/read", uri=r["uri"], **MODERN)["result"]["contents"]
		assert contents[0]["uri"] == r["uri"] and contents[0]["text"].startswith("# "), r
	assert s.request("resources/templates/list", **MODERN)["result"]["resourceTemplates"] == []
	for uri in ("lms://reference/nope", "lms://solutions/../SKILL", "file:///etc/passwd", "lms://reference/../../x"):
		assert s.request("resources/read", uri=uri)["error"]["code"] == -32602, uri


def prompts(s):
	listed = s.request("prompts/list", **MODERN)["result"]["prompts"]
	assert {p["name"] for p in listed} == {"optimize", "line_costs", "design", "review"}
	tools = [t["name"] for t in s.request("tools/list")["result"]["tools"]]
	for p in listed:
		subject = next(a["name"] for a in p["arguments"] if a["required"])
		# What the user writes is not a template.
		got = s.request("prompts/get", name=p["name"], arguments={subject: "src/{context}.luau", "context": "60 times a second {subject}"}, **MODERN)["result"]
		body = got["messages"][0]["content"]["text"]
		assert "src/{context}.luau" in body and "60 times a second {subject}" in body, body
		assert set(re.findall(r"lms_\w+", body)) <= set(tools), body
		assert "not given" in s.request("prompts/get", name=p["name"], arguments={subject: "x"})["result"]["messages"][0]["content"]["text"]
		assert s.request("prompts/get", name=p["name"])["error"]["code"] == -32602
	assert s.request("prompts/get", name="nope")["error"]["code"] == -32602


def misuse(s):
	s.fails("lms_score", "give either `code` or `path`")
	s.fails("lms_score", "cannot read", path="C:/nowhere/x.luau")
	s.fails("lms_score", "code:2", code="local x = 1\nlocal = 2")
	s.fails("lms_score", "boom", code="error('boom')")
	s.fails("lms_score", "must be a string", code=5)
	s.fails("lms_static", "give either `code` or `path`")
	s.fails("lms_static", "no rule or category", code="return 1", only=["nope"])
	s.fails("lms_solutions", "did you mean: sparse-set", id="sparse")
	s.fails("lms_reference", "no topic", topic="nope")
	start = time.time()
	s.fails("lms_score", "stopped after 10 s", code="while true do pcall(function() while true do end end) end")
	assert time.time() - start < 15
	s.fails("lms_score", "not enough memory", code="local t = {} for i = 1, 1e9 do t[i] = string.rep('x', 1e6) .. i end")
	s.ok("lms_score", "total", code="local x = 1")  # still alive


def files(s):
	with tempfile.TemporaryDirectory() as folder:
		folder = os.path.join(folder, "a\u00e7\u00e3o")
		os.mkdir(folder)
		with open(os.path.join(folder, "Vec.luau"), "w") as f:
			f.write("local M = {}\nfunction M.sum(t)\n\tlocal s = 0\n\tfor _, v in t do s += v end\n\treturn s\nend\nreturn M\n")
		user = os.path.join(folder, "User.luau")
		with open(user, "w") as f:
			f.write('local Vec = require("./Vec")\nreturn function(t) return Vec.sum(t) end\n')
		s.ok("lms_score", "in required modules", "Vec.luau:4", path=user, run="local t = table.create(100, 1)\nfor i = 1, 50 do module(t) end", calls=50)


if __name__ == "__main__":
	server = Server()
	for check in (protocol, tools, resources, prompts, misuse, files):
		check(server)
		print("ok", check.__name__)
	server.process.stdin.close()
	assert server.process.wait(5) == 0
	print("ok shutdown")
