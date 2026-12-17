#===-----------------------------------------------------------------------===#
# test_static.py - every rule of lms static, on code that has the problem and
# on the same code without it
#
#   python test_static.py build/lms
#===-----------------------------------------------------------------------===#

import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

Lms = str(Path(sys.argv[1] if len(sys.argv) > 1 else "build/lms").resolve())

#===-----------------------------------------------------------------------===#
# Pieces of code
#===-----------------------------------------------------------------------===#

Services = """local RunService = game:GetService("RunService")
local Players = game:GetService("Players")
local Elapsed, IsBusy, State = 0, false, nil
local Enemies, Parts, Model, Remote = script.Enemies:GetChildren(), script.Parts:GetChildren(), script.Model, script.Remote
"""


def Frame(Body):
	return Services + "RunService.Heartbeat:Connect(function(Dt)\n\t" + Body.replace("\n", "\n\t") + "\nend)\n"


def Loop(Body):
	return Frame("for I, Enemy in Enemies do\n\t" + Body.replace("\n", "\n\t") + "\nend")


def Joined(Body):
	return Services + "Players.PlayerAdded:Connect(function(Player)\n\t" + Body.replace("\n", "\n\t") + "\nend)\n"


def Store(Body):
	return Services + 'local Saves = game:GetService("DataStoreService"):GetDataStore("Saves")\n' + Body + "\n"


