--!nocheck
-- Roblox API mock for lms. Loaded as chunk "=lms_roblox" before the user's code.
-- Goal: let ordinary Roblox gameplay code run locally so its Luau part can be traced exactly.
-- The mock's own instructions are invisible to the trace; every member access / method call / arithmetic the user's code performs on these objects is recorded as an api_* event at the user's instruction and priced from catalog.json ("api"). Behaviour is deliberately simple and deterministic: properties hold values, children can be found by name, signals connect but never fire, raycasts hit nothing, task.wait returns.

local vec = vector.create
local ZERO = vec(0, 0, 0)

---------------------------------------------------------------- signals
local SignalMT = {__type = "RBXScriptSignal"}
local ConnMT = {__type = "RBXScriptConnection"}
local function Signal_new()
	local u = newproxy(true)
	local m = getmetatable(u)
	for k, v in SignalMT do m[k] = v end
	return u
end
local function Conn_new()
	local u = newproxy(true)
	local m = getmetatable(u)
	for k, v in ConnMT do m[k] = v end
	return u
end
local function Signal_Connect(_, fn) return Conn_new() end
local function Signal_Wait() return nil end
local function Conn_Disconnect() end
SignalMT.__index = function(_, k)
	if k == "Connect" or k == "Once" or k == "ConnectParallel" then return Signal_Connect end
	if k == "Wait" then return Signal_Wait end
	return nil
end
ConnMT.__index = function(_, k)
	if k == "Disconnect" then return Conn_Disconnect end
	if k == "Connected" then return true end
	return nil
end

---------------------------------------------------------------- CFrame (position + 3x3 rotation)
local CF = setmetatable({}, {__mode = "k"})
local CFrameMT = {__type = "CFrame"}
local function CFrame_make(p, r)
	local u = newproxy(true)
	local m = getmetatable(u)
	for k, v in CFrameMT do m[k] = v end
	CF[u] = {p = p, r = r or {1, 0, 0, 0, 1, 0, 0, 0, 1}}
	return u
end
local function rotmul(a, b)
	local o = table.create(9)
	for i = 0, 2 do
		for j = 0, 2 do
			o[i * 3 + j + 1] = a[i * 3 + 1] * b[j + 1] + a[i * 3 + 2] * b[j + 4] + a[i * 3 + 3] * b[j + 7]
		end
	end
	return o
end
local function rotvec(r, v)
	return vec(r[1] * v.X + r[2] * v.Y + r[3] * v.Z, r[4] * v.X + r[5] * v.Y + r[6] * v.Z, r[7] * v.X + r[8] * v.Y + r[9] * v.Z)
end
local function CFrame_new(x, y, z, ...)
	if x == nil then return CFrame_make(ZERO) end
	if type(x) == "vector" then
		if type(y) == "vector" then -- CFrame.new(pos, lookAt)
			return CFrame_make(x)
		end
		return CFrame_make(x)
	end
	return CFrame_make(vec(x, y, z))
end
local function CFrame_Angles(rx, ry, rz)
	local cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
	local X = {1, 0, 0, 0, cx, -sx, 0, sx, cx}
	local Y = {cy, 0, sy, 0, 1, 0, -sy, 0, cy}
	local Z = {cz, -sz, 0, sz, cz, 0, 0, 0, 1}
	return CFrame_make(ZERO, rotmul(rotmul(X, Y), Z))
end
local function CFrame_lookAt(a, b) return CFrame_make(a) end
local function CFrame_Inverse(self)
	local c = CF[self]
	local r = c.r
	local t = {r[1], r[4], r[7], r[2], r[5], r[8], r[3], r[6], r[9]}
	return CFrame_make(-rotvec(t, c.p), t)
end
local function CFrame_Lerp(self, other, a)
	local c, d = CF[self], CF[other]
	return CFrame_make(c.p + (d.p - c.p) * a, c.r)
