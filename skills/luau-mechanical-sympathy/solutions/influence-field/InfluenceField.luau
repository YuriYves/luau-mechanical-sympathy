--!strict
--!optimize 2

--[[
	InfluenceField
	A grid over a rectangle of the XZ plane where sources (players, explosions)
	write a push away from themselves, and consumers (grass blades, particles)
	read the cell they stand in. The field fades by itself, and only cells that
	hold something are touched when it does.
	lms solutions get influence-field
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const InfluenceField = {}
InfluenceField.__index = InfluenceField

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function ACTIVATE(Field: InfluenceField, Cell: size_t): ()
	if Field.Slot[Cell] == 0 then
		const Count: size_t = Field.ActiveCount + 1
		Field.ActiveCount = Count
		Field.Active[Count] = Cell
		Field.Slot[Cell] = Count
	end
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates an empty field of Columns x Rows square cells of CellSize studs, with its corner at (OriginX, OriginZ).
function InfluenceField.new(OriginX: number, OriginZ: number, CellSize: number, Columns: size_t, Rows: size_t): InfluenceField
	const Cells: size_t = Columns * Rows
	return setmetatable({
		OriginX = OriginX,
		OriginZ = OriginZ,
		CellSize = CellSize,
		InverseCellSize = 1 / CellSize,
		Columns = Columns,
		Rows = Rows,
		PushX = table.create(Cells, 0),
		PushZ = table.create(Cells, 0),
		Strength = table.create(Cells, 0),
		Active = table.create(64, 0),
		Slot = table.create(Cells, 0),
		ActiveCount = 0,
	}, InfluenceField)
end

-- The cell under (X, Z), or 0 outside the field. Cells are numbered row by row along X.
function InfluenceField.cellAt(self: InfluenceField, X: number, Z: number): size_t
	const CellX: number = math.floor((X - self.OriginX) * self.InverseCellSize)
	const CellZ: number = math.floor((Z - self.OriginZ) * self.InverseCellSize)
	if CellX < 0 or CellX >= self.Columns or CellZ < 0 or CellZ >= self.Rows then
		return 0
	end
	return CellZ * self.Columns + CellX + 1
end

-- Writes a push away from (X, Z) into every cell whose centre is within Radius. The push falls
-- from Power at the source to 0 at Radius; a cell keeps the strongest push written to it.
function InfluenceField.splat(self: InfluenceField, X: number, Z: number, Radius: number, Power: number): ()
	const Size: number = self.CellSize
	const Inverse: number = self.InverseCellSize
	const OriginX, OriginZ = self.OriginX, self.OriginZ
	const Columns: size_t = self.Columns
	const MinX: number = math.max(math.ceil((X - Radius - OriginX) * Inverse - 0.5), 0)
	const MaxX: number = math.min(math.floor((X + Radius - OriginX) * Inverse - 0.5), Columns - 1)
	const MinZ: number = math.max(math.ceil((Z - Radius - OriginZ) * Inverse - 0.5), 0)
	const MaxZ: number = math.min(math.floor((Z + Radius - OriginZ) * Inverse - 0.5), self.Rows - 1)
	const PushX, PushZ, Strength = self.PushX, self.PushZ, self.Strength
	const Falloff: number = Power / Radius
	for CellZ = MinZ, MaxZ do
		const DZ: number = OriginZ + (CellZ + 0.5) * Size - Z
		const Row: size_t = CellZ * Columns + 1
		for CellX = MinX, MaxX do
			const DX: number = OriginX + (CellX + 0.5) * Size - X
			const Distance: number = math.sqrt(DX * DX + DZ * DZ)
			const Push: number = Power - Distance * Falloff
			const Cell: size_t = Row + CellX
			if Push > Strength[Cell] then
				const Scale: number = if Distance > 0 then Push / Distance else 0
				Strength[Cell] = Push
				PushX[Cell] = DX * Scale
				PushZ[Cell] = DZ * Scale
				ACTIVATE(self, Cell)
			end
		end
	end
end

-- Multiplies every active cell by Factor (0.9 per frame leaves 4% after half a second at 60 FPS)
-- and clears cells that fall below Threshold, so values never reach the slow subnormal range.
function InfluenceField.decay(self: InfluenceField, Factor: number, Threshold: number): ()
	const PushX, PushZ, Strength = self.PushX, self.PushZ, self.Strength
	const Active, Slot = self.Active, self.Slot
	local Count: size_t = self.ActiveCount
	for Index = Count, 1, -1 do
		const Cell: size_t = Active[Index]
		const Left: number = Strength[Cell] * Factor
		if Left < Threshold then
			Strength[Cell], PushX[Cell], PushZ[Cell] = 0, 0, 0
			const Moved: size_t = Active[Count]
			Active[Index] = Moved
			Slot[Moved] = Index
			Active[Count] = 0
			Slot[Cell] = 0
			Count -= 1
		else
			Strength[Cell] = Left
			PushX[Cell] *= Factor
			PushZ[Cell] *= Factor
		end
	end
	self.ActiveCount = Count
end

-- The push at (X, Z): two numbers, zero outside the field.
function InfluenceField.sample(self: InfluenceField, X: number, Z: number): (number, number)
	const Cell: size_t = self:cellAt(X, Z)
	if Cell == 0 then
		return 0, 0
	end
	return self.PushX[Cell], self.PushZ[Cell]
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type InfluenceField = typeof(setmetatable({} :: {
	OriginX			: number,
	OriginZ			: number,
	CellSize		: number,
	InverseCellSize	: number,
	Columns			: size_t,
	Rows			: size_t,
	PushX			: array<number>,
	PushZ			: array<number>,
	Strength		: array<number>,
	Active			: array<size_t>,
	Slot			: array<size_t>,
	ActiveCount		: size_t,
}, InfluenceField))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return InfluenceField
