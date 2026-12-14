--!strict
--!optimize 2

--[[
	MeshBatch
	Keeps the vertex positions of an EditableMesh in a Lua array and sends them
	with one BatchSetValues call per frame: all of them, or only the ones that
	changed since the last flush.
	lms solutions get mesh-batch
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const MeshBatch = {}
MeshBatch.__index = MeshBatch

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Wraps Mesh. Ids[i] is the vertex id (from AddVertex) of the vertex whose position is Positions[i];
-- both arrays are kept, not copied, and must have the same length.
function MeshBatch.new(Mesh: EditableMesh, Ids: array<number>, Positions: array<vector>): MeshBatch
	assert(#Ids == #Positions, "Ids and Positions must have the same length")
	const Count: size_t = #Ids
	return setmetatable({
		Mesh = Mesh,
		Ids = Ids,
		Positions = Positions,
		Dirty = table.create(Count, 0),
		Slot = table.create(Count, 0),
		DirtyCount = 0,
		SendIds = {},
		SendValues = {},
		SendCount = 0,
	}, MeshBatch)
end

-- Sets the position of vertex Index (an index into Ids, not a vertex id) and marks it for the next flush.
function MeshBatch.set(self: MeshBatch, Index: size_t, Position: vector): ()
	self.Positions[Index] = Position
	if self.Slot[Index] == 0 then
		const Count: size_t = self.DirtyCount + 1
		self.DirtyCount = Count
		self.Dirty[Count] = Index
		self.Slot[Index] = Count
	end
end

-- Sends the vertices marked by set since the last flush, in one call. Returns how many were sent.
function MeshBatch.flush(self: MeshBatch): size_t
	const Count: size_t = self.DirtyCount
	if Count == 0 then
		return 0
	end
	const Dirty, Slot, Ids, Positions = self.Dirty, self.Slot, self.Ids, self.Positions
	const SendIds, SendValues = self.SendIds, self.SendValues
	for Index = 1, Count do
		const Vertex: size_t = Dirty[Index]
		SendIds[Index] = Ids[Vertex]
		SendValues[Index] = Positions[Vertex]
		Slot[Vertex] = 0
	end
	-- BatchSetValues sends whole arrays, so cut what is left of a longer previous batch.
	for Index = Count + 1, self.SendCount do
		SendIds[Index] = nil
		SendValues[Index] = nil
	end
	self.SendCount = Count
	self.DirtyCount = 0
	self.Mesh:BatchSetValues(SendIds, SendValues)
	return Count
end

-- Sends every vertex in one call, for frames where most of them changed. Clears the marks.
function MeshBatch.flushAll(self: MeshBatch): ()
	const Slot, Dirty = self.Slot, self.Dirty
	for Index = 1, self.DirtyCount do
		Slot[Dirty[Index]] = 0
	end
	self.DirtyCount = 0
	self.Mesh:BatchSetValues(self.Ids, self.Positions)
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type MeshBatch = typeof(setmetatable({} :: {
	Mesh		: EditableMesh,
	Ids			: array<number>,
	Positions	: array<vector>,
	Dirty		: array<size_t>,
	Slot		: array<size_t>,
	DirtyCount	: size_t,
	SendIds		: array<number>,
	SendValues	: array<vector>,
	SendCount	: size_t,
}, MeshBatch))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return MeshBatch
