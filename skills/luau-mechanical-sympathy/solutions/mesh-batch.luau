--[[
	title: EditableMesh vertices kept in Lua, sent in one batch
	summary: Vertex positions live in a Lua array; each frame one BatchSetValues sends all of them or only the changed ones. 8x faster than SetPosition per vertex.
	tags: roblox, mesh, editablemesh, grass, batch
	use: Thousands of vertices that your code computes and that move often: grass, water, cloth.
	avoid: Vertices that change once in a while (`SetPosition`); more than 60,000 vertices or 20,000 triangles, the limit of one mesh (split into chunks).
	cost: Measured in Studio on 1,024 vertices: all of them in one batch 36 µs, all with `SetPosition` 297 µs, 100 changed ones with FLUSH 19 µs. FLUSH wins while fewer than about a fifth of the vertices change.
	notes: The Lua array is the source of truth and the mesh is never read back. `BatchSetValues` needs both arrays with the same length and cannot run in parallel: compute in parallel, then `task.synchronize()` and send.
	see: roblox.md, simulation.md
	example:
		-- Most vertices changed: write Positions[i] in the simulation loop, then send everything.
		Mesh:BatchSetValues(VertexIds, Positions)
		-- Few changed: the loop lists their indices, each one once (sparse-set), and only those go.
		FLUSH(Mesh, VertexIds, Positions, Dirty, DirtyCount)
]]

const SendIds: { number }, SendPositions: { vector } = {}, {}

-- Sends the vertices at the indices Dirty[1 .. Count]. VertexIds[i] is what AddVertex returned for Positions[i].
const function FLUSH(Mesh: EditableMesh, VertexIds: { number }, Positions: { vector }, Dirty: { number }, Count: number): ()
	if Count == 0 then return end
	for k = 1, Count do
		const i = Dirty[k]
		SendIds[k], SendPositions[k] = VertexIds[i], Positions[i]
	end
	-- The whole arrays go, so cut what a longer batch left.
	for k = #SendIds, Count + 1, -1 do
		SendIds[k], SendPositions[k] = nil, nil
	end
	Mesh:BatchSetValues(SendIds, SendPositions)
end
