--!strict
--!optimize 2

--[[
	SpatialGrid
	A uniform grid over the XZ plane for points with integer ids. Each cell keeps
	its points in a linked list threaded through flat arrays, so inserting, moving
	and querying allocate nothing once every cell in use has been seen.
	lms solutions get spatial-grid
]]

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const OFFSET: number	= 32768 -- cell coordinates run from -32768 to 32767
const SPAN: number		= 65536
const ABSENT: number	= -1

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const SpatialGrid = {}
SpatialGrid.__index = SpatialGrid

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function KEY(CellX: number, CellZ: number): number
	return (CellX + OFFSET) * SPAN + (CellZ + OFFSET)
end

const function LINK(Grid: SpatialGrid, Id: size_t, Key: number): ()
	const Heads = Grid.Heads
	const Head: size_t = Heads[Key] or 0
	Grid.Next[Id] = Head
	Grid.Prev[Id] = 0
	if Head ~= 0 then
		Grid.Prev[Head] = Id
	end
	Heads[Key] = Id
	Grid.Cell[Id] = Key
end

const function UNLINK(Grid: SpatialGrid, Id: size_t): ()
	const Next: size_t = Grid.Next[Id]
	const Prev: size_t = Grid.Prev[Id]
	if Prev ~= 0 then
		Grid.Next[Prev] = Next
	else
		Grid.Heads[Grid.Cell[Id]] = Next
	end
	if Next ~= 0 then
		Grid.Prev[Next] = Prev
	end
	Grid.Cell[Id] = ABSENT
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates an empty grid with square cells of CellSize studs, sized for ids 1 .. Capacity.
function SpatialGrid.new(CellSize: number, Capacity: size_t): SpatialGrid
	return setmetatable({
		InverseCellSize = 1 / CellSize,
		X = table.create(Capacity, 0),
		Z = table.create(Capacity, 0),
		Cell = table.create(Capacity, ABSENT),
		Next = table.create(Capacity, 0),
		Prev = table.create(Capacity, 0),
		Heads = {},
		Count = 0,
	}, SpatialGrid)
end

-- Adds Id at (X, Z), or moves it there if it is already in the grid.
function SpatialGrid.insert(self: SpatialGrid, Id: size_t, X: number, Z: number): ()
	if (self.Cell[Id] or ABSENT) ~= ABSENT then
		self:move(Id, X, Z)
		return
	end
	const Inverse: number = self.InverseCellSize
	self.X[Id] = X
	self.Z[Id] = Z
	LINK(self, Id, KEY(math.floor(X * Inverse), math.floor(Z * Inverse)))
	self.Count += 1
end

-- Moves Id to (X, Z); it changes lists only when it changes cells.
function SpatialGrid.move(self: SpatialGrid, Id: size_t, X: number, Z: number): ()
	const Inverse: number = self.InverseCellSize
	const Key: number = KEY(math.floor(X * Inverse), math.floor(Z * Inverse))
	self.X[Id] = X
	self.Z[Id] = Z
	if Key ~= self.Cell[Id] then
		UNLINK(self, Id)
		LINK(self, Id, Key)
	end
end

-- Removes Id if it is in the grid.
function SpatialGrid.remove(self: SpatialGrid, Id: size_t): ()
	if (self.Cell[Id] or ABSENT) == ABSENT then
		return
	end
	UNLINK(self, Id)
	self.Count -= 1
end

-- Writes the ids within Radius of (X, Z) to Out[1 .. n] and returns n. Out is not cleared past n.
function SpatialGrid.queryRadius(self: SpatialGrid, X: number, Z: number, Radius: number, Out: array<size_t>): size_t
	const Inverse: number = self.InverseCellSize
	const MinZ: number = math.floor((Z - Radius) * Inverse)
	const MaxZ: number = math.floor((Z + Radius) * Inverse)
	const Squared: number = Radius * Radius
	const Heads, Next, Xs, Zs = self.Heads, self.Next, self.X, self.Z
	local Found: size_t = 0
	for CellX = math.floor((X - Radius) * Inverse), math.floor((X + Radius) * Inverse) do
		const Row: number = KEY(CellX, 0)
		for CellZ = MinZ, MaxZ do
			local Id: size_t = Heads[Row + CellZ] or 0
			while Id ~= 0 do
				const DX: number = Xs[Id] - X
				const DZ: number = Zs[Id] - Z
				if DX * DX + DZ * DZ <= Squared then
					Found += 1
					Out[Found] = Id
				end
				Id = Next[Id]
			end
		end
	end
	return Found
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t						= number
type array<T=size_t>			= { T }
type hash<K=string, V=size_t>	= { [K]: V }

export type SpatialGrid = typeof(setmetatable({} :: {
	InverseCellSize	: number,
	X				: array<number>,
	Z				: array<number>,
	Cell			: array<number>,
	Next			: array<size_t>,
	Prev			: array<size_t>,
	Heads			: hash<number, size_t>,
	Count			: size_t,
}, SpatialGrid))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return SpatialGrid
