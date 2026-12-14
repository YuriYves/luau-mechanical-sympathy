--!strict
-- 2,000 springs (3D, as vector) stepped every frame with a varying frame time.
-- lms score bench.luau --per 60

local SpringBank = require("./SpringBank")

local N = 2000
local bank = SpringBank.new(N, 2, 0.4)
for i = 1, N do
	bank:add(vector.create(i % 7, 0, i % 5), vector.zero)
end

local frameTimes = table.create(60, 1 / 60)
frameTimes[20] = 1 / 20 -- one long frame
for frame = 1, 60 do
	bank:step(frameTimes[frame])
end