# rule: code that has it, code that does the same without it
Rules = {
	"nested-scan": (
		Loop("for _, Other in Enemies do\n\tif (Other.Position - Enemy.Position).Magnitude < 5 then Enemy.Near = true end\nend"),
		Loop("for _, Other in Grid:Near(Enemy) do\n\tif (Other.Position - Enemy.Position).Magnitude < 5 then Enemy.Near = true end\nend")),
	"search-in-loop": (Loop("if table.find(Parts, Enemy) then Enemy.Hit = true end"), Loop("if Parts[Enemy] then Enemy.Hit = true end")),
	"join-in-loop": (
		"local function Describe(List)\n\tlocal Text = \"\"\n\tfor _, Item in List do Text ..= Item end\n\treturn Text\nend\nreturn Describe",
		"local function Describe(List)\n\tlocal Pieces = {}\n\tfor I, Item in List do Pieces[I] = Item end\n\treturn table.concat(Pieces)\nend\nreturn Describe"),
	"shift-in-loop": (
		Loop("table.insert(Parts, 1, Enemy)"),
		Loop("Parts[I] = Enemy")),
	"copy-to-append": (
		Loop("Parts = {Enemy, table.unpack(Parts)}"),
		Loop("Parts[#Parts + 1] = Enemy")),
	"sort-often": (Frame("table.sort(Enemies, function(A, B) return A.Health < B.Health end)"), Services + "table.sort(Enemies, function(A, B) return A.Health < B.Health end)"),
	"count-by-walking": (Loop("local Count = 0\nfor _ in Enemy.Items do Count += 1 end\nEnemy.Count = Count"), Loop("Enemy.Count = #Enemy.Items")),
	"exponential-recursion": (
		"local function Steps(N) return if N < 2 then 1 else Steps(N - 1) + Steps(N - 2) end\nreturn Steps",
		"local function Sum(Node) return Node and Node.Value + Sum(Node.Left) + Sum(Node.Right) or 0 end\nreturn Sum"),
	"lookup-often": (Loop('Enemy.Speed = Model:FindFirstChild("Humanoid").WalkSpeed'), Services + 'local Humanoid = Model:FindFirstChild("Humanoid")\n'),
	"read-in-loop": (
		Services + 'local Root = script.Parent :: BasePart\nRunService.Heartbeat:Connect(function()\n\tfor _, Enemy in Enemies do\n\t\tfor _, Item in Enemy.Items do Item.Goal = Root.Position end\n\tend\nend)',
		Services + 'local Root = script.Parent :: BasePart\nRunService.Heartbeat:Connect(function()\n\tlocal Goal = Root.Position\n\tfor _, Enemy in Enemies do\n\t\tfor _, Item in Enemy.Items do Item.Goal = Goal end\n\tend\nend)'),
	"list-often": (Frame("for _, Part in workspace:GetDescendants() do Part.Seen = true end"), Services + "for _, Part in workspace:GetDescendants() do Part.Seen = true end"),
	"spatial-query-in-loop": (Loop("Enemy.Floor = workspace:Raycast(Enemy.Position, Down)"), Services + "Enemies[1].Floor = workspace:Raycast(Enemies[1].Position, Down)"),
	"part-by-part": (Loop("Parts[I].CFrame = Enemy.Goal"), Loop("Goals[I] = Enemy.Goal") + "workspace:BulkMoveTo(Parts, Goals)"),
	"joint-offset": (Frame("Model.Neck.C0 = Look"), Frame("Model.Neck.Transform = Look")),
	"same-write": (
		Frame('Model.Label.Text = "Coins: " .. Coins'),
		Frame('if Coins ~= Last then\n\tLast = Coins\n\tModel.Label.Text = "Coins: " .. Coins\nend')),
	"particle-rewrite": (Frame("Model.Emitter.Size = NumberSequence.new(Dt)"), Services + "Model.Emitter.Size = NumberSequence.new(1)"),
	"instance-often": (Frame('local Spark = Instance.new("Part")\nSpark.Parent = workspace'), Services + 'local Spark = Instance.new("Part")\nSpark.Parent = workspace'),
	"effects-in-loop": (
		Services + 'Remote.OnClientEvent:Connect(function(List)\n\tfor _, Item in List do\n\t\tlocal Row = Instance.new("Frame")\n\t\tRow.Parent = Model\n\tend\nend)',
		Services + 'Remote.OnClientEvent:Connect(function(List)\n\tfor I, Item in List do Rows[I].Visible = true end\nend)'),
	"parent-first": (
		Services + 'Remote.OnClientEvent:Connect(function(List)\n\tfor _, Item in List do Instance.new("Part", workspace).Name = Item end\nend)',
		Services + 'Remote.OnClientEvent:Connect(function(List)\n\tfor _, Item in List do Instance.new("Part").Name = Item end\nend)'),
	"loose-parts": (
		'for I = 1, Count do\n\tlocal Tile = Instance.new("Part")\n\tTile.Parent = workspace\nend',
		'for I = 1, Count do\n\tlocal Tile = Instance.new("Part")\n\tTile.Anchored = true\n\tTile.Parent = workspace\nend'),
	"precise-collision": (
		"script.Parent.CollisionFidelity = Enum.CollisionFidelity.PreciseConvexDecomposition",
		"script.Parent.CollisionFidelity = Enum.CollisionFidelity.Box"),
	"tween-often": (
		Frame('game:GetService("TweenService"):Create(Model, Info, {Size = Goal}):Play()'),
		Services + 'game:GetService("TweenService"):Create(Model, Info, {Size = Goal}):Play()'),
	"track-reloaded": (
		Services + "Remote.OnClientEvent:Connect(function() Model.Animator:LoadAnimation(Swing):Play() end)",
		Services + "local Track = Model.Animator:LoadAnimation(Swing)\nRemote.OnClientEvent:Connect(function() Track:Play() end)"),
	"owner-often": (Frame("Model.Root:SetNetworkOwner(Owner)"), Services + "Model.Root:SetNetworkOwner(Owner)"),
	"handler-per-object": (
		Services + "for _, Enemy in Enemies do\n\tRunService.Heartbeat:Connect(function(Dt) Enemy.Age += Dt end)\nend",
		Loop("Enemy.Age += Dt")),
	"yield-in-frame": (
		Frame("task.wait(1)\nStep()"),
		Frame("if IsBusy then return end\nIsBusy = true\ntask.wait(1)\nIsBusy = false")),
	"print-often": (Frame("print(Dt)"), Frame("Elapsed += Dt\nif Elapsed < 1 then return end\nElapsed = 0\nprint(Dt)")),
	"json-often": (Frame("State = HttpService:JSONEncode(Enemies)"), Services + "State = HttpService:JSONEncode(Enemies)"),
	"settings-in-loop": (
		Loop("local Params = RaycastParams.new()\nEnemy.Floor = Cast(Enemy, Params)"),
		Services + "local Params = RaycastParams.new()\n"),
	"closure-in-loop": (
		Loop("for _, Item in Enemy.Items do\n\tItem:Map(function(Value) return Value * Dt end)\nend"),
		Loop("for _, Item in Enemy.Items do\n\tItem:Scale(Dt)\nend")),
	"table-in-loop": (
		Loop("for _, Item in Enemy.Items do\n\tlocal Pair = {Item.A, Item.B}\n\tItem.Sum = Pair[1] + Pair[2]\nend"),
		Loop("for _, Item in Enemy.Items do\n\tlocal A, B = Item.A, Item.B\n\tItem.Sum = A + B\nend")),
	"text-key": (
		Loop('for _, Item in Enemy.Items do\n\tItem.Cell = Cells[Item.X .. "," .. Item.Y]\nend'),
		Loop("for _, Item in Enemy.Items do\n\tItem.Cell = Cells[Item.X * 4096 + Item.Y]\nend")),
	"remote-often": (Frame("Remote:FireAllClients(Enemies)"), Frame("Elapsed += Dt\nif Elapsed < 0.1 then return end\nElapsed = 0\nRemote:FireAllClients(Enemies)")),
	"remote-in-loop": (
		Services + "for _, Player in Players:GetPlayers() do Remote:FireClient(Player, Enemies) end",
		Services + "for _, Player in Players:GetPlayers() do Remote:FireClient(Player, Coins[Player]) end"),
	"replicate-often": (Frame('Model:SetAttribute("Time", Dt)'), Services + 'Model:SetAttribute("Time", 0)'),
	"invoke-client": (Services + "local Answer = Remote:InvokeClient(Owner)", Services + "Remote:FireClient(Owner)"),
	"client-key": (
		Services + "local Seen = {}\nRemote.OnServerEvent:Connect(function(Player, Name) Seen[Name] = true end)",
		Services + "local Seen = {}\nRemote.OnServerEvent:Connect(function(Player, Name)\n\tif not Valid[Name] then return end\n\tSeen[Name] = true\nend)"),
	"request-in-loop": (
		Services + "for _, Id in Ids do Names[Id] = Players:GetNameFromUserIdAsync(Id) end",
		Services + "local Names = UserService:GetUserInfosByUserIdsAsync(Ids)"),
	"leaked-connection": (
		Joined("RunService.Heartbeat:Connect(function() Player.Age += 1 end)"),
		Joined("local Connection = RunService.Heartbeat:Connect(function() Player.Age += 1 end)\nPlayer.Destroying:Once(function() Connection:Disconnect() end)")),
	"endless-thread": (Joined("while true do\n\ttask.wait(1)\n\tCoins[Player] += 1\nend"), Joined("while Player.Parent do\n\ttask.wait(1)\n\tCoins[Player] += 1\nend")),
	"uncleared-entry": (
		Services + "local Coins = {}\nPlayers.PlayerAdded:Connect(function(Player) Coins[Player] = 0 end)",
		Services + "local Coins = {}\nPlayers.PlayerAdded:Connect(function(Player) Coins[Player] = 0 end)\nPlayers.PlayerRemoving:Connect(function(Player) Coins[Player] = nil end)"),
	"growing-list": (
		Services + "local Log = {}\nRemote.OnServerEvent:Connect(function(Player, Text) table.insert(Log, Text) end)",
		Services + "local Log = {}\nRemote.OnServerEvent:Connect(function(Player, Text)\n\ttable.insert(Log, Text)\n\tif #Log > 50 then table.remove(Log, 1) end\nend)"),
	"bind-without-unbind": (
		Services + 'Remote.OnClientEvent:Connect(function() RunService:BindToRenderStep("Shake", 200, Shake) end)',
		Services + 'Remote.OnClientEvent:Connect(function()\n\tRunService:UnbindFromRenderStep("Shake")\n\tRunService:BindToRenderStep("Shake", 200, Shake)\nend)'),
	"no-finalizer": ("return setmetatable({}, {__gc = function() end})", "return setmetatable({}, {__index = function() end})"),
	"deprecated": (
		'local Mover = Instance.new("BodyVelocity")\nwait(1)\nscript.Parent:SetPrimaryPartCFrame(Goal)',
		'local Mover = Instance.new("LinearVelocity")\ntask.wait(1)\nscript.Parent:PivotTo(Goal)'),
	"remove-while-walking": (
		"for I, Enemy in Enemies do\n\tif Enemy.Dead then table.remove(Enemies, I) end\nend",
		"for I = #Enemies, 1, -1 do\n\tif Enemies[I].Dead then table.remove(Enemies, I) end\nend"),
	"insert-while-walking": (
		"for _, Enemy in Enemies do\n\tif Enemy.Splits then table.insert(Enemies, Enemy.Child) end\nend",
		"for _, Enemy in Enemies do\n\tif Enemy.Splits then table.insert(Children, Enemy.Child) end\nend"),
	"filter-copy": (
		"local Params = RaycastParams.new()\ntable.insert(Params.FilterDescendantsInstances, script)",
		"local Params = RaycastParams.new()\nParams:AddToFilter(script)"),
	"unprotected-request": (Store('local Data = Saves:GetAsync("Key")'), Store('local Ok, Data = pcall(function() return Saves:GetAsync("Key") end)')),
	"get-then-set": (
		Store("local function Add(Key, Amount)\n\tlocal Old = Saves:GetAsync(Key)\n\tSaves:SetAsync(Key, Old + Amount)\nend"),
		Store("local function Add(Key, Amount) Saves:IncrementAsync(Key, Amount) end")),
	"update-yields": (
		Store("Saves:UpdateAsync(Key, function(Old)\n\ttask.wait(1)\n\treturn Old\nend)"),
		Store("task.wait(1)\nSaves:UpdateAsync(Key, function(Old) return Old end)")),
	"name-as-key": (Store("local function Save(Player) Saves:SetAsync(Player.Name, 1) end"), Store("local function Save(Player) Saves:SetAsync(Player.UserId, 1) end")),
	"save-without-close": (
		Store("Players.PlayerRemoving:Connect(function(Player) Saves:SetAsync(Player.UserId, 1) end)"),
		Store("Players.PlayerRemoving:Connect(function(Player) Saves:SetAsync(Player.UserId, 1) end)\ngame:BindToClose(SaveAll)")),
	"discarded-result": ("local Goal = script.Parent.CFrame\nGoal:Lerp(Other, 0.5)", "local Goal = script.Parent.CFrame\nGoal = Goal:Lerp(Other, 0.5)"),
	"endless-loop": ("local Count = 0\nwhile true do Count += 1 end", "local Count = 0\nwhile true do\n\tCount += 1\n\tif Count > 5 then break end\nend"),
	"environment-access": ("local Env = getfenv()", "local Caller = debug.info(2, \"s\")"),
	"builtin-overwritten": ("math = require(script.Math)", "local Math = require(script.Math)"),
	"global-variable": ("local function Reset() Total = 0 end\nreturn Reset", "local Total\nlocal function Reset() Total = 0 end\nreturn Reset"),
}

