--!strict
--!optimize 2

--[[
	SpringBank
	Many damped springs that share one frequency and damping ratio, advanced
	with the exact solution of the spring equation. The coefficients are
	computed once per step, so each spring costs a few vector multiply-adds,
	and the result is stable for any time step.
	lms solutions get spring-bank
]]

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const CRITICAL_BAND: number	= 1e-4 -- damping ratios this close to 1 use the critical solution
const TAU: number			= 2 * math.pi

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const SpringBank = {}
SpringBank.__index = SpringBank

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

-- Offset e and velocity v after Dt: e' = Ee * e + Ev * v, v' = Ve * e + Vv * v.
const function COEFFICIENTS(Omega: number, Zeta: number, Dt: number): (number, number, number, number)
	if Omega <= 0 then
		return 1, Dt, 0, 1
	end
	if math.abs(Zeta - 1) < CRITICAL_BAND then
		const Decay: number = math.exp(-Omega * Dt)
		return Decay * (1 + Omega * Dt), Decay * Dt, -Decay * Omega * Omega * Dt, Decay * (1 - Omega * Dt)
	end
	if Zeta < 1 then
		const Alpha: number = Omega * Zeta
		const Damped: number = Omega * math.sqrt(1 - Zeta * Zeta)
		const Decay: number = math.exp(-Alpha * Dt)
		const Cos: number = math.cos(Damped * Dt)
		const Sin: number = math.sin(Damped * Dt) / Damped
		return Decay * (Cos + Alpha * Sin), Decay * Sin, -Decay * Omega * Omega * Sin, Decay * (Cos - Alpha * Sin)
	end
	const Root: number = Omega * math.sqrt(Zeta * Zeta - 1)
	const R1: number = -Omega * Zeta + Root
	const R2: number = -Omega * Zeta - Root
	const E1: number = math.exp(R1 * Dt)
	const E2: number = math.exp(R2 * Dt)
	const Inverse: number = 1 / (R1 - R2)
	return (R1 * E2 - R2 * E1) * Inverse, (E1 - E2) * Inverse, R1 * R2 * (E2 - E1) * Inverse, (R1 * E1 - R2 * E2) * Inverse
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates an empty bank. Frequency is in oscillations per second; DampingRatio is 0 for no
-- damping, below 1 for a bouncy spring, 1 for the fastest return without overshoot, above 1 for a slow one.
function SpringBank.new(Capacity: size_t, Frequency: number, DampingRatio: number): SpringBank
	return setmetatable({
		Position = table.create(Capacity, vector.zero),
		Velocity = table.create(Capacity, vector.zero),
		Target = table.create(Capacity, vector.zero),
		Count = 0,
		Omega = Frequency * TAU,
		Zeta = DampingRatio,
	}, SpringBank)
end

-- Adds a spring at rest at Position, pulled toward Target. Returns its index.
function SpringBank.add(self: SpringBank, Position: vector, Target: vector): size_t
	const Index: size_t = self.Count + 1
	self.Count = Index
	self.Position[Index] = Position
	self.Velocity[Index] = vector.zero
	self.Target[Index] = Target
	return Index
end

-- Changes the frequency and damping ratio of every spring in the bank.
function SpringBank.setParameters(self: SpringBank, Frequency: number, DampingRatio: number): ()
	self.Omega = Frequency * TAU
	self.Zeta = DampingRatio
end

-- Advances every spring by Dt seconds.
function SpringBank.step(self: SpringBank, Dt: number): ()
	const Ee, Ev, Ve, Vv = COEFFICIENTS(self.Omega, self.Zeta, Dt)
	const Position, Velocity, Target = self.Position, self.Velocity, self.Target
	for Index = 1, self.Count do
		const Goal: vector = Target[Index]
		const Offset: vector = Position[Index] - Goal
		const Speed: vector = Velocity[Index]
		Position[Index] = Goal + Offset * Ee + Speed * Ev
		Velocity[Index] = Offset * Ve + Speed * Vv
	end
end

-- Advances only the springs listed in List[1 .. Count] (an activity list) by Dt seconds.
function SpringBank.stepList(self: SpringBank, Dt: number, List: array<size_t>, Count: size_t): ()
	const Ee, Ev, Ve, Vv = COEFFICIENTS(self.Omega, self.Zeta, Dt)
	const Position, Velocity, Target = self.Position, self.Velocity, self.Target
	for Slot = 1, Count do
		const Index: size_t = List[Slot]
		const Goal: vector = Target[Index]
		const Offset: vector = Position[Index] - Goal
		const Speed: vector = Velocity[Index]
		Position[Index] = Goal + Offset * Ee + Speed * Ev
		Velocity[Index] = Offset * Ve + Speed * Vv
	end
end

-- The four coefficients for Dt, for writing the update inline in another loop.
function SpringBank.coefficients(self: SpringBank, Dt: number): (number, number, number, number)
	return COEFFICIENTS(self.Omega, self.Zeta, Dt)
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type SpringBank = typeof(setmetatable({} :: {
	Position	: array<vector>,
	Velocity	: array<vector>,
	Target		: array<vector>,
	Count		: size_t,
	Omega		: number,
	Zeta		: number,
}, SpringBank))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return SpringBank
