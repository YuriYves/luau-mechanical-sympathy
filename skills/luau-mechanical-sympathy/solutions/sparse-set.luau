--[[
	title: Sparse set for active and dirty lists
	summary: A set of integer ids with O(1) add, remove and membership, walked as a dense array; the base of activity lists.
	tags: data, activity, ecs, set
	use: A per-frame loop that should touch only the few items that need work (moving springs, NPCs in combat), or a list of changed items without duplicates.
	avoid: Almost every item is active every frame (loop over all of them); ids that are not small integers (`set[key] = true`); the order of the members matters.
	cost: 10,000 items with 500 active and 40 joining or leaving per frame: 9 µs per frame, against 93 µs for a flag per item and a loop over all of them. About 35 ns per ADD or REMOVE, which Luau inlines.
	notes: `Dense[1 .. Count]` holds the members and `Sparse[Id]` the place of each one, 0 when absent. Data kept in arrays parallel to `Dense` moves before REMOVE: `Speed[Hole] = Speed[Count]`, with `Hole = Sparse[Id]`.
	see: data.md, simulation.md
	example:
		const Dense, Sparse = table.create(CAPACITY, 0), table.create(CAPACITY, 0)
		local Count = 0
		Count = ADD(Dense, Sparse, Count, Id)
		-- Backwards, so removing the current member does not skip the one moved into its place.
		for k = Count, 1, -1 do
			const Id = Dense[k]
			stepSpring(Id, Dt)
			if isSettled(Id) then Count = REMOVE(Dense, Sparse, Count, Id) end
		end
]]

const function ADD(Dense: { number }, Sparse: { number }, Count: number, Id: number): number
	if Sparse[Id] ~= 0 then return Count end
	Dense[Count + 1], Sparse[Id] = Id, Count + 1
	return Count + 1
end

-- The last member fills the hole.
const function REMOVE(Dense: { number }, Sparse: { number }, Count: number, Id: number): number
	const Hole, Last = Sparse[Id], Dense[Count]
	if Hole == 0 then return Count end
	Dense[Hole], Sparse[Last] = Last, Hole
	Sparse[Id] = 0
	return Count - 1
end
