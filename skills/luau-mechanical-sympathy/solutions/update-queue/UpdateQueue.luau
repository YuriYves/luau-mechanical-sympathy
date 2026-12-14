--!strict
--!optimize 2

--[[
	UpdateQueue
	A binary max-heap of integer ids keyed by a priority, with each id's place in
	the heap tracked so its priority can be raised or lowered in O(log n). Each
	frame, pop the ids that most need an update until the budget runs out.
	lms solutions get update-queue
]]

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const UpdateQueue = {}
UpdateQueue.__index = UpdateQueue

--//===---------------------------------===//
--// Private
--//===---------------------------------===//

const function SIFT_UP(Queue: UpdateQueue, Index: size_t): ()
	const Heap, Priority, Position = Queue.Heap, Queue.Priority, Queue.Position
	const Id: size_t = Heap[Index]
	const Key: number = Priority[Id]
	while Index > 1 do
		const Parent: size_t = Index // 2
		const Above: size_t = Heap[Parent]
		if Priority[Above] >= Key then
			break
		end
		Heap[Index] = Above
		Position[Above] = Index
		Index = Parent
	end
	Heap[Index] = Id
	Position[Id] = Index
end

const function SIFT_DOWN(Queue: UpdateQueue, Index: size_t): ()
	const Heap, Priority, Position = Queue.Heap, Queue.Priority, Queue.Position
	const Count: size_t = Queue.Count
	const Id: size_t = Heap[Index]
	const Key: number = Priority[Id]
	while true do
		local Child: size_t = Index * 2
		if Child > Count then
			break
		end
		if Child < Count and Priority[Heap[Child + 1]] > Priority[Heap[Child]] then
			Child += 1
		end
		const Below: size_t = Heap[Child]
		if Priority[Below] <= Key then
			break
		end
		Heap[Index] = Below
		Position[Below] = Index
		Index = Child
	end
	Heap[Index] = Id
	Position[Id] = Index
end

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Creates an empty queue for ids 1 .. Capacity; larger ids grow it.
function UpdateQueue.new(Capacity: size_t): UpdateQueue
	return setmetatable({
		Heap = table.create(Capacity, 0),
		Priority = table.create(Capacity, 0),
		Position = table.create(Capacity, 0),
		Count = 0,
	}, UpdateQueue)
end

-- Inserts Id with Key as its priority, or changes its priority if it is already queued.
function UpdateQueue.push(self: UpdateQueue, Id: size_t, Key: number): ()
	const Index: size_t = self.Position[Id] or 0
	if Index ~= 0 then
		const Old: number = self.Priority[Id]
		self.Priority[Id] = Key
		if Key > Old then
			SIFT_UP(self, Index)
		elseif Key < Old then
			SIFT_DOWN(self, Index)
		end
		return
	end
	const Count: size_t = self.Count + 1
	self.Count = Count
	self.Heap[Count] = Id
	self.Priority[Id] = Key
	SIFT_UP(self, Count)
end

-- Removes and returns the id with the highest priority and that priority, or nothing when empty.
function UpdateQueue.pop(self: UpdateQueue): (size_t?, number)
	const Count: size_t = self.Count
	if Count == 0 then
		return nil, 0
	end
	const Heap = self.Heap
	const Top: size_t = Heap[1]
	const Key: number = self.Priority[Top]
	const Last: size_t = Heap[Count]
	Heap[Count] = 0
	self.Position[Top] = 0
	self.Count = Count - 1
	if Count > 1 then
		Heap[1] = Last
		SIFT_DOWN(self, 1)
	end
	return Top, Key
end

-- The id with the highest priority and that priority, without removing it.
function UpdateQueue.peek(self: UpdateQueue): (size_t?, number)
	if self.Count == 0 then
		return nil, 0
	end
	const Top: size_t = self.Heap[1]
	return Top, self.Priority[Top]
end

-- Removes Id if it is queued.
function UpdateQueue.remove(self: UpdateQueue, Id: size_t): ()
	const Index: size_t = self.Position[Id] or 0
	if Index == 0 then
		return
	end
	const Heap = self.Heap
	const Count: size_t = self.Count
	const Last: size_t = Heap[Count]
	Heap[Count] = 0
	self.Position[Id] = 0
	self.Count = Count - 1
	if Index < Count then
		Heap[Index] = Last
		self.Position[Last] = Index
		SIFT_UP(self, Index)
		SIFT_DOWN(self, self.Position[Last])
	end
end

-- Whether Id is queued.
function UpdateQueue.has(self: UpdateQueue, Id: size_t): boolean
	return (self.Position[Id] or 0) ~= 0
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type UpdateQueue = typeof(setmetatable({} :: {
	Heap		: array<size_t>,
	Priority	: array<number>,
	Position	: array<size_t>,
	Count		: size_t,
}, UpdateQueue))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return UpdateQueue
