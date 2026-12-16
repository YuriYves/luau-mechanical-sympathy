--[[
	title: Bank of springs solved in closed form
	summary: Thousands of damped 3D springs sharing one frequency and damping; exact and stable for any frame time, at the cost of an Euler step.
	tags: numeric, spring, animation, simulation
	use: Many things that follow a target with a springy feel (grass, hanging props, UI, cameras), with frame times that vary.
	avoid: Every spring has its own frequency or damping (group them into a few banks); springs coupled to each other, like rope or cloth (Verlet with constraints).
	cost: 2,000 springs: 103 µs per frame, about 50 ns each, against 98 µs for semi-implicit Euler. The coefficients cost one exp, cos, sin and sqrt per step for the whole bank.
	notes: The four coefficients depend only on the spring and `Dt`, so they are computed once per step. Semi-implicit Euler becomes unstable when `Omega * Dt` passes 2: a 10 Hz spring at one frame over 32 ms. A constant force becomes part of the target: `Force / Omega^2`. With an activity list, loop over it with the same four lines.
	see: numeric.md, simulation.md
	example:
		const OMEGA, ZETA = 1.5 * 2 * math.pi, 0.35 -- 1.5 oscillations per second, bouncy
		const Position, Velocity, Target = table.create(N, vector.zero), table.create(N, vector.zero), table.create(N, vector.zero)
		RunService.Heartbeat:Connect(function(Dt)
			STEP(Position, Velocity, Target, COEFFICIENTS(OMEGA, ZETA, Dt))
		end)
]]

-- Omega is in radians per second. Zeta below 1 bounces, 1 returns fastest without overshoot, above 1 is slow.
const function COEFFICIENTS(Omega: number, Zeta: number, Dt: number): (number, number, number, number)
	if math.abs(Zeta - 1) < 1e-4 then
		const Decay, Turn = math.exp(-Omega * Dt), Omega * Dt
		return Decay * (1 + Turn), Decay * Dt, -Decay * Omega * Turn, Decay * (1 - Turn)
	elseif Zeta < 1 then
		const Alpha, Damped = Omega * Zeta, Omega * math.sqrt(1 - Zeta * Zeta)
		const Decay = math.exp(-Alpha * Dt)
		const Cos, Sin = math.cos(Damped * Dt), math.sin(Damped * Dt) / Damped
		return Decay * (Cos + Alpha * Sin), Decay * Sin, -Decay * Omega * Omega * Sin, Decay * (Cos - Alpha * Sin)
	end
	const Root = Omega * math.sqrt(Zeta * Zeta - 1)
	const R1, R2 = Root - Omega * Zeta, -Root - Omega * Zeta
	const E1, E2, Inverse = math.exp(R1 * Dt), math.exp(R2 * Dt), 1 / (R1 - R2)
	return (R1 * E2 - R2 * E1) * Inverse, (E1 - E2) * Inverse, R1 * R2 * (E2 - E1) * Inverse, (R1 * E1 - R2 * E2) * Inverse
end

const function STEP(Position: { vector }, Velocity: { vector }, Target: { vector }, Ee: number, Ev: number, Ve: number, Vv: number): ()
	for i, Goal in Target do
		const Offset, Speed = Position[i] - Goal, Velocity[i]
		Position[i] = Goal + Offset * Ee + Speed * Ev
		Velocity[i] = Offset * Ve + Speed * Vv
	end
end