# Code that looks like a problem and is not: nothing at the default level.
Quiet = {
	"a search in the cells around each item": Loop("local Cell = math.floor(Enemy.X / 8)\nfor Offset = -1, 1 do\n\tfor _, Other in Grid[Cell + Offset] or {} do\n\t\tif (Other.Position - Enemy.Position).Magnitude < 5 then Enemy.Near = true end\n\tend\nend"),
	"a handler that checks a flag before connecting": Services + "local IsReady = false\nRemote.OnClientEvent:Connect(function()\n\tif IsReady then return end\n\tIsReady = true\n\tPlayers.PlayerAdded:Connect(Greet)\nend)",
	"a connection to an object made there": Services + 'Remote.OnClientEvent:Connect(function()\n\tlocal Button = Instance.new("TextButton")\n\tButton.Activated:Connect(Close)\nend)',
	"a tween kept in an outer variable": Services + "local Tween\nRemote.OnClientEvent:Connect(function()\n\tTween = TweenService:Create(Model, Info, Goal)\n\tTween.Completed:Connect(Close)\nend)",
	"a table passed to a cleaner": Services + "local Log = {}\nRemote.OnServerEvent:Connect(function(Player, Text) table.insert(Log, Text) end)\nCleaner:Watch(Log)",
	"a loop with a short written list": Frame('for _, Name in {"Head", "Torso"} do Model:FindFirstChild(Name).Seen = true end'),
	"a method of the script's own class": "local Class = {}\nfunction Class:GetChildren() return self.List end\n" + Frame("for _, Item in Tree:GetChildren() do Item.Age += Dt end"),
	"a wait in a loop of its own": Services + "while true do\n\tStep(task.wait())\nend",
	"a loop that shares the frame": Services + "for I, Enemy in Enemies do\n\tEnemy.Ready = true\n\tif I % 100 == 0 then task.wait() end\nend",
	"a crash on purpose": "if Cheater then\n\twhile true do end\nend",
	"a removal followed by break": "for I, Enemy in Enemies do\n\tif Enemy == Target then\n\t\ttable.remove(Enemies, I)\n\t\tbreak\n\tend\nend",
}

