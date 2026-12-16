"""Talks to `lms mcp` as a client would, in both protocol eras, and checks every tool.

  python test_mcp.py [PATH_OF_LMS]
"""
import json, os, subprocess, sys, tempfile, time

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


class Server:
	def __init__(self):
		self.process = subprocess.Popen([LMS, "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
		self.id = 0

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
		result = self.request("tools/call", name=name, arguments=arguments, **MODERN)["result"]
		assert result["resultType"] == "complete"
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
	assert s.request("resources/list", **MODERN)["error"]["code"] == -32601
	assert s.request("tools/call", name="nothing")["error"]["code"] == -32602
	assert s.raw("{nonsense")["error"]["code"] == -32700
	assert s.raw("[]")["error"]["code"] == -32600


def tools(s):
	text = s.ok("cost", "step (line 1): inlined in its callers", "per call over 60 calls", "run:1", code=STEP, run=STEP_RUN, calls=60)
	assert "     30000" in text, text  # 500 items, 60 frames
	s.ok("cost", "never ran", "step (line 1): about", code=STEP)
	module = "--!strict\nlocal M = {}\nfunction M.double(x)\n\treturn x * 2\nend\nreturn M"
	text = s.ok("cost", "3 | function M.double(x)", "1 | --!strict", "run:2", code=module, run="local s = 0\nfor i = 1, 10 do s += module.double(i) end")
	assert "never ran" not in text, text
	# A comment on the last line does not swallow what comes after it.
	s.ok("cost", "run:1", code=module + " -- end", run="module.double(1)")
	s.ok("cost", "\u00e7\u00e3o \U0001f600", "\treturn", code="local function f()\n\treturn 1 -- \u00e7\u00e3o \U0001f600\nend", run="f()")
	s.ok("compare", "SIGNIFICANTLY_FASTER (B)", run="local s = 0\nfor i = 1, 1000 do s += f(i) end",
		code_a="local function f(x) return string.format('%d', x) and x end", code_b="local function f(x) return x end")
	s.ok("compare", "TIE", code_a=STEP, code_b=STEP, run=STEP_RUN)
	s.ok("compiler", "f (line 1): ", "if argument 2 is constant", "inlining succeeded", "FASTCALL", "loop unroll succeeded", bytecode=True,
		code="local function f(a, b) return math.max(a, b * 2 + 1) end\nlocal s = 0\nfor i = 1, 4 do s += f(i, 3) end\nlocal function g(x) return math.abs(x) end\nprint(g)")
	s.ok("solutions", "spring-bank:", query="spring grass")
	s.ok("solutions", "## When not to use", "```luau", "\tlocal", id="sparse-set")
	assert "## When" not in s.ok("solutions", "return", id="sparse-set", part="code")
	s.ok("reference", "vm: ", "costs: ")
	s.ok("reference", "get Position", find="Position", topic="costs")
	s.ok("reference", "## Strings", topic="vm")


def misuse(s):
	s.fails("cost", "give either `code` or `path`")
	s.fails("cost", "cannot read", path="C:/nowhere/x.luau")
	s.fails("cost", "code:2", code="local x = 1\nlocal = 2")
	s.fails("cost", "boom", code="error('boom')")
	s.fails("cost", "must be a string", code=5)
	s.fails("solutions", "did you mean: sparse-set", id="sparse")
	s.fails("reference", "no topic", topic="nope")
	start = time.time()
	s.fails("cost", "stopped after 10 s", code="while true do pcall(function() while true do end end) end")
	assert time.time() - start < 15
	s.fails("cost", "not enough memory", code="local t = {} for i = 1, 1e9 do t[i] = string.rep('x', 1e6) .. i end")
	s.ok("cost", "total", code="local x = 1")  # still alive


def files(s):
	with tempfile.TemporaryDirectory() as folder:
		folder = os.path.join(folder, "a\u00e7\u00e3o")
		os.mkdir(folder)
		with open(os.path.join(folder, "Vec.luau"), "w") as f:
			f.write("local M = {}\nfunction M.sum(t)\n\tlocal s = 0\n\tfor _, v in t do s += v end\n\treturn s\nend\nreturn M\n")
		user = os.path.join(folder, "User.luau")
		with open(user, "w") as f:
			f.write('local Vec = require("./Vec")\nreturn function(t) return Vec.sum(t) end\n')
		s.ok("cost", "in required modules", "Vec.luau:4", path=user, run="local t = table.create(100, 1)\nfor i = 1, 50 do module(t) end", calls=50)


if __name__ == "__main__":
	server = Server()
	for check in (protocol, tools, misuse, files):
		check(server)
		print("ok", check.__name__)
	server.process.stdin.close()
	assert server.process.wait(5) == 0
	print("ok shutdown")
