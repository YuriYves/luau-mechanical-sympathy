--[[
	title: Moving many parts through Motor6D.Transform
	summary: A sea of parts (or any parts that follow a formula) jointed once to an anchored root; each frame only the joints' Transform is written, and the engine applies them in one batch.
	tags: roblox, parts, animation, joints, transform
	use: Hundreds to a few thousand parts whose motion is a formula: a sea of parts, swaying lamps, bobbing platforms, spinning decorations.
	avoid: Parts that collide or fall on their own (`workspace:BulkMoveTo`); joints an `Animator` plays on; a handful of parts (write `CFrame`); tens of thousands (mesh-batch).
	cost: 1,024 parts: 0.34 ms per frame in Lua. The write costs about the same as `CFrame` (196 against 209 ns in Studio); the gain is in the engine, which applies all transforms later in one parallel batch, and was not measured here: compare in the MicroProfiler.
	notes: The root is anchored and the parts become one assembly with it. `C0` holds the place and `C1` the rotation, so Transform moves along the root's axes and an identity Transform leaves the part where it was. The wave is a function of position and time, so any range can be updated on any frame (time-slicer). In an Actor, compute in parallel and write after `task.synchronize()`.
	see: roblox.md, simulation.md, time.md
	example:
		const Motors, Places = {}, {}
		for i, Part in workspace.Sea.Tiles:GetChildren() do
			Motors[i] = JOIN(workspace.Sea.Root, Part)
			Places[i] = Motors[i].C0.Position
		end
		RunService.PreSimulation:Connect(function() WAVE(Motors, Places, os.clock(), 1, #Motors) end)
]]

const AMPLITUDE, WAVELENGTH, SPEED = 1, 24, 8 -- studs, studs, studs per second
const K = 2 * math.pi / WAVELENGTH

const function JOIN(Root: BasePart, Part: BasePart): Motor6D
	const Offset = Root.CFrame:ToObjectSpace(Part.CFrame)
	const Place = CFrame.new(Offset.Position)
	const Motor = Instance.new("Motor6D")
	Motor.Part0, Motor.Part1 = Root, Part
	Motor.C0, Motor.C1 = Place, Offset:Inverse() * Place
	Motor.Parent = Part
	Part.Anchored = false
	return Motor
end

-- Places are the parts' positions relative to the root, read once.
const function WAVE(Motors: { Motor6D }, Places: { Vector3 }, Time: number, First: number, Last: number): ()
	const Phase = Time * SPEED * K
	for i = First, Last do
		const P = Places[i]
		Motors[i].Transform = CFrame.new(0, AMPLITUDE * (math.sin(P.X * K - Phase) + 0.5 * math.sin(P.Z * K * 0.7 + Phase * 1.3)), 0)
	end
end
