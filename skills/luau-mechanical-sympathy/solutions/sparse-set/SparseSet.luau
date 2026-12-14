--!strict
--!optimize 2

--[[
	SparseSet
	A set of integer ids with O(1) add, remove and membership, kept as a dense
	array so the members can be walked with a plain numeric loop.
	lms solutions get sparse-set
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const SparseSet = {}
SparseSet.__index = SparseSet

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates an empty set for ids 1 .. Capacity; larger ids grow it.
function SparseSet.new(Capacity: size_t): SparseSet
	return setmetatable({
		Dense = table.create(Capacity, 0),
		Sparse = table.create(Capacity, 0),
		Count = 0,
	}, SparseSet)
end

-- Adds Id. Returns its position in Dense, or nothing if it was already a member.
function SparseSet.add(self: SparseSet, Id: size_t): size_t?
	const Sparse = self.Sparse
	if (Sparse[Id] or 0) ~= 0 then
		return nil
	end
	const Count: size_t = self.Count + 1
	self.Count = Count
	self.Dense[Count] = Id
	Sparse[Id] = Count
	return Count
end

-- Removes Id by moving the last member into its place. Returns the position
-- that was filled and the position the moved member came from (equal when Id
-- was last), so parallel arrays can be moved the same way.
function SparseSet.remove(self: SparseSet, Id: size_t): (size_t?, size_t?)
	const Sparse = self.Sparse
	const Hole: size_t = Sparse[Id] or 0
	if Hole == 0 then
		return nil, nil
	end
	const Dense = self.Dense
	const Last: size_t = self.Count
	const Moved: size_t = Dense[Last]
	Dense[Hole] = Moved
	Sparse[Moved] = Hole
	Dense[Last] = 0
	Sparse[Id] = 0
	self.Count = Last - 1
	return Hole, Last
end

-- Whether Id is a member.
function SparseSet.has(self: SparseSet, Id: size_t): boolean
	return (self.Sparse[Id] or 0) ~= 0
end

-- Removes every member, touching only the members.
function SparseSet.clear(self: SparseSet): ()
	const Dense, Sparse = self.Dense, self.Sparse
	for Index = 1, self.Count do
		Sparse[Dense[Index]] = 0
		Dense[Index] = 0
	end
	self.Count = 0
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type SparseSet = typeof(setmetatable({} :: {
	Dense	: array<size_t>,
	Sparse	: array<size_t>,
	Count	: size_t,
}, SparseSet))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return SparseSet
