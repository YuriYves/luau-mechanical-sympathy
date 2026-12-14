--!strict
--!optimize 2

--[[
	GrassChunk
	One square chunk of interactive grass in one EditableMesh: blades sway in a
	stateless wind, bend away from pushers (players) through an influence field
	and springs, and spring back. Springs only run while something is pushing or
	still moving; a quiet chunk costs only the wind and one upload.
	Needs the sibling modules InfluenceField, SpringBank and MeshBatch.
	lms solutions get grass-chunk
]]

--//===---------------------------------===//
--// Dependencies
--//===---------------------------------===//

const InfluenceField = require("./InfluenceField")
const SpringBank = require("./SpringBank")
const MeshBatch = require("./MeshBatch")

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const BLADE_HEIGHT: number		= 2
const BLADE_HALF_WIDTH: number	= 0.08
const SPRING_FREQUENCY: number	= 1.2 -- oscillations per second
const SPRING_DAMPING: number	= 0.35
const FIELD_DECAY: number		= 0.9 -- per update
const FIELD_THRESHOLD: number	= 0.01
const SETTLED: number			= 1e-4 -- squared offset and speed under which a chunk sleeps
const UP: vector				= vector.create(0, 1, 0)

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const GrassChunk = {}
GrassChunk.__index = GrassChunk

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Fills Mesh with Count blades scattered over the square from Origin to Origin + (Size, 0, Size), Size in whole studs. Seed makes the scatter repeatable.
function GrassChunk.new(Mesh: EditableMesh, Origin: vector, Size: size_t, Count: size_t, Seed: number): GrassChunk
	const Rng: Random = Random.new(Seed)
	const Field = InfluenceField.new(Origin.X, Origin.Z, 1, Size, Size)
	const Springs = SpringBank.new(Count, SPRING_FREQUENCY, SPRING_DAMPING)
	const Rest: array<vector> = table.create(Count, vector.zero)
	const Tips: array<vector> = table.create(Count, vector.zero)
	const TipIds: array<number> = table.create(Count, 0)
	const Cells: array<size_t> = table.create(Count, 0)
	const Phase: array<number> = table.create(Count, 0)

	for Index = 1, Count do
		const X: number = Origin.X + Rng:NextNumber() * (Size - 1e-6)
		const Z: number = Origin.Z + Rng:NextNumber() * (Size - 1e-6)
		const Angle: number = Rng:NextNumber() * math.pi
		const Side: vector = vector.create(math.cos(Angle), 0, math.sin(Angle)) * BLADE_HALF_WIDTH
		const Base: vector = vector.create(X, Origin.Y, Z)
		const Tip: vector = Base + UP * (BLADE_HEIGHT * (0.7 + 0.6 * Rng:NextNumber()))

		const Left: number = Mesh:AddVertex(Base - Side)
		const Right: number = Mesh:AddVertex(Base + Side)
		const Top: number = Mesh:AddVertex(Tip)
		Mesh:AddTriangle(Left, Right, Top)
		Mesh:AddTriangle(Right, Left, Top) -- the back face, so the blade shows from both sides

		Rest[Index] = Tip
		Tips[Index] = Tip
		TipIds[Index] = Top
		Cells[Index] = Field:cellAt(X, Z)
		Phase[Index] = X * 0.35 + Z * 0.21
		Springs:add(vector.zero, vector.zero)
	end

	return setmetatable({
		Origin = Origin,
		Size = Size,
		Count = Count,
		Field = Field,
		Springs = Springs,
		Batch = MeshBatch.new(Mesh, TipIds, Tips),
		Rest = Rest,
		Tips = Tips,
		Cells = Cells,
		Phase = Phase,
		Awake = false,
		TargetsClear = true,
		WindDirection = vector.create(1, 0, 0.3),
		WindAmplitude = 0.25,
		WindSpeed = 2.2,
		PushRadius = 2.5,
		PushPower = 1.2,
	}, GrassChunk)
end

-- Advances the chunk to time Time (seconds) after Dt seconds since its last update, pushed by Pushers[1 .. PusherCount] (positions, usually player roots), and uploads the blade tips.
-- Call it every frame for near chunks and less often for far ones, with the elapsed time.
function GrassChunk.update(self: GrassChunk, Time: number, Dt: number, Pushers: array<vector>, PusherCount: size_t): ()
	const Field = self.Field
	const Origin: vector = self.Origin
	const Radius: number = self.PushRadius
	const Low: number = -Radius
	const High: number = self.Size + Radius

	-- Pushers write into the field; only those within reach of the chunk count.
	for Index = 1, PusherCount do
		const P: vector = Pushers[Index]
		const X: number, Z: number = P.X - Origin.X, P.Z - Origin.Z
		if X > Low and X < High and Z > Low and Z < High then
			Field:splat(P.X, P.Z, Radius, self.PushPower)
			self.Awake = true
		end
	end
	Field:decay(FIELD_DECAY, FIELD_THRESHOLD)

	const Rest, Tips, Phase = self.Rest, self.Tips, self.Phase
	const Wind: vector = vector.normalize(self.WindDirection) * self.WindAmplitude
	const Clock: number = Time * self.WindSpeed

	if self.Awake then
		const Springs = self.Springs
		const Bend, Velocity, Target = Springs.Position, Springs.Velocity, Springs.Target
		const Pushing: boolean = Field.ActiveCount > 0
		-- The targets change only while the field holds something; once it empties they are zeroed once.
		if Pushing or not self.TargetsClear then
			const PushX, PushZ = Field.PushX, Field.PushZ
			for Index, Cell in self.Cells do
				Target[Index] = vector.create(PushX[Cell], 0, PushZ[Cell])
			end
			self.TargetsClear = not Pushing
		end
		Springs:step(Dt)

		for Index, Base in Rest do
			const Offset: vector = Bend[Index] + Wind * math.sin(Clock + Phase[Index])
			-- Lower the tip as it bends, so the blade keeps roughly its length.
			Tips[Index] = Base + Offset - UP * (vector.dot(Offset, Offset) * (0.5 / BLADE_HEIGHT))
		end

		-- Only a chunk nobody pushes can fall asleep, so only then look for the largest motion.
		if not Pushing then
			local Largest: number = 0
			for Index, Offset in Bend do
				const Speed: vector = Velocity[Index]
				Largest = math.max(Largest, vector.dot(Offset, Offset) + vector.dot(Speed, Speed))
			end
			if Largest < SETTLED then
				self.Awake = false
				for Index = 1, self.Count do
					Bend[Index] = vector.zero
					Velocity[Index] = vector.zero
				end
			end
		end
	else
		for Index, Base in Rest do
			const Offset: vector = Wind * math.sin(Clock + Phase[Index])
			Tips[Index] = Base + Offset - UP * (vector.dot(Offset, Offset) * (0.5 / BLADE_HEIGHT))
		end
	end

	self.Batch:flushAll()
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type GrassChunk = typeof(setmetatable({} :: {
	Origin			: vector,
	Size			: size_t,
	Count			: size_t,
	Field			: InfluenceField.InfluenceField,
	Springs			: SpringBank.SpringBank,
	Batch			: MeshBatch.MeshBatch,
	Rest			: array<vector>,
	Tips			: array<vector>,
	Cells			: array<size_t>,
	Phase			: array<number>,
	Awake			: boolean,
	TargetsClear	: boolean,
	WindDirection	: vector,
	WindAmplitude	: number,
	WindSpeed		: number,
	PushRadius		: number,
	PushPower		: number,
}, GrassChunk))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return GrassChunk