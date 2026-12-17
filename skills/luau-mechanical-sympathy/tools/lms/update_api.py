#===-----------------------------------------------------------------------===#
# update_api.py - data/api.json, the part of Roblox's API that lms static uses
#
#   python update_api.py                 download the current API dump
#   python update_api.py --file DUMP     use a dump already on disk
#===-----------------------------------------------------------------------===#

import json
import sys
import urllib.request
from pathlib import Path

#===-----------------------------------------------------------------------===#
# Constants
#===-----------------------------------------------------------------------===#

Source = "https://raw.githubusercontent.com/MaximumADHD/Roblox-Client-Tracker/roblox/"
Output = Path(__file__).resolve().parent / "data" / "api.json"
ListTypes = {"Array", "Instances", "Dictionary", "Map"}

Replacements = {
	"BasePart.Velocity": "AssemblyLinearVelocity",
	"BasePart.RotVelocity": "AssemblyAngularVelocity",
	"BasePart.BreakJoints": "Destroy on the joints",
	"BasePart.CollisionGroupId": "CollisionGroup",
	"BasePart.GetRootPart": "AssemblyRootPart",
	"BasePart.Elasticity": "CustomPhysicalProperties",
	"BasePart.SpecificGravity": "CustomPhysicalProperties",
	"BasePart.brickColor": "BrickColor",
	"Camera.CoordinateFrame": "CFrame",
	"Camera.Interpolate": "TweenService:Create",
	"CollectionService.GetCollection": "GetTagged",
	"DataModel.GetMessage": "nothing",
	"GuiObject.TweenPosition": "TweenService:Create",
	"GuiObject.TweenSize": "TweenService:Create",
	"GuiObject.TweenSizeAndPosition": "TweenService:Create",
	"GuiObject.Draggable": "UIDragDetector",
	"Humanoid.LoadAnimation": "Animator:LoadAnimation",
	"Humanoid.ApplyDescription": "ApplyDescriptionAsync",
	"AnimationController.LoadAnimation": "Animator:LoadAnimation",
	"Instance.Remove": "Destroy",
	"Instance.children": "GetChildren",
	"Model.BreakJoints": "Destroy on the joints",
	"Model.GetModelCFrame": "GetPivot",
	"Model.GetModelSize": "GetExtentsSize",
	"Model.GetPrimaryPartCFrame": "GetPivot",
	"Model.SetPrimaryPartCFrame": "PivotTo",
	"Mouse.KeyDown": "UserInputService.InputBegan",
	"Mouse.KeyUp": "UserInputService.InputEnded",
	"PhysicsService.CreateCollisionGroup": "RegisterCollisionGroup",
	"PhysicsService.GetCollisionGroups": "GetRegisteredCollisionGroups",
	"PhysicsService.RemoveCollisionGroup": "UnregisterCollisionGroup",
	"PhysicsService.SetPartCollisionGroup": "BasePart.CollisionGroup",
	"Players.NumPlayers": "#Players:GetPlayers()",
	"Players.players": "GetPlayers",
	"Sound.MinDistance": "RollOffMinDistance",
	"WorldRoot.FindPartOnRay": "Raycast",
	"WorldRoot.FindPartOnRayWithIgnoreList": "Raycast",
	"WorldRoot.FindPartOnRayWithWhitelist": "Raycast",
	"WorldRoot.FindPartsInRegion3": "GetPartBoundsInBox",
	"WorldRoot.FindPartsInRegion3WithIgnoreList": "GetPartBoundsInBox",
	"WorldRoot.FindPartsInRegion3WithWhiteList": "GetPartBoundsInBox",
	"WorldRoot.IsRegion3Empty": "GetPartBoundsInBox",
	"WorldRoot.IsRegion3EmptyWithIgnoreList": "GetPartBoundsInBox",
	"BodyAngularVelocity": "AngularVelocity",
	"BodyForce": "VectorForce",
	"BodyGyro": "AlignOrientation",
	"BodyPosition": "AlignPosition",
	"BodyThrust": "VectorForce",
	"BodyVelocity": "LinearVelocity",
	"RocketPropulsion": "AlignPosition and AlignOrientation",
	"CylinderMesh": "a Part with Shape = Cylinder",
	"HopperBin": "Tool",
	"Hint": "a TextLabel",
	"Message": "a TextLabel",
}