end
local function CFrame_ToWorldSpace(self, o) local c, d = CF[self], CF[o]; return CFrame_make(c.p + rotvec(c.r, d.p), rotmul(c.r, d.r)) end
local function CFrame_ToObjectSpace(self, o) return CFrame_Inverse(self) * o end
local function CFrame_PointToWorldSpace(self, v) local c = CF[self]; return c.p + rotvec(c.r, v) end
local function CFrame_PointToObjectSpace(self, v) return CFrame_Inverse(self) * v end
local function CFrame_VectorToWorldSpace(self, v) return rotvec(CF[self].r, v) end
local function CFrame_GetComponents(self) local c = CF[self]; local r = c.r; return c.p.X, c.p.Y, c.p.Z, r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9] end
local function CFrame_ToEulerAnglesXYZ() return 0, 0, 0 end
CFrameMT.__index = function(self, k)
	local c = CF[self]
	if k == "Position" or k == "p" then return c.p end
	if k == "X" then return c.p.X elseif k == "Y" then return c.p.Y elseif k == "Z" then return c.p.Z end
	if k == "LookVector" then return vec(-c.r[3], -c.r[6], -c.r[9]) end
	if k == "RightVector" then return vec(c.r[1], c.r[4], c.r[7]) end
	if k == "UpVector" then return vec(c.r[2], c.r[5], c.r[8]) end
	if k == "Rotation" then return CFrame_make(ZERO, c.r) end
	if k == "Inverse" then return CFrame_Inverse elseif k == "Lerp" then return CFrame_Lerp
	elseif k == "ToWorldSpace" then return CFrame_ToWorldSpace elseif k == "ToObjectSpace" then return CFrame_ToObjectSpace
	elseif k == "PointToWorldSpace" then return CFrame_PointToWorldSpace elseif k == "PointToObjectSpace" then return CFrame_PointToObjectSpace
	elseif k == "VectorToWorldSpace" then return CFrame_VectorToWorldSpace elseif k == "GetComponents" then return CFrame_GetComponents
	elseif k == "ToEulerAnglesXYZ" or k == "ToOrientation" then return CFrame_ToEulerAnglesXYZ end
	return nil
end
CFrameMT.__mul = function(a, b)
	local c = CF[a]
	if type(b) == "vector" then return c.p + rotvec(c.r, b) end
	local d = CF[b]
	return CFrame_make(c.p + rotvec(c.r, d.p), rotmul(c.r, d.r))
end
CFrameMT.__add = function(a, v) local c = CF[a]; return CFrame_make(c.p + v, c.r) end
CFrameMT.__sub = function(a, v) local c = CF[a]; return CFrame_make(c.p - v, c.r) end
CFrameMT.__eq = function(a, b) return rawequal(a, b) end
CFrameMT.__tostring = function(a) return "CFrame" end
local CFrame = {new = CFrame_new, Angles = CFrame_Angles, fromEulerAnglesXYZ = CFrame_Angles, fromOrientation = CFrame_Angles,
	lookAt = CFrame_lookAt, fromMatrix = function(p) return CFrame_make(p) end, identity = CFrame_make(ZERO)}

---------------------------------------------------------------- value types used as plain tables
local function Color3_new(r, g, b) return {R = r or 0, G = g or 0, B = b or 0} end
local function Color3_fromRGB(r, g, b) return {R = (r or 0) / 255, G = (g or 0) / 255, B = (b or 0) / 255} end
local function UDim2_new(a, b, c, d) return {X = {Scale = a, Offset = b}, Y = {Scale = c, Offset = d}} end
local function TweenInfo_new(...) return {...} end
local function RaycastParams_new() return {FilterDescendantsInstances = {}} end
local function OverlapParams_new() return {FilterDescendantsInstances = {}} end

local EnumMT = {}
EnumMT.__index = function(t, k)
	local sub = setmetatable({}, {__index = function(s, n) local v = k .. "." .. n; rawset(s, n, v); return v end})
	rawset(t, k, sub)
	return sub
end
local Enum = setmetatable({}, EnumMT)

---------------------------------------------------------------- Instances
local D = setmetatable({}, {__mode = "k"}) -- instance -> {props, children(list), attrs, signals}
local InstanceMT = {__type = "Instance"}
local Methods = {}

local EVENTS = {Changed = true, ChildAdded = true, ChildRemoved = true, DescendantAdded = true, DescendantRemoving = true,
	AncestryChanged = true, Destroying = true, Touched = true, TouchEnded = true, Heartbeat = true, RenderStepped = true,
	Stepped = true, PreSimulation = true, PostSimulation = true, PlayerAdded = true, PlayerRemoving = true,
	CharacterAdded = true, CharacterRemoving = true, Died = true, HealthChanged = true, Running = true, Jumping = true,
	Event = true, OnServerEvent = true, OnClientEvent = true, OnInvoke = true, MouseButton1Click = true,
	MouseButton1Down = true, Activated = true, InputBegan = true, InputEnded = true, InputChanged = true,
	Completed = true, MoveToFinished = true, Triggered = true, AttributeChanged = true}

