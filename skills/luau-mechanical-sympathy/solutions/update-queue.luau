--[[
	title: Priority queue for updating the most urgent items first
	summary: A binary max-heap of ids whose priorities can change; take the items that most need an update until the frame's budget is spent.
	tags: time, scheduling, heap, priority
	use: A fixed number of updates per frame, given to the items that are most wrong: distant NPCs to replan, level of detail, entities to send this tick.
	avoid: Every item ages at the same rate (time-slicer); priorities that change for almost every item every frame (sort, or use a few tiers); timers (`task.delay`).
	cost: 2,000 items, 200 raised and 50 updated per frame: 64 µs per frame, about 0.25 µs per call, against 546 µs for sorting them all. The comparisons mispredict often, which is normal for a heap.
	notes: Every item stays in the heap and the one just updated drops to priority 0. `Position[Id]` is its place in `Heap`. To add an item, append it and call UP. To remove one, move the last into its place, then call UP and DOWN on that place. Equal priorities come out in no fixed order.
	see: time.md, data.md
	example:
		-- Every priority starts equal, so any order is a valid heap: Heap[i] = i, Position[i] = i, Priority[i] = 0.
		for _, Id in MovedThisFrame do
			Priority[Id] += Moved[Id] * Importance[Id]
			UP(Heap, Position, Priority, Position[Id])
		end
		for _ = 1, 50 do
			const Id = Heap[1]
			replan(Id)
			Priority[Id] = 0
			DOWN(Heap, Position, Priority, 1)
		end
]]

-- Call after the priority of Heap[Index] went up.
const function UP(Heap: { number }, Position: { number }, Priority: { number }, Index: number): ()
	const Id = Heap[Index]
	const Key = Priority[Id]
	while Index > 1 do
		const Parent = Index // 2
		const Above = Heap[Parent]
		if Priority[Above] >= Key then break end
		Heap[Index], Position[Above] = Above, Index
		Index = Parent
	end
	Heap[Index], Position[Id] = Id, Index
end

-- Call after the priority of Heap[Index] went down.
const function DOWN(Heap: { number }, Position: { number }, Priority: { number }, Index: number): ()
	const Count = #Heap
	const Id = Heap[Index]
	const Key = Priority[Id]
	while Index * 2 <= Count do
		local Child = Index * 2
		if Child < Count and Priority[Heap[Child + 1]] > Priority[Heap[Child]] then Child += 1 end
		const Below = Heap[Child]
		if Priority[Below] <= Key then break end
		Heap[Index], Position[Below] = Below, Index
		Index = Child
	end
	Heap[Index], Position[Id] = Id, Index
end
