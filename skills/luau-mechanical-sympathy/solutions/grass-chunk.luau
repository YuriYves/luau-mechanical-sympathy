--[[
	title: Interactive grass chunk (wind, push, spring back)
	summary: A full example: one EditableMesh of blades that sway in the wind, bend away from players and spring back, sleeping when nobody is near.
	tags: grass, foliage, editablemesh, simulation, example
	needs: influence-field, spring-bank
	use: Grass or foliage that reacts to players, in chunks of a few thousand blades; a template for many small things that react to a few sources.
	avoid: Grass that only sways (a texture or a skinned mesh costs no Lua); blades that collide; chunks the camera cannot see (skip them, and update the far ones with time-slicer).
	cost: Measured in Studio (Pentium G3250) with 4,096 blades and the upload: 0.44 ms per frame quiet, 0.72 ms with a player walking through. Sixteen such chunks every frame are 7 ms, too much: skip the far ones.
	notes: Client only. Players splat into a field of 1-stud cells, each blade reads its cell as the target of its spring, and one batch sends the tips. The springs stop once the field is empty and every blade is back at rest; then only the wind runs. The tip drops by `Lean^2 / (2 * HEIGHT)`, so a bent blade keeps its length without a square root.
	see: simulation.md, spatial.md, time.md, roblox.md
	example:
		const Mesh = AssetService:CreateEditableMesh()
		const Chunk = PLANT(Mesh, vector.create(0, 0, 0), 32, 4096) -- then CreateMeshPartAsync(Content.fromObject(Mesh))
		RunService.RenderStepped:Connect(function(Dt)
			-- Pushers holds each root's position in the mesh's local space, read once per frame for every chunk.
			UPDATE(Chunk, os.clock(), Dt, Pushers, PusherCount)
		end)
]]

const HEIGHT, HALF_WIDTH = 2, 0.08
const OMEGA, ZETA = 1.2 * 2 * math.pi, 0.35
const WIND, WIND_SPEED = vector.create(0.24, 0, 0.07), 2.2
const PUSH_RADIUS, PUSH_POWER = 2.5, 1.2
const UP = vector.create(0, 1, 0)

-- Scatters Blades blades over Size x Size studs (whole studs) from Origin.
const function PLANT(Mesh: EditableMesh, Origin: vector, Size: number, Blades: number)
	const Rest, Tips = table.create(Blades, vector.zero), table.create(Blades, vector.zero)
	const Ids, Cell, Phase = table.create(Blades, 0), table.create(Blades, 0), table.create(Blades, 0)
	for i = 1, Blades do
		const X, Z, Angle = math.random() * Size, math.random() * Size, math.random() * math.pi
		const Base, Side = Origin + vector.create(X, 0, Z), vector.create(math.cos(Angle), 0, math.sin(Angle)) * HALF_WIDTH
		const Tip = Base + UP * (HEIGHT * (0.7 + 0.6 * math.random()))
		const Left, Right, Top = Mesh:AddVertex(Base - Side), Mesh:AddVertex(Base + Side), Mesh:AddVertex(Tip)
		Mesh:AddTriangle(Left, Right, Top)
		Mesh:AddTriangle(Right, Left, Top)
		Rest[i], Tips[i], Ids[i] = Tip, Tip, Top
		Cell[i], Phase[i] = Z // 1 * Size + X // 1 + 1, X * 0.35 + Z * 0.21
	end
	return {
		Mesh = Mesh, Origin = Origin, Size = Size,
		Rest = Rest, Tips = Tips, Ids = Ids, Cell = Cell, Phase = Phase,
		Bend = table.create(Blades, vector.zero), Velocity = table.create(Blades, vector.zero),
		Push = table.create(Size * Size, vector.zero), Strength = table.create(Size * Size, 0), Active = {} :: { number }, Count = 0,
		Awake = false,
	}
end

type Chunk = typeof(PLANT(nil :: any, vector.zero, 0, 0))

const function UPDATE(Chunk: Chunk, Time: number, Dt: number, Pushers: { vector }, PusherCount: number): ()
	const Push, Strength, Active, Size = Chunk.Push, Chunk.Strength, Chunk.Active, Chunk.Size
	const Rest, Tips, Phase, Bend, Velocity = Chunk.Rest, Chunk.Tips, Chunk.Phase, Chunk.Bend, Chunk.Velocity
	const Half, Clock = Size / 2, Time * WIND_SPEED
	local Count = Chunk.Count
	for k = 1, PusherCount do
		const P = Pushers[k] - Chunk.Origin
		if math.max(math.abs(P.X - Half), math.abs(P.Z - Half)) < Half + PUSH_RADIUS then
			Count = SPLAT(Push, Strength, Active, Count, Size, Size, P.X, P.Z, PUSH_RADIUS, PUSH_POWER)
			Chunk.Awake = true
		end
	end
	Count = DECAY(Push, Strength, Active, Count, 0.9, 0.01)
	Chunk.Count = Count

	if Chunk.Awake then
		const Cell = Chunk.Cell
		const Ee, Ev, Ve, Vv = COEFFICIENTS(OMEGA, ZETA, Dt)
		for i, Base in Rest do
			const Goal, Speed = Push[Cell[i]], Velocity[i]
			const Offset = Bend[i] - Goal
			const New = Goal + Offset * Ee + Speed * Ev
			Bend[i], Velocity[i] = New, Offset * Ve + Speed * Vv
			const Lean = New + WIND * math.sin(Clock + Phase[i])
			Tips[i] = Base + Lean - UP * (vector.dot(Lean, Lean) * (0.5 / HEIGHT))
		end
		-- Only a chunk nobody pushes can fall asleep, so only then look for motion.
		if Count == 0 then
			local Largest = 0
			for i, Offset in Bend do
				const Speed = Velocity[i]
				Largest = math.max(Largest, vector.dot(Offset, Offset) + vector.dot(Speed, Speed))
			end
			if Largest < 1e-4 then
				Chunk.Awake = false
				for i in Bend do Bend[i], Velocity[i] = vector.zero, vector.zero end
			end
		end
	else
		for i, Base in Rest do
			const Lean = WIND * math.sin(Clock + Phase[i])
			Tips[i] = Base + Lean - UP * (vector.dot(Lean, Lean) * (0.5 / HEIGHT))
		end
	end
	Chunk.Mesh:BatchSetValues(Chunk.Ids, Tips)
end