local DEFAULTS = {
	Position = function() return ZERO end, Size = function() return vec(4, 1, 2) end,
	Orientation = function() return ZERO end, Velocity = function() return ZERO end,
	AssemblyLinearVelocity = function() return ZERO end, AssemblyAngularVelocity = function() return ZERO end,
	CFrame = function() return CFrame_new() end, Transparency = function() return 0 end,
	Anchored = function() return false end, CanCollide = function() return true end, Health = function() return 100 end,
	MaxHealth = function() return 100 end, WalkSpeed = function() return 16 end, JumpPower = function() return 50 end,
	Value = function() return 0 end, Enabled = function() return true end, Visible = function() return true end,
	Text = function() return "" end, Mass = function() return 1 end, Gravity = function() return 196.2 end,
	DistributedGameTime = function() return 0 end, UserId = function() return 1 end,
}

local function Instance_make(class, name)
	local u = newproxy(true)
	local m = getmetatable(u)
	for k, v in InstanceMT do m[k] = v end
	D[u] = {props = {ClassName = class, Name = name or class}, children = {}, attrs = {}, signals = {}}
	return u
end

local function setParent(child, parent)
	local d = D[child]
	local old = d.props.Parent
	if old then
		local list = D[old].children
		local i = table.find(list, child)
		if i then table.remove(list, i) end
	end
	d.props.Parent = parent
	if parent then table.insert(D[parent].children, child) end
end

InstanceMT.__index = function(self, k)
	local d = D[self]
	local v = d.props[k]
	if v ~= nil then return v end
	local mtd = Methods[k]
	if mtd then return mtd end
	if EVENTS[k] then
		local sig = d.signals[k]
		if not sig then sig = Signal_new(); d.signals[k] = sig end
		return sig
	end
	for _, c in d.children do
		if D[c].props.Name == k then return c end
	end
	local def = DEFAULTS[k]
	if def then
		v = def()
		d.props[k] = v
		return v
	end
	return nil
end
InstanceMT.__newindex = function(self, k, v)
	if k == "Parent" then setParent(self, v) return end
	local d = D[self]
	d.props[k] = v
	if k == "CFrame" then d.props.Position = CF[v].p elseif k == "Position" and d.props.CFrame then d.props.CFrame = CFrame_new(v) end
end
InstanceMT.__tostring = function(self) return D[self].props.Name end

local ISA = {BasePart = {Part = true, MeshPart = true, UnionOperation = true, WedgePart = true, TrussPart = true, SpawnLocation = true},
	GuiObject = {Frame = true, TextLabel = true, TextButton = true, ImageLabel = true, ImageButton = true, ScrollingFrame = true},
	ValueBase = {IntValue = true, NumberValue = true, StringValue = true, BoolValue = true, ObjectValue = true}}
function Methods.IsA(self, class)
	local c = D[self].props.ClassName
	return c == class or class == "Instance" or (ISA[class] ~= nil and ISA[class][c] == true)
end
function Methods.FindFirstChild(self, name, recursive)
	for _, c in D[self].children do
		if D[c].props.Name == name then return c end
	end
	if recursive then
		for _, c in D[self].children do
			local r = Methods.FindFirstChild(c, name, true)
			if r then return r end
		end
	end
	return nil
end
function Methods.WaitForChild(self, name)
	local c = Methods.FindFirstChild(self, name)
	if not c then c = Instance_make("Folder", name); setParent(c, self) end
	return c
end
function Methods.FindFirstChildOfClass(self, class)
	for _, c in D[self].children do
		if D[c].props.ClassName == class then return c end
	end
	return nil
end
function Methods.FindFirstChildWhichIsA(self, class)
	for _, c in D[self].children do
		if Methods.IsA(c, class) then return c end
	end
	return nil
end
function Methods.FindFirstAncestor(self, name)
	local p = D[self].props.Parent
	while p do
		if D[p].props.Name == name then return p end
		p = D[p].props.Parent
	end
	return nil
end
function Methods.FindFirstAncestorOfClass(self, class)
	local p = D[self].props.Parent
	while p do
		if D[p].props.ClassName == class then return p end
		p = D[p].props.Parent
	end
	return nil
end
function Methods.GetChildren(self) return table.clone(D[self].children) end
function Methods.GetDescendants(self)
	local out = {}
	local function walk(x)
		for _, c in D[x].children do
			table.insert(out, c)
			walk(c)
		end
	end
	walk(self)
	return out
end
function Methods.IsDescendantOf(self, anc)
	local p = D[self].props.Parent
	while p do
		if p == anc then return true end
		p = D[p].props.Parent
	end
	return false
