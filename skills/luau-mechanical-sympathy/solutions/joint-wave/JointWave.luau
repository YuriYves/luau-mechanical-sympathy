--!strict
--!optimize 2

--[[
	JointWave
	Moves many parts by a formula (a sea of parts, swaying props, bobbing
	platforms) through Motor6D.Transform: each part is jointed once to an
	anchored root, and each frame only the joints' Transform is written. The
	engine applies all of them later, in one parallel batch.
	lms solutions get joint-wave
]]

--//===---------------------------------===//
--// Constants
--//===---------------------------------===//

const TAU: number = 2 * math.pi

--//===---------------------------------===//
--// Class
--//===---------------------------------===//

const JointWave = {}
JointWave.__index = JointWave

--//===---------------------------------===//
--// Public
--//===---------------------------------===//

-- Joints every part to Root (which must be anchored) with a Motor6D and unanchors the parts.
-- The parts keep their current placement until update is called.
function JointWave.new(Root: BasePart, Parts: array<BasePart>): JointWave
	const Count: size_t = #Parts
	const Motors: array<Motor6D> = table.create(Count)
	const BaseX: array<number> = table.create(Count, 0)
	const BaseZ: array<number> = table.create(Count, 0)
	const RootFrame: CFrame = Root.CFrame
	for Index, Part in Parts do
		const Offset: CFrame = RootFrame:ToObjectSpace(Part.CFrame)
		const Translation: CFrame = CFrame.new(Offset.Position)
		const Motor: Motor6D = Instance.new("Motor6D")
		Motor.Name = "JointWave"
		Motor.Part0 = Root
		Motor.Part1 = Part
		-- C0 carries the position and C1 the rotation, so Transform moves along the root's axes.
		Motor.C0 = Translation
		Motor.C1 = Offset:Inverse() * Translation
		Motor.Parent = Part
		Part.Anchored = false
		Motors[Index] = Motor
		BaseX[Index] = Offset.Position.X
		BaseZ[Index] = Offset.Position.Z
	end
	return setmetatable({
		Parts = table.clone(Parts),
		Motors = Motors,
		BaseX = BaseX,
		BaseZ = BaseZ,
		Count = Count,
		Amplitude = 1,
		Wavelength = 24,
		Speed = 8,
	}, JointWave)
end

-- Writes the wave height at time Time (seconds) to joints First .. Last (default all).
-- The wave is a pure function of position and time, so any subset can be updated on any frame.
function JointWave.update(self: JointWave, Time: number, First: size_t?, Last: size_t?): ()
	const Number: number = TAU / self.Wavelength
	const Phase: number = Time * self.Speed * Number
	const Amplitude: number = self.Amplitude
	const Motors, BaseX, BaseZ = self.Motors, self.BaseX, self.BaseZ
	for Index = First or 1, Last or self.Count do
		const Height: number = Amplitude * (math.sin(BaseX[Index] * Number - Phase)
			+ 0.5 * math.sin(BaseZ[Index] * Number * 0.7 + Phase * 1.3))
		Motors[Index].Transform = CFrame.new(0, Height, 0)
	end
end

-- Writes Transforms[Index] to joint Index for every joint, for formulas other than the wave.
function JointWave.write(self: JointWave, Transforms: array<CFrame>): ()
	for Index, Motor in self.Motors do
		Motor.Transform = Transforms[Index]
	end
end

-- Removes the joints and anchors the parts where they are.
function JointWave.destroy(self: JointWave): ()
	for Index, Part in self.Parts do
		const Placement: CFrame = Part.CFrame
		self.Motors[Index]:Destroy()
		Part.Anchored = true
		Part.CFrame = Placement
	end
	table.clear(self.Motors)
	self.Count = 0
end

--//===---------------------------------===//
--// Aliases
--//===---------------------------------===//

type size_t			= number
type array<T=size_t>	= { T }

export type JointWave = typeof(setmetatable({} :: {
	Parts		: array<BasePart>,
	Motors		: array<Motor6D>,
	BaseX		: array<number>,
	BaseZ		: array<number>,
	Count		: size_t,
	Amplitude	: number,
	Wavelength	: number,
	Speed		: number,
}, JointWave))

--//===---------------------------------===//
--// Return
--//===---------------------------------===//

return JointWave
