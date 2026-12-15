--!nocheck
-- Studio side of the opcode suite. Run it from the command bar in a blank place: it only computes, touches
-- nothing in the DataModel and keeps its state in _G.LMS2.
-- Install once:   _G.LMS2 = <this file's return value>
-- Load tests:     _G.LMS2.tests, _G.LMS2.OUTER, _G.LMS2.INNER = <studio/opcode_tests.luau, from suite.py export>
-- Run a slice:    return _G.LMS2.run(1, 15)          -> "name=ns;..." (ns per body copy, min of trials)
-- Append every slice's output to data/studio_opcodes.txt, one line per slice.
local H = {}
local clock = os.clock

function H.chunk(OUTER, INNER, body, U, opt)
	local rep = body ~= "" and string.rep(body .. "\n", U) or ""
	return "--!optimize " .. (opt or 1) .. "\n" .. OUTER .. "return function(N)\n" .. INNER
		.. "\nfor i = 1, N do\n" .. rep .. "end\nreturn x1, x2, x3, x4\nend\n"
end

local function timeit(f, N, trials)
	local best = math.huge
	for _ = 1, trials do
		local t0 = clock()
		f(N)
		local d = clock() - t0
		if d < best then best = d end
	end
	return best
end

-- ns per body copy: (loop with U copies - empty loop) / (N * U)
function H.measure(body, U, opt, trials)
	local OUTER, INNER = H.OUTER, H.INNER
	local f = assert(loadstring(H.chunk(OUTER, INNER, body, U, opt)))()
	local f0 = assert(loadstring(H.chunk(OUTER, INNER, "", 1, opt)))()
	local probe = timeit(f, 50, 1) / 50
	local N = math.max(20, math.floor(0.004 / math.max(probe, 1e-9)))
	trials = trials or 9
	local tb = timeit(f, N, trials)
	local te = timeit(f0, N, trials)
	return (tb - te) / (N * U) * 1e9
end

function H.run(from, to, opt)
	local out = {}
	for i = from, math.min(to, #H.tests) do
		local tc = H.tests[i]
		local ok, ns = pcall(H.measure, tc[2], tc[3], opt)
		out[#out + 1] = tc[1] .. "=" .. (ok and string.format("%.3f", ns) or ("ERR " .. tostring(ns)))
		task.wait()
	end
	return table.concat(out, ";")
end

return H