#===-----------------------------------------------------------------------===#
# Running
#===-----------------------------------------------------------------------===#

def Run(*Arguments, Code=0):
	Result = subprocess.run([Lms, "static", *map(str, Arguments)], capture_output=True, encoding="utf-8")
	assert Result.returncode == Code, f"{Arguments}: {Result.returncode}\n{Result.stdout}{Result.stderr}"
	return Result.stdout


def Check(Folder, Code, *Options):
	File = Path(Folder) / "Code.luau"
	File.write_text(Code, encoding="utf-8")
	Answer = json.loads(Run(File, "--json", *Options))
	assert not Answer["unread"], f"{Answer['unread']}\n{Code}"
	return Answer


def Names(Answer):
	return {Finding["rule"] for Finding in Answer["findings"]}


def CheckRules(Folder):
	Known = set(re.findall(r"^  ([a-z-]+)$", Run("rules"), re.M))
	assert Known == set(Rules), f"without a test: {Known - set(Rules)}; unknown: {set(Rules) - Known}"
	for Rule, (Bad, Good) in Rules.items():
		Found, Left = Names(Check(Folder, Bad, "--level", "info")), Names(Check(Folder, Good, "--level", "info"))
		assert Rule in Found, f"{Rule} not found, only {Found}\n{Bad}"
		assert Rule not in Left, f"{Rule} found in the code without it\n{Good}"
	for Name, Code in Quiet.items():
		Answer = Check(Folder, Code)
		assert not Answer["findings"], f"{Name}: {[(F['rule'], F['line'], F['message']) for F in Answer['findings']]}\n{Code}"