end
function Methods.GetAttribute(self, k) return D[self].attrs[k] end
function Methods.SetAttribute(self, k, v) D[self].attrs[k] = v end
function Methods.GetAttributes(self) return table.clone(D[self].attrs) end
function Methods.GetAttributeChangedSignal() return Signal_new() end
function Methods.GetPropertyChangedSignal() return Signal_new() end
function Methods.Destroy(self) setParent(self, nil) end
function Methods.Remove(self) setParent(self, nil) end
function Methods.ClearAllChildren(self)
	for _, c in table.clone(D[self].children) do setParent(c, nil) end
end
function Methods.Clone(self)
	local d = D[self]
	local c = Instance_make(d.props.ClassName, d.props.Name)
	for k, v in d.props do
		if k ~= "Parent" then D[c].props[k] = v end
	end
	for k, v in d.attrs do D[c].attrs[k] = v end
	for _, ch in d.children do setParent(Methods.Clone(ch), c) end
	return c
end
function Methods.GetFullName(self) return D[self].props.Name end
function Methods.GetPivot(self) return D[self].props.CFrame or CFrame_new() end
function Methods.PivotTo(self, cf) D[self].props.CFrame = cf end
function Methods.SetPrimaryPartCFrame(self, cf) D[self].props.CFrame = cf end
function Methods.GetService(self, name)
	local s = Methods.FindFirstChild(self, name)
	if not s then s = Instance_make(name, name); setParent(s, self) end
	return s
end
function Methods.Raycast() return nil end
function Methods.Blockcast() return nil end
function Methods.Spherecast() return nil end
function Methods.GetPartBoundsInRadius() return {} end
function Methods.GetPartBoundsInBox() return {} end
function Methods.GetPartsInPart() return {} end
function Methods.GetTagged() return {} end
function Methods.HasTag() return false end
function Methods.AddTag() end
function Methods.RemoveTag() end
function Methods.GetPlayers(self) return Methods.GetChildren(self) end
function Methods.FireServer() end
function Methods.FireClient() end
function Methods.FireAllClients() end
function Methods.InvokeServer() return nil end
function Methods.Fire() end
function Methods.Invoke() return nil end
function Methods.Play() end
function Methods.Stop() end
function Methods.Create(self, inst, info, goal) local t = Instance_make("Tween", "Tween"); return t end
function Methods.MoveTo() end
function Methods.TakeDamage(self, n) local d = D[self].props; d.Health = (d.Health or 100) - n end
function Methods.ChangeState() end
function Methods.GetState() return "Running" end
function Methods.LoadAnimation(self) return Instance_make("AnimationTrack", "AnimationTrack") end
function Methods.ApplyImpulse() end
function Methods.SetNetworkOwner() end
function Methods.GetMass() return 1 end
function Methods.AddItem() end
function Methods.JSONEncode() return "{}" end
function Methods.JSONDecode() return {} end
function Methods.GenerateGUID() return "00000000-0000-0000-0000-000000000000" end
function Methods.IsKeyDown() return false end
function Methods.GetMouseLocation() return vec(0, 0, 0) end
function Methods.IsServer() return true end
function Methods.IsClient() return false end
function Methods.IsStudio() return true end

local function Instance_new(class, parent)
	local i = Instance_make(class, class)
	if parent then setParent(i, parent) end
	return i
end

---------------------------------------------------------------- the data model
local game = Instance_make("DataModel", "Game")
local function service(name, class)
	local s = Instance_make(class or name, name)
	setParent(s, game)
	return s
end
local workspace = service("Workspace")
workspace.Gravity = 196.2
workspace.CurrentCamera = Instance_make("Camera", "Camera")
for _, n in {"Players", "ReplicatedStorage", "ServerStorage", "ServerScriptService", "Lighting", "RunService",
	"UserInputService", "TweenService", "HttpService", "CollectionService", "Debris", "SoundService",
	"ContextActionService", "StarterGui", "StarterPlayer", "PhysicsService", "TextService", "Teams"} do
	service(n)
end
local players = Methods.FindFirstChild(game, "Players")
local lp = Instance_make("Player", "Player1")
setParent(lp, players)
D[players].props.LocalPlayer = lp
local char = Instance_make("Model", "Player1")
setParent(char, workspace)
local hrp = Instance_make("Part", "HumanoidRootPart")
setParent(hrp, char)
local hum = Instance_make("Humanoid", "Humanoid")
setParent(hum, char)
D[char].props.PrimaryPart = hrp
D[lp].props.Character = char

