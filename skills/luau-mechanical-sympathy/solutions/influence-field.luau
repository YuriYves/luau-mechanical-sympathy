--[[
	title: Influence field (sources splat, consumers read one cell)
	summary: Inverts "every blade tests every player": sources write a fading push into a grid, consumers read one cell. Grass, foliage, water.
	tags: spatial, field, grass, simulation
	use: Many consumers and several sources: grass bending around players, foliage, ripples, footprints. The push fades by itself after the source leaves.
	avoid: Few consumers (test each source); effects finer than the cell; one fine field over a large map (1-stud cells over 2,048 x 2,048 studs are 4 million cells: use one per chunk, or one around the player).
	cost: 8,192 blades and 32 players splatting 3 studs: 0.29 ms per frame, against 8.3 ms for every blade testing every player. Most of it is the blades' reads, so more players cost little.
	notes: Positions and radii are in cells, measured from the corner of the field; leave consumers outside it out of the loop. A cell keeps the strongest push, so sources do not add up. `Active[1 .. Count]` lists the cells that hold something, and DECAY touches only those. The threshold keeps values out of the subnormal range, which is 20x slower on x86.
	see: spatial.md, simulation.md, cpu.md
	example:
		const Push, Strength, Active = table.create(COLUMNS * ROWS, vector.zero), table.create(COLUMNS * ROWS, 0), {}
		local Count = 0
		-- Once per blade, since blades do not move: Cell[i] = Z // 1 * COLUMNS + X // 1 + 1
		RunService.Heartbeat:Connect(function()
			for _, Root in PlayerRoots do
				const P = Root.Position - CORNER
				Count = SPLAT(Push, Strength, Active, Count, COLUMNS, ROWS, P.X, P.Z, 3, 1)
			end
			Count = DECAY(Push, Strength, Active, Count, 0.9, 0.01)
			for i, Cell in BladeCell do Target[i] = Push[Cell] end
		end)
]]

-- Writes a push away from (X, Z) into the cells whose centre is within Radius, falling from Power to 0. Returns the new active count.
const function SPLAT(Push: { vector }, Strength: { number }, Active: { number }, Count: number, Columns: number, Rows: number, X: number, Z: number, Radius: number, Power: number): number
	const MinX, MaxX = math.max(math.ceil(X - Radius - 0.5), 0), math.min(math.floor(X + Radius - 0.5), Columns - 1)
	for CellZ = math.max(math.ceil(Z - Radius - 0.5), 0), math.min(math.floor(Z + Radius - 0.5), Rows - 1) do
		const DZ, Row = CellZ + 0.5 - Z, CellZ * Columns + 1
		for CellX = MinX, MaxX do
			const DX, Cell = CellX + 0.5 - X, Row + CellX
			const Distance = math.sqrt(DX * DX + DZ * DZ)
			const New, Old = Power - Distance * Power / Radius, Strength[Cell]
			if New > Old then
				if Old == 0 then
					Count += 1
					Active[Count] = Cell
				end
				const Scale = New / math.max(Distance, 1e-9)
				Strength[Cell], Push[Cell] = New, vector.create(DX * Scale, 0, DZ * Scale)
			end
		end
	end
	return Count
end

-- Fades the active cells and clears those under Threshold. Returns the new active count.
const function DECAY(Push: { vector }, Strength: { number }, Active: { number }, Count: number, Factor: number, Threshold: number): number
	for k = Count, 1, -1 do
		const Cell = Active[k]
		const Left = Strength[Cell] * Factor
		if Left < Threshold then
			Strength[Cell], Push[Cell] = 0, vector.zero
			Active[k] = Active[Count]
			Count -= 1
		else
			Strength[Cell], Push[Cell] = Left, Push[Cell] * Factor
		end
	end
	return Count
end