def CheckCosts(Folder):
	Code = Loop('Enemy.Root = Enemy.Model:FindFirstChild("Root")')
	Few, Many = (Check(Folder, Code, "--level", "info", "--items", Items)["findings"][0] for Items in (10, 1000))
	assert Few["severity"] == "info" and Many["severity"] == "warning", (Few, Many)
	assert abs(Many["ns_each_run"] / Few["ns_each_run"] - 100) < 0.01, (Few, Many)
	assert "Heartbeat at line 5" in Many["path"] and Many["loops"] == 1, Many


def CheckProject(Folder):
	Root = Path(Folder) / "Game"
	(Root / "Packages").mkdir(parents=True)
	(Root / "Main.server.luau").write_text(Services + "local Combat = require(script.Parent.Combat)\nRunService.Heartbeat:Connect(function()\n\tfor _, Enemy in Enemies do Combat.Step(Enemy) end\nend)\n", encoding="utf-8")
	(Root / "Combat.luau").write_text("local Combat = {}\nfunction Combat.Step(Enemy)\n\tlocal Root = Enemy:FindFirstChild(\"Root\")\n\twarn(Root)\nend\nreturn Combat\n", encoding="utf-8")
	(Root / "Broken.luau").write_text("local = 1\n", encoding="utf-8")
	(Root / "Combat.spec.luau").write_text("getfenv()\n", encoding="utf-8")
	(Root / "Packages" / "Other.luau").write_text("getfenv()\n", encoding="utf-8")

	Answer = json.loads(Run(Root, "--json"))
	assert Answer["files"] == 3 and len(Answer["unread"]) == 1, Answer
	Found = {(Finding["file"], Finding["rule"]): Finding for Finding in Answer["findings"]}
	assert ("Combat.luau", "lookup-often") in Found and ("Combat.luau", "print-often") in Found, Found.keys()
	assert Found["Combat.luau", "print-often"]["path"].endswith("> Combat.Step"), Found
	assert any(Function["name"] == "Combat.Step" for Function in Answer["hot"]), Answer["hot"]


def CheckOptions(Folder):
	Print = Frame("print(Dt)")
	assert Names(Check(Folder, Print)) == {"print-often"}
	assert not Names(Check(Folder, Print, "--skip", "print-often"))
	assert not Names(Check(Folder, Print, "--only", "memory,network"))
	assert not Names(Check(Folder, Print, "--level", "error"))
	for Comment in ("print(Dt) -- lms-ignore: print-often", "-- lms-ignore\nprint(Dt)", "-- lms-ignore-file: print-often\nprint(Dt)"):
		Answer = Check(Folder, Frame(Comment))
		assert not Answer["findings"] and Answer["ignored"] == 1, Answer
	assert Names(Check(Folder, Frame("print(Dt) -- lms-ignore: sort-often"))) == {"print-often"}

	File = Path(Folder) / "Code.luau"
	File.write_text(Print, encoding="utf-8")
	assert "warning [print-often]" in Run(File, "--fail-on", "warning", Code=1)
	Run(File, "--fail-on", "error")
	Run(File, "--only", "nothing", Code=1)
	Run("missing.luau", Code=1)


if __name__ == "__main__":
	with tempfile.TemporaryDirectory() as Folder:
		for Test in (CheckRules, CheckCosts, CheckProject, CheckOptions):
			Test(Folder)
	print(f"ok: {len(Rules)} rules, {len(Quiet)} cases that must stay quiet, costs, projects and options")