---------------------------------------------------------------- Random, SharedTable
local RandomMT = {__type = "Random"}
local RandomState = setmetatable({}, {__mode = "k"})
local RandomMethods = {}
local function Random_step(self)
	local x = (RandomState[self] * 1103515245 + 12345) % 2147483648
	RandomState[self] = x
	return x / 2147483648
end
function RandomMethods.NextNumber(self, lo, hi)
	local u = Random_step(self)
	return if lo then lo + (hi - lo) * u else u
end
function RandomMethods.NextInteger(self, lo, hi) return lo + math.floor(Random_step(self) * (hi - lo + 1)) end
function RandomMethods.NextUnitVector(self) return vector.normalize(vector.create(Random_step(self) - 0.5, Random_step(self) - 0.5, Random_step(self) - 0.5)) end
function RandomMethods.Shuffle(self, t) for i = #t, 2, -1 do local j = RandomMethods.NextInteger(self, 1, i); t[i], t[j] = t[j], t[i] end end
function RandomMethods.Clone(self) local r = setmetatable({}, RandomMT); RandomState[r] = RandomState[self]; return r end
RandomMT.__index = RandomMethods
local function Random_new(seed) local r = setmetatable({}, RandomMT); RandomState[r] = (seed or 0) % 2147483648; return r end
local SharedTableLib = {
	new = function(t) local c = {}; if t then for k, v in t do c[k] = v end end; return c end,
	clone = function(t) return table.clone(t) end,
	cloneAndFreeze = function(t) return table.freeze(table.clone(t)) end,
	isFrozen = function(t) return table.isfrozen(t) end,
	increment = function(t, k, d) local old = t[k] or 0; t[k] = old + d; return old end,
	update = function(t, k, f) t[k] = f(t[k]) end,
	size = function(t) local n = 0; for _ in t do n += 1 end; return n end,
	clear = function(t) table.clear(t) end,
}

---------------------------------------------------------------- globals
_G.game = game
_G.workspace = workspace
_G.Workspace = workspace
_G.script = Instance_make("Script", "Script")
_G.Instance = {new = Instance_new}
_G.CFrame = CFrame
_G.Vector3 = {new = vector.create, zero = ZERO, one = vec(1, 1, 1), xAxis = vec(1, 0, 0), yAxis = vec(0, 1, 0), zAxis = vec(0, 0, 1)}
_G.Color3 = {new = Color3_new, fromRGB = Color3_fromRGB, fromHSV = Color3_new}
_G.UDim2 = {new = UDim2_new, fromScale = function(a, b) return UDim2_new(a, 0, b, 0) end, fromOffset = function(a, b) return UDim2_new(0, a, 0, b) end}
_G.TweenInfo = {new = TweenInfo_new}
_G.RaycastParams = {new = RaycastParams_new}
_G.OverlapParams = {new = OverlapParams_new}
_G.Enum = Enum
_G.Random = {new = Random_new}
_G.SharedTable = SharedTableLib
local clock0 = os.clock()
_G.task = {
	wait = function(t) return t or 0 end,
	spawn = function(f, ...) if type(f) == "function" then f(...) end end,
	defer = function() end,
	delay = function() end,
	cancel = function() end,
}
_G.wait = function(t) return t or 0 end
_G.tick = function() return os.clock() - clock0 end
_G.time = function() return os.clock() - clock0 end
_G.warn = function() end

---------------------------------------------------------------- Vector3 members (installed as the vector type's metatable by lms)
local VMethods = {}
function VMethods.Dot(a, b) return vector.dot(a, b) end
function VMethods.Cross(a, b) return vector.cross(a, b) end
function VMethods.Lerp(a, b, t) return a + (b - a) * t end
function VMethods.FuzzyEq(a, b, eps) return vector.magnitude(a - b) <= (eps or 1e-5) end
function VMethods.Abs(a) return vector.abs(a) end
function VMethods.Floor(a) return vector.floor(a) end
function VMethods.Ceil(a) return vector.ceil(a) end
function VMethods.Max(a, b) return vector.max(a, b) end
function VMethods.Min(a, b) return vector.min(a, b) end
function VMethods.Angle(a, b) return vector.angle(a, b) end
-- What a mocked object holds, for comparing the state two runs leave behind.
_G._LMS_STATE = function(o)
	if CF[o] then return CF[o] end
	local d = D[o]
	if d then return {props = d.props, children = d.children, attrs = d.attrs} end
	return typeof(o)
end
_G._LMS_VECTOR_INDEX = function(v, k)
	if k == "Magnitude" then return vector.magnitude(v) end
	if k == "Unit" then return vector.normalize(v) end
	return VMethods[k]
end