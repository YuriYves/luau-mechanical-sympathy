--!strict
--!optimize 2

--[[
	TimeSlicer
	Spreads a recurring job over several frames: each frame runs one slice of
	the items, and every item runs once per cycle with the time since its slice
	last ran.
	lms solutions get time-slicer
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const TimeSlicer = {}
TimeSlicer.__index = TimeSlicer

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates a slicer with Slices slices; Now is the current time (os.clock()).
function TimeSlicer.new(Slices: size_t, Now: number): TimeSlicer
	assert(Slices >= 1 and Slices % 1 == 0, "Slices must be a positive integer")
	return setmetatable({
		Slices = Slices,
		Frame = 0,
		LastRun = table.create(Slices, Now),
	}, TimeSlicer)
end

-- Advances one frame. Returns the slice to run this frame (1 .. Slices) and the time since it last ran.
function TimeSlicer.step(self: TimeSlicer, Now: number): (size_t, number)
	const Slice: size_t = self.Frame % self.Slices + 1
	self.Frame += 1
	const LastRun = self.LastRun
	const Elapsed: number = Now - LastRun[Slice]
	LastRun[Slice] = Now
	return Slice, Elapsed
end

-- The contiguous range of items 1 .. Count that Slice owns; empty (first > last) when Count < Slices.
function TimeSlicer.range(self: TimeSlicer, Slice: size_t, Count: size_t): (size_t, size_t)
	const Slices: size_t = self.Slices
	return (Slice - 1) * Count // Slices + 1, Slice * Count // Slices
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type TimeSlicer = typeof(setmetatable({} :: {
	Slices	: size_t,
	Frame	: size_t,
	LastRun	: array<number>,
}, TimeSlicer))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return TimeSlicer