# Names that only mean the engine, so they count even when the receiver's class is unknown.
Distinct = {
	"BreakJoints", "MakeJoints", "CollisionGroupContainsPart", "CreateCollisionGroup", "FilterStringForPlayerAsync", "FindPartOnRay",
	"FindPartOnRayWithIgnoreList", "FindPartOnRayWithWhitelist", "FindPartsInRegion3", "FindPartsInRegion3WithIgnoreList", "FindPartsInRegion3WithWhiteList",
	"GetCollisionGroupId", "GetCollisionGroupName", "GetCollisionGroups", "GetModelCFrame", "GetModelSize", "GetPrimaryPartCFrame", "GetProductInfo",
	"GetRankInGroup", "GetRoleInGroup", "IsFriendsWith", "IsInGroup", "IsRegion3Empty", "IsRegion3EmptyWithIgnoreList", "LoadCharacter", "PlayerHasPass",
	"PlayerOwnsAsset", "RemoveCollisionGroup", "RotVelocity", "SetPartCollisionGroup", "SetPrimaryPartCFrame", "TweenPosition", "TweenSize",
	"TweenSizeAndPosition", "UserHasBadge", "findFirstChild", "getChildren", "isDescendantOf",
}

#===-----------------------------------------------------------------------===#
# Reading the dump
#===-----------------------------------------------------------------------===#

def Download(Name):
	with urllib.request.urlopen(Source + Name, timeout=120) as Answer:
		return Answer.read().decode("utf-8")


def Tags(Thing):
	return {Tag for Tag in Thing.get("Tags", []) if isinstance(Tag, str)}


def Replacement(Class, Name, Members):
	Known = Replacements.get(f"{Class}.{Name}")
	if Known:
		return "" if Known == "nothing" else Known
	for Candidate in (Name + "Async", Name[0].upper() + Name[1:]):
		if Candidate != Name and Candidate in Members and "Deprecated" not in Tags(Members[Candidate]):
			return Candidate
	return ""


def Digest(Dump, Version):
	Classes, Deprecated, OldClasses = {}, {}, {}
	Yields, Waits, Lists, Methods = set(), set(), set(), set()
	for Class in Dump["Classes"]:
		Name, Members = Class["Name"], {Member["Name"]: Member for Member in Class["Members"]}
		Classes[Name] = Class["Superclass"]
		if "Deprecated" in Tags(Class):
			OldClasses[Name] = Replacements.get(Name, "")
		for Member in Class["Members"]:
			MemberName, MemberTags = Member["Name"], Tags(Member)
			if "Deprecated" in MemberTags and "NotScriptable" not in MemberTags:
				Deprecated[f"{Name}.{MemberName}"] = Replacement(Name, MemberName, Members)
			if Member["MemberType"] != "Function":
				continue
			Methods.add(MemberName)
			(Yields if MemberTags & {"Yields", "CanYield"} else Waits).add(MemberName)
			Returned = Member["ReturnType"]
			if isinstance(Returned, dict) and Returned["Name"] in ListTypes and "Yields" not in MemberTags:
				Lists.add(MemberName)
	return {
		"source": Source + "API-Dump.json",
		"version": Version,
		"classes": Classes,
		"deprecated_classes": OldClasses,
		"deprecated_members": Deprecated,
		"distinct": sorted(Distinct),
		"yields": sorted(Yields - Waits),
		"lists": sorted(Lists),
		"methods": sorted(Methods),
	}

#===-----------------------------------------------------------------------===#
# Main
#===-----------------------------------------------------------------------===#

def Main():
	if "--file" in sys.argv:
		Path_ = Path(sys.argv[sys.argv.index("--file") + 1])
		Dump, Version = json.loads(Path_.read_text(encoding="utf-8")), "unknown"
	else:
		Dump, Version = json.loads(Download("API-Dump.json")), Download("version.txt").strip()
	Data = Digest(Dump, Version)
	Unknown = [Key for Key in Replacements if Key not in Data["deprecated_members"] and Key not in Data["deprecated_classes"]]
	Lines = [f"\t{json.dumps(Key)}: {json.dumps(Value, separators=(',', ':'))}" for Key, Value in Data.items()]
	Output.write_text("{\n" + ",\n".join(Lines) + "\n}\n", encoding="utf-8", newline="\n")
	print(f"{Output.name}: Roblox {Data['version']}, {len(Data['classes'])} classes, {len(Data['deprecated_members'])} deprecated members, {len(Data['yields'])} methods that yield")
	if Unknown:
		print("replacements that match nothing:", ", ".join(Unknown))


if __name__ == "__main__":
	Main()
