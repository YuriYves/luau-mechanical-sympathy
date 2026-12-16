--[[
	title: Spatial hash grid for moving points
	summary: Radius queries over thousands of moving points on the XZ plane; building and querying allocate nothing once every cell in use was seen.
	tags: spatial, grid, query, neighbours
	use: Hundreds to tens of thousands of points kept in Lua (agents, particles, projectiles) that move every frame and ask "what is near here" many times per frame, with radii of similar size.
	avoid: A few dozen points (brute force is as fast); points that never move (sort them once); radii many times the cell; parts already in the Workspace (`GetPartBoundsInRadius`); a lot of vertical spread.
	cost: 1,000 agents moving and each querying 8 studs around itself: 0.7 ms per frame, against 25.7 ms for every agent testing every agent. Rebuilding is about a tenth of it.
	notes: Make the cell as large as the usual radius. Each cell is a linked list threaded through `Next`, so rebuilding is one pass. Cells run from -32768 to 32767. FIND writes the ids to `Out[1 .. n]` and leaves what is past `n`.
	see: spatial.md, data.md
	example:
		const INV_CELL = 1 / 8
		const Heads, Next, Near = {}, table.create(#Xs, 0), {}
		RunService.Heartbeat:Connect(function()
			BUILD(Heads, Next, Xs, Zs, INV_CELL)
			for Id, X in Xs do
				for k = 1, FIND(Heads, Next, Xs, Zs, INV_CELL, X, Zs[Id], 8, Near) do
					if Near[k] ~= Id then separate(Id, Near[k]) end
				end
			end
		end)
]]

-- Xs and Zs are dense: when a point leaves, swap the last one into its place.
const function BUILD(Heads: { [number]: number }, Next: { number }, Xs: { number }, Zs: { number }, InvCell: number): ()
	table.clear(Heads)
	for Id, X in Xs do
		const Key = (X * InvCell // 1 + 32768) * 65536 + Zs[Id] * InvCell // 1
		Next[Id] = Heads[Key] or 0
		Heads[Key] = Id
	end
end

const function FIND(Heads: { [number]: number }, Next: { number }, Xs: { number }, Zs: { number }, InvCell: number, X: number, Z: number, Radius: number, Out: { number }): number
	const MinZ, MaxZ = (Z - Radius) * InvCell // 1, (Z + Radius) * InvCell // 1
	const Squared = Radius * Radius
	local Found = 0
	for CellX = (X - Radius) * InvCell // 1, (X + Radius) * InvCell // 1 do
		const Row = (CellX + 32768) * 65536
		for Key = Row + MinZ, Row + MaxZ do
			local Id = Heads[Key] or 0
			while Id ~= 0 do
				const DX, DZ = Xs[Id] - X, Zs[Id] - Z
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
