//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Static.h"

#include "RobloxApi.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cmath>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

using namespace Luau;

namespace lms {
	namespace {
		using Names = std::set<std::string>;

		constexpr double HotNs = 16.7e3;
		constexpr double CallNs = 100e3;
		constexpr double HitchNs = 500e3;
		constexpr double WalkNs = 2.0;
		constexpr double SortNs = 60.0;
		constexpr double PairNs = 30.0;

		const Names Searches = {"FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA", "FindFirstAncestor", "FindFirstAncestorOfClass", "FindFirstAncestorWhichIsA", "FindFirstDescendant",
			"WaitForChild", "GetService", "GetAttribute"};
		const Names SpatialQueries = {"Raycast", "Blockcast", "Spherecast", "Shapecast", "GetPartBoundsInBox", "GetPartBoundsInRadius", "GetPartsInPart", "GetTouchingParts", "FindPartOnRay",
			"FindPartOnRayWithIgnoreList", "FindPartOnRayWithWhitelist", "FindPartsInRegion3", "FindPartsInRegion3WithIgnoreList", "FindPartsInRegion3WithWhiteList"};
		const Names RemoteSends = {"FireServer", "FireClient", "FireAllClients"};
		const Names StoreCalls = {"GetAsync", "SetAsync", "UpdateAsync", "IncrementAsync", "RemoveAsync", "GetSortedAsync", "ListKeysAsync", "RequestAsync", "PostAsync"};
		const Names Redrawn = {"Text", "Parent", "Anchored", "CanCollide", "CanTouch", "CanQuery", "Material", "BrickColor", "BackgroundColor3", "TextColor3", "ImageColor3", "BackgroundTransparency",
			"TextTransparency", "ImageTransparency", "ZIndex", "LayoutOrder"};
		const Names EffectClasses = {"GuiBase2d", "UIComponent", "ParticleEmitter", "Sound", "Beam", "Trail", "Light", "Highlight", "Fire", "Smoke", "Sparkles", "Explosion"};
		const Names OldScheduler = {"wait", "spawn", "delay"};
		const Names Settings = {"RaycastParams.new", "OverlapParams.new", "TweenInfo.new", "Random.new"};
		const Names PureMethods = {"Lerp", "Inverse", "ToObjectSpace", "ToWorldSpace", "PointToObjectSpace", "PointToWorldSpace", "Dot", "Cross", "GetChildren", "GetDescendants", "FindFirstChild",
			"GetAttribute", "IsA"};
		const Names Clearers = {"table.remove", "table.clear", "table.move"};
		const Names Readers = {"table.insert", "table.find", "table.concat", "table.sort", "table.unpack", "table.clone", "table.maxn", "pairs", "ipairs", "next", "unpack", "rawget", "rawlen", "print"};
		const Names Builtins = {"pairs", "ipairs", "next", "print", "type", "typeof", "tostring", "tonumber", "select", "unpack", "pcall", "assert", "error", "setmetatable", "require", "game",
			"workspace", "script"};

		bool StartsWith(const std::string &Text, std::string_view Prefix) { return Text.compare(0, Prefix.size(), Prefix) == 0; }

		bool EndsWith(const std::string &Text, std::string_view Suffix) {
			return Text.size() >= Suffix.size() && Text.compare(Text.size() - Suffix.size(), Suffix.size(), Suffix) == 0;
		}

		std::string Shown(std::string Text) {
			Text = Text.substr(0, Text.find_first_of("\r\n"));
			return "`" + (Text.size() > 60 ? Text.substr(0, 57) + "..." : Text) + "`";
		}

		std::string Instead(const std::string &Better) { return Better.empty() ? "" : ": use " + Better; }

		class Inspector {
		public:
			Inspector(const Project &P, const Model &M, int File, double Items)
				: P(P), M(M), S(*P.GetModules()[size_t(File)].Code), Api(RobloxApi::Get()), File(File), Items(Items) {}

			std::vector<Finding> Run() {
				for (int I = 0; I < S.size(); ++I) {
					if (S.as<AstExprCall>(I)) OnCall(I);
					if (IsLoop(S, I)) OnLoop(I);
					if (S.isTarget(I)) OnWrite(I);
					if (S.as<AstExprFunction>(I)) OnFunction(I);
					if (S.as<AstExprTable>(I)) OnTable(I);
					if (S.as<AstExprGlobal>(I)) OnGlobal(I);
					if (S.as<AstExprIndexName>(I)) OnRead(I);
					if (S.as<AstExprIndexExpr>(I)) OnLookup(I);
				}
				return std::move(Out);
			}

		private:
			const Project &P;
			const Model &M;
			const Syntax &S;
			const RobloxApi &Api;
			int File;
			double Items;
			std::vector<Finding> Out;
			Names Once;

			//===------------------------------------------------------------------===//
			// Reporting
			//===------------------------------------------------------------------===//

			void Report(int I, const char *Rule, Severity Level, const Heat &Place, std::string Message, double Nanoseconds = 0.0) {
				Finding F;
				F.Rule = FindStaticRule(Rule);
				F.Level = Level;
				F.File = File;
				F.Line = int(S.node(I)->location.begin.line) + 1;
				F.Column = int(S.node(I)->location.begin.column) + 1;
				F.Message = std::move(Message);
				F.Place = Place;
				F.Nanoseconds = Nanoseconds;
				Out.push_back(std::move(F));
			}

			Severity ByCost(int I, const Heat &Place, double Nanoseconds) const {
				if (Place.From == Trigger::Load || P.FunctionOf(File, I).Base.IsConditional) return Severity::Info;
				double Limit = Place.IsHot() ? HotNs : Place.From == Trigger::Unknown ? CallNs : HitchNs;
				return Nanoseconds * Place.Turns >= Limit ? Severity::Warning : Severity::Info;
			}

			void Price(int I, const char *Rule, const Heat &Place, std::string Message, double Nanoseconds) {
				Report(I, Rule, ByCost(I, Place, Nanoseconds), Place, std::move(Message), Nanoseconds);
			}

			double Engine(const CostTable &Table, const std::string &Name) const { return Table.get(Name) * M.unitNs * M.scale[size_t(Category::RobloxApi)]; }
			double Allocation(const char *Op, double Bytes) const { return (M.op(Op, Op).latency + Bytes * M.allocPerByteNs) * M.unitNs; }

			//===------------------------------------------------------------------===//
			// Questions about the code
			//===------------------------------------------------------------------===//

			std::string Text(AstNode *N) const { return Shown(S.text(N)); }
			std::string Line(int I) const { return std::to_string(S.node(I)->location.begin.line + 1); }
			std::string Inside(int Loop) const { return "the loop at line " + Line(Loop); }
			bool Mentions(const std::string &Word) const { return S.source().find(Word) != std::string::npos; }
			AstExpr *ReceiverOf(AstExprCall *C) const { return C->func->as<AstExprIndexName>()->expr; }
			const FunctionInfo &InfoOf(int Function) const { return P.GetFunctions()[size_t(P.GetModules()[size_t(File)].FunctionAt.at(Function))]; }

			bool DependsOn(AstExpr *E, int Outer) const {
				int Root = S.indexOf(E);
				for (int I = Root; I < S.last(Root); ++I) {
					if (auto *L = S.as<AstExprLocal>(I)) {
						const Binding &B = S.binding(L->local);
						if (L->local->name == "self") continue;
						if (S.effects(Outer).locals.count(L->local)) return true;
						if (S.contains(Outer, B.declaration) && (B.declaration == Outer || !B.initial || B.isCounter || DependsOn(B.initial, Outer))) return true;
					} else if (auto *C = S.as<AstExprCall>(I)) {
						if (engineRead(C).empty() && MethodOf(C) != "WaitForChild" && S.canonical(C).empty()) return true;
					}
				}
				return false;
			}

			bool IsPlayer(AstExpr *E) const {
				E = withoutParentheses(E);
				if (P.ClassOf(File, E) == "Player") return true;
				if (auto *L = E->as<AstExprLocal>()) {
					std::string Name = L->local->name.value;
					return Name == "player" || Name == "Player" || Name == "plr" || Name == "Plr";
				}
				auto *Index = E->as<AstExprIndexName>();
				return Index && (Index->index == "UserId" || Index->index == "Name") && IsPlayer(Index->expr);
			}

			bool Escapes(int Loop) const {
				for (int I = Loop; I < S.last(Loop); ++I) {
					bool IsExit = S.as<AstStatBreak>(I) || S.as<AstStatReturn>(I);
					if (auto *C = S.as<AstExprCall>(I)) IsExit = S.calledBuiltin(C) == "error" || S.calledBuiltin(C) == "coroutine.yield";
					if (IsExit && S.functionOf(I) == S.functionOf(Loop)) return true;
				}
				return false;
			}

			bool ExitsAfter(int I) const {
				int Statement = S.statementOf(I);
				auto *Block = S.as<AstStatBlock>(S.blockOf(Statement));
				if (!Block || !Block->body.size) return false;
				AstStat *Last = Block->body.data[Block->body.size - 1];
				return (Last->is<AstStatBreak>() || Last->is<AstStatReturn>()) && S.indexOf(Last) >= Statement;
			}

			bool IsProtected(int I) const {
				for (int F = S.functionOf(I); F >= 0; F = S.functionOf(F)) {
					auto *C = S.as<AstExprCall>(S.parent(F));
					if (C && (S.calledBuiltin(C) == "pcall" || S.calledBuiltin(C) == "xpcall")) return true;
					if (Mentions("pcall(" + InfoOf(F).Name)) return true;
				}
				return Mentions("Promise") || Mentions("retry") || Mentions("Retry");
			}

			double LengthOf(AstExpr *Array) const {
				auto *L = withoutParentheses(Array)->as<AstExprLocal>();
				AstExpr *Initial = L ? S.binding(L->local).initial : nullptr;
				auto *Table = Initial ? Initial->as<AstExprTable>() : nullptr;
				return Table && Table->items.size ? double(Table->items.size) : Items;
			}

			std::string WalkedBy(int Loop) const {
				AstExpr *E = nullptr;
				if (auto *L = S.as<AstStatFor>(Loop)) E = withoutParentheses(L->to);
				if (auto *L = S.as<AstStatFor>(Loop); L && L->step) E = withoutParentheses(ConstantNumber(S, L->step, 1.0) < 0 ? L->from : L->to);
				if (auto *L = S.as<AstStatForIn>(Loop); L && L->values.size) E = withoutParentheses(L->values.data[0]);
				if (auto *C = E ? E->as<AstExprCall>() : nullptr; C && !C->self) E = C->args.size ? C->args.data[0] : nullptr;
				if (auto *U = E ? E->as<AstExprUnary>() : nullptr) E = U->expr;
				return E ? S.canonical(E) : std::string();
			}

			bool IsOpen(int Loop) const { return Loop >= 0 && TurnsOf(S, Loop, Items) == Items && WaitOf(S, Loop) < 0; }

			int OpenLoopAround(int I) const {
				for (int Loop = LoopAround(S, I); Loop >= 0; Loop = LoopAround(S, Loop))
					if (IsOpen(Loop)) return Loop;
				return -1;
			}

			//===------------------------------------------------------------------===//
			// Calls
			//===------------------------------------------------------------------===//

			void OnCall(int I) {
				auto *C = S.as<AstExprCall>(I);
				std::string Path = S.calledBuiltin(C), Method = MethodOf(C);
				if (Path.empty() && Method.empty()) return;

				Heat H = P.PlaceOf(File, I);
				int Loop = OpenLoopAround(I);
				bool IsLive = H.IsHot() && !H.IsGuarded;

				if (!Path.empty()) OnLibrary(I, C, Path, H, Loop, IsLive);
				if (Method.empty() || P.Resolve(File, C->func) >= 0) return;
				bool IsOwn = P.IsDefined(Method) && P.ClassOf(File, ReceiverOf(C)).empty();
				if (!IsOwn || Method == "Connect" || Method == "Once") OnMethod(I, C, Method, H, Loop, IsLive);
			}

			void OnLibrary(int I, AstExprCall *C, const std::string &Path, const Heat &H, int Loop, bool IsLive) {
				AstExpr *First = C->args.size ? C->args.data[0] : nullptr;

				if (OldScheduler.count(Path)) Report(I, "deprecated", Severity::Warning, H, "`" + Path + "` is the old scheduler: use `task." + Path + "`");
				if (Path == "task.wait" || Path == "wait") OnYield(I, C, H, false);
				if ((Path == "print" || Path == "warn") && IsLive)
					Report(I, "print-often", H.IsConditional ? Severity::Info : Severity::Warning, H, "`" + Path + "` on every frame", M.cfunctions.get("print") * M.unitNs);
				if (Settings.count(Path) && (IsLive || Loop >= 0)) OnSettings(I, C, H, Loop);
				if (S.as<AstStatExpr>(S.parent(I)) && !IsProtected(I) && ReturnsOnly(Path)) Report(I, "discarded-result", Severity::Warning, H, Text(C) + " only returns a value, and nothing reads it");
				if (!First) return;

				if (Path == "Instance.new") OnInstance(I, C, StringOf(S, First), H, Loop, IsLive);
				if (Path == "table.remove" && C->args.size == 2) OnRemove(I, C, H);
				if (Path == "table.insert") OnInsert(I, C, First, H, Loop, IsLive);
				if (Path == "table.find" && Loop >= 0 && !S.isConstantLookup(withoutParentheses(First)) && !DependsOn(First, Loop))
					Price(I, "search-in-loop", H, Text(C) + " walks the array again on every turn of " + Inside(Loop), LengthOf(First) * WalkNs);
				if (Path == "table.sort" && (Loop >= 0 || IsLive))
					Price(I, "sort-often", H, Text(C) + " sorts the whole array again" + (Loop >= 0 ? " on every turn of " + Inside(Loop) : " on every frame"), Items * std::log2(std::max(Items, 2.0)) * SortNs);
			}

			bool ReturnsOnly(const std::string &Path) const {
				if (StartsWith(Path, "math.")) return !StartsWith(Path, "math.random");
				return StartsWith(Path, "bit32.") || StartsWith(Path, "vector.") || StartsWith(Path, "string.") || Path == "table.clone" || Path == "table.concat" || Path == "table.find";
			}

			void OnSettings(int I, AstExprCall *C, const Heat &H, int Loop) {
				int Outer = std::max(Loop >= 0 ? Loop : S.functionOf(I), 0);
				for (AstExpr *Argument : C->args)
					if (DependsOn(Argument, Outer)) return;
				Report(I, "settings-in-loop", H.IsHot() && Loop >= 0 ? Severity::Warning : Severity::Info, H, Text(C) + " builds the same object every time");
			}

			void OnInsert(int I, AstExprCall *C, AstExpr *Array, const Heat &H, int Loop, bool IsLive) {
				if (auto *Field = Array->as<AstExprIndexName>(); Field && Field->index == "FilterDescendantsInstances")
					Report(I, "filter-copy", Severity::Error, H, "reading `FilterDescendantsInstances` gives a copy, so this insert changes nothing");
				const double *At = C->args.size == 3 ? numberValue(C->args.data[1]) : nullptr;
				if (At && *At == 1 && (Loop >= 0 ? !DependsOn(Array, Loop) : IsLive)) Price(I, "shift-in-loop", H, Text(C) + " moves every element one place", Items * WalkNs);
				OnGrowth(I, Array, nullptr, H);
			}

			void OnRemove(int I, AstExprCall *C, const Heat &H) {
				AstExpr *Array = C->args.data[0], *At = withoutParentheses(C->args.data[1]);
				auto *Index = At->as<AstExprLocal>();
				for (int Around = LoopAround(S, I); Index && Around >= 0; Around = LoopAround(S, Around)) {
					if (S.binding(Index->local).declaration != Around || ExitsAfter(I)) continue;
					if (WalkedBy(Around).empty() || WalkedBy(Around) != S.canonical(Array)) continue;
					auto *Numeric = S.as<AstStatFor>(Around);
					if (Numeric && Numeric->step && ConstantNumber(S, Numeric->step, 1.0) < 0)
						Report(I, "shift-in-loop", Severity::Info, H, Text(C) + " moves everything after the element, once per removal", Items * WalkNs / 2);
					else
						Report(I, "remove-while-walking", Severity::Error, H, Text(C) + " inside a forward walk of the same array skips the element after each one removed");
					return;
				}
				const double *Place = numberValue(At);
				int Nearest = LoopAround(S, I);
				if (Place && *Place == 1 && (Nearest >= 0 ? !DependsOn(Array, Nearest) : H.IsHot() && !H.IsGuarded))
					Price(I, "shift-in-loop", H, Text(C) + " moves every element one place", Items * WalkNs);
			}

			void OnInstance(int I, AstExprCall *C, const std::string &Class, const Heat &H, int Loop, bool IsLive) {
				bool Repeats = Loop >= 0 && H.Repeats();
				double Cost = Engine(M.api.ctor, "Instance_new");
				if (const std::string *Better = Api.DeprecatedClass(Class)) Report(I, "deprecated", Severity::Warning, H, "`" + Class + "` is deprecated" + Instead(*Better));
				if (IsLive) {
					Report(I, "instance-often", H.IsConditional ? Severity::Info : Severity::Warning, H, Text(C) + " on every frame", Cost);
				} else if (Repeats && std::any_of(EffectClasses.begin(), EffectClasses.end(), [&](const std::string &Kind) { return Api.IsA(Class, Kind); })) {
					Report(I, "effects-in-loop", H.IsGuarded ? Severity::Info : Severity::Warning, H, "a new " + Class + " on every turn of " + Inside(Loop) + ", each time this runs", Cost);
				}
				if (C->args.size == 2)
					Report(I, "parent-first", IsLive || Repeats ? Severity::Warning : Severity::Info, H, Text(C) + " parents it before its properties are set, so the engine reacts to each one");

				auto *Declared = S.as<AstStatLocal>(S.parent(I));
				if (Loop < 0 || !Declared || Declared->vars.size != 1 || !Api.IsA(Class, "BasePart")) return;
				std::string Name = Declared->vars.data[0]->name.value, Body = S.text(S.node(Loop));
				auto Has = [&](const std::string &Word) { return Body.find(Word) != std::string::npos; };
				if (!Has(Name + ".Anchored") && !Has("Weld") && !Has("Constraint") && !Has("Motor6D"))
					Report(I, "loose-parts", Severity::Info, H, "every turn of " + Inside(Loop) + " adds a part for physics to simulate: `Anchored` is never set");
			}

			//===------------------------------------------------------------------===//
			// Methods of the engine
			//===------------------------------------------------------------------===//

			void OnMethod(int I, AstExprCall *C, const std::string &Method, const Heat &H, int Loop, bool IsLive) {
				AstExpr *Receiver = ReceiverOf(C);
				std::string Class = P.ClassOf(File, Receiver);
				std::string Rate = H.From == Trigger::Frequent ? " each time the input or the property changes, which can be several times a frame" : " on every frame";
				Severity Often = H.IsConditional ? Severity::Info : Severity::Warning;

				if (Method == "Connect" || Method == "ConnectParallel" || Method == "Once") return OnConnect(I, C, Method, H);
				if (const std::string *Better = Api.DeprecatedMember(Class, Method)) Report(I, "deprecated", Severity::Warning, H, "`" + Method + "` is deprecated" + Instead(*Better));
				if (S.as<AstStatExpr>(S.parent(I)) && PureMethods.count(Method) && !IsProtected(I))
					Report(I, "discarded-result", Severity::Warning, H, Text(C) + " only returns a value, and nothing reads it");
				if (Api.Yields(Method) || ((Method == "Wait" || Method == "wait") && !C->args.size)) OnYield(I, C, H, Method == "WaitForChild");

				OnSearch(I, C, Method, Class, H, Loop, IsLive, Rate);
				OnRemote(I, C, Method, Class, H, Loop, IsLive, Rate);
				OnRequest(I, C, Method, Class, H);

				if (Method == "LoadAnimation" && H.From > Trigger::Player && !H.IsGuarded)
					Report(I, "track-reloaded", Severity::Warning, H, Text(C) + " makes a new AnimationTrack each time this runs, and the Animator keeps them");
				if (Method == "BindToRenderStep" && H.Repeats() && !Mentions("UnbindFromRenderStep"))
					Report(I, "bind-without-unbind", Severity::Warning, H, "binds each time this runs, and nothing in the file calls UnbindFromRenderStep");
				if (Method == "JSONEncode" || Method == "JSONDecode") {
					auto *Inner = C->args.size ? withoutParentheses(C->args.data[0])->as<AstExprCall>() : nullptr;
					if (Method == "JSONDecode" && Inner && MethodOf(Inner) == "JSONEncode") Report(I, "json-often", Severity::Warning, H, "copies a table by writing it as text and reading it back");
					else if (IsLive || Loop >= 0) Report(I, "json-often", IsLive ? Severity::Warning : Severity::Info, H, Text(C) + (IsLive ? Rate : " on every turn of " + Inside(Loop)));
				}
				if (!IsLive) return;

				bool IsTween = Class == "TweenService" || S.text(Receiver).find("ween") != std::string::npos;
				if (Method == "Clone" && Class != "HumanoidDescription") Report(I, "instance-often", Often, H, Text(C) + Rate, Engine(M.api.call, Method));
				if (Method == "Create" && IsTween) Report(I, "tween-often", Often, H, "a new Tween" + Rate);
				if (Method == "SetNetworkOwner") Report(I, "owner-often", Often, H, Text(C) + Rate);
				if (Method == "SetAttribute") Report(I, "replicate-often", H.OpenLoops ? Severity::Warning : Often, H, Text(C) + Rate + ", and the server sends each change to every client", Engine(M.api.call, Method));
				if (Method == "PivotTo" && H.OpenLoops) Report(I, "part-by-part", Severity::Warning, H, "moves one model per turn," + Rate, Engine(M.api.set, "CFrame"));
			}

			void OnSearch(int I, AstExprCall *C, const std::string &Method, const std::string &Class, const Heat &H, int Loop, bool IsLive, const std::string &Rate) {
				AstExpr *Receiver = ReceiverOf(C);
				double Cost = Engine(M.api.call, Method);

				if (Searches.count(Method) && (Loop >= 0 || IsLive)) {
					int Outer = Loop >= 0 ? Loop : S.functionOf(I);
					bool IsSame = Outer >= 0 && !DependsOn(C, Outer);
					if (IsSame || IsLive) Price(I, "lookup-often", H, Text(C) + (IsSame ? " finds the same thing" : " asks the engine") + (Loop >= 0 ? " on every turn of " + Inside(Loop) : Rate), Cost);
				}
				if (Method == "GetDescendants") {
					int Function = S.functionOf(I);
					bool IsWorld = Class == "Workspace" || Class == "DataModel";
					if (IsLive) Report(I, "list-often", Severity::Warning, H, Text(C) + " walks the whole tree and builds a new table" + Rate, IsWorld ? 0.0 : Cost);
					else if (Loop >= 0 && !DependsOn(Receiver, Loop)) Report(I, "list-often", Severity::Warning, H, Text(C) + " walks the same tree again on every turn of " + Inside(Loop), Cost);
					else if (Function >= 0 && CallsItself(Function)) Report(I, "list-often", Severity::Warning, H, Text(C) + " in a function that calls itself: every level lists the levels below it again");
				} else if (SpatialQueries.count(Method)) {
					if (Loop >= 0 && (IsLive || H.From == Trigger::Unknown))
						Report(I, "spatial-query-in-loop", IsLive ? Severity::Warning : Severity::Info, H, "one " + Method + " per turn of " + Inside(Loop) + (IsLive ? "," + Rate : ""));
				} else if (Api.ReturnsList(Method) && IsLive) {
					Report(I, "list-often", H.OpenLoops ? Severity::Warning : Severity::Info, H, Text(C) + " builds a new table" + Rate, M.api.call.contains(Method) ? Cost : 0.0);
				}
			}

			bool CallsItself(int Function) const {
				int Self = P.GetModules()[size_t(File)].FunctionAt.at(Function);
				for (int I = Function; I < S.last(Function); ++I)
					if (auto *C = S.as<AstExprCall>(I); C && S.functionOf(I) == Function && P.Resolve(File, C->func) == Self) return true;
				return false;
			}

			void OnYield(int I, AstExprCall *C, const Heat &H, bool IsMild) {
				Trigger From = P.FunctionOf(File, I).Base.From;
				if ((From != Trigger::Frame && From != Trigger::Frequent) || H.From != From || H.IsGuarded) return;
				Severity Level = H.IsConditional ? Severity::Info : IsMild || From == Trigger::Frequent ? Severity::Warning : Severity::Error;
				Report(I, "yield-in-frame", Level, H, Text(C) + " can wait, and the signal does not: the next call starts before this one ends");
			}

			//===------------------------------------------------------------------===//
			// Network and services
			//===------------------------------------------------------------------===//

			void OnRemote(int I, AstExprCall *C, const std::string &Method, const std::string &Class, const Heat &H, int Loop, bool IsLive, const std::string &Rate) {
				bool IsInvoke = Method == "InvokeServer" || Method == "InvokeClient";
				if (Method == "InvokeClient") Report(I, "invoke-client", Severity::Warning, H, Text(C) + " waits for an answer that a client can delay for ever, or never send");
				if (IsInvoke && Loop >= 0) Report(I, "remote-in-loop", Severity::Warning, H, Text(C) + " waits for a round trip on every turn of " + Inside(Loop));
				if (!RemoteSends.count(Method)) return;

				if (IsLive && Class != "UnreliableRemoteEvent") {
					Report(I, "remote-often", H.IsConditional ? Severity::Info : Severity::Warning, H, Text(C) + Rate + ": each message is delivered in order, and sent again until it arrives");
					return;
				}
				if (Loop < 0 || ExitsAfter(I) || S.as<AstStatWhile>(Loop)) return;
				if (Method != "FireClient" || !C->args.size || !DependsOn(C->args.data[0], Loop)) {
					Report(I, "remote-in-loop", Severity::Warning, H, "one message per turn of " + Inside(Loop));
					return;
				}
				auto *Walk = S.as<AstStatForIn>(Loop);
				bool IsSame = Walk && LoopAround(S, I) == Loop && S.text(Walk->values.data[0]).find("GetPlayers") != std::string::npos;
				for (size_t A = 1; A < C->args.size; ++A) IsSame = IsSame && !DependsOn(C->args.data[A], Loop);
				for (int Up = S.parent(I); Up > Loop; Up = S.parent(Up)) IsSame = IsSame && !S.as<AstStatIf>(Up);
				for (int K = Loop; K < I; ++K) IsSame = IsSame && !S.as<AstStatContinue>(K);
				if (IsSame) Report(I, "remote-in-loop", Severity::Warning, H, "sends the same message to each player in turn: `FireAllClients` sends it once");
			}

			void OnRequest(int I, AstExprCall *C, const std::string &Method, const std::string &Class, const Heat &H) {
				bool IsStore = StoreCalls.count(Method) > 0;
				int Loop = LoopAround(S, I);
				if (Loop >= 0 && S.as<AstStatForIn>(Loop) && Api.Yields(Method) && EndsWith(Method, "Async") && DependsOn(C, Loop) && !Escapes(Loop))
					Report(I, "request-in-loop", Severity::Warning, H, Text(C) + " waits for the service on every turn of " + Inside(Loop) + (IsStore ? ", and each call spends part of the request budget" : ""));
				if (!IsStore || Class == "Players" || !C->args.size || (!Mentions("DataStore") && !Mentions("HttpService") && !Mentions("MemoryStore"))) return;

				AstExpr *Key = C->args.data[0];
				bool IsWeb = Method == "RequestAsync" || Method == "PostAsync" || Class == "HttpService";
				if (!IsProtected(I)) Report(I, "unprotected-request", Severity::Warning, H, Text(C) + " raises an error when the service fails, and nothing catches it");
				for (int K = S.indexOf(Key); K < S.last(S.indexOf(Key)) && !IsWeb; ++K)
					if (auto *Index = S.as<AstExprIndexName>(K); Index && Index->index == "Name" && IsPlayer(Index->expr))
						Report(I, "name-as-key", Severity::Error, H, "the key uses the player's name, which can change: the data is lost with it");
				if (Method == "SetAsync") OnSave(I, C, H);

				int Change = Method == "UpdateAsync" && C->args.size > 1 ? S.indexOf(C->args.data[1]) : -1;
				for (int K = Change; S.as<AstExprFunction>(Change) && K < S.last(Change); ++K) {
					auto *Inner = S.as<AstExprCall>(K);
					if (!Inner || S.functionOf(K) != Change) continue;
					std::string Path = S.calledBuiltin(Inner);
					if (Path == "task.wait" || Path == "wait" || Api.Yields(MethodOf(Inner)))
						Report(K, "update-yields", Severity::Error, H, Text(Inner) + " waits inside the function given to UpdateAsync, which must not wait");
				}
			}

			void OnSave(int I, AstExprCall *C, const Heat &H) {
				int From = S.functionOf(I);
				while (From >= 0 && S.as<AstExprCall>(S.parent(From)) && !InfoOf(From).IsHandler) From = S.functionOf(From);
				for (int K = std::max(From, 0); K < I; ++K) {
					auto *Read = S.as<AstExprCall>(K);
					if (!Read || MethodOf(Read) != "GetAsync" || !Read->args.size) continue;
					std::string Key = S.canonical(C->args.data[0]), Store = S.canonical(ReceiverOf(C));
					if (Key.empty() || Store.empty() || S.canonical(Read->args.data[0]) != Key || S.canonical(ReceiverOf(Read)) != Store) continue;
					Report(I, "get-then-set", Severity::Warning, H, "writes back what line " + Line(K) + " read: another server can write in between, and its data is lost");
					return;
				}
			}

			//===------------------------------------------------------------------===//
			// Connections
			//===------------------------------------------------------------------===//

			enum class Life { Short, Long, Game };

			Life LifeOf(AstExpr *E, int Function) const {
				int Around = std::max(Function, 0);
				E = withoutParentheses(E);
				if (auto *G = E->as<AstExprGlobal>()) return G->name == "game" || G->name == "workspace" ? Life::Game : Life::Long;
				if (auto *Index = E->as<AstExprIndexName>()) return LifeOf(Index->expr, Function);
				if (auto *Index = E->as<AstExprIndexExpr>()) return DependsOn(Index->index, Around) ? Life::Short : LifeOf(Index->expr, Function);
				if (auto *T = E->as<AstExprTypeAssertion>()) return LifeOf(T->expr, Function);
				if (auto *L = E->as<AstExprLocal>()) {
					const Binding &B = S.binding(L->local);
					bool IsInside = S.contains(Around, B.declaration);
					bool IsFixed = B.initial && B.writes.empty();
					if (IsInside) return IsFixed ? LifeOf(B.initial, Function) : Life::Short;
					if (S.effects(Around).locals.count(L->local)) return Life::Short;
					return IsFixed && LifeOf(B.initial, Function) == Life::Game ? Life::Game : Life::Long;
				}
				auto *C = E->as<AstExprCall>();
				if (!C || !C->self) return Life::Short;
				std::string Method = MethodOf(C);
				if (Method == "GetService") return Life::Game;
				bool IsPart = Method == "WaitForChild" || Method == "FindFirstChild" || Method == "FindFirstChildOfClass" || Method == "GetPropertyChangedSignal" || Method == "GetAttributeChangedSignal";
				return IsPart && C->args.size && !DependsOn(C->args.data[0], Around) ? LifeOf(ReceiverOf(C), Function) : Life::Short;
			}

			bool IsKept(int I) const {
				int Up = S.parent(I);
				if (S.as<AstStatExpr>(Up)) return false;
				if (auto *D = S.as<AstStatLocal>(Up)) return !S.binding(D->vars.data[0]).reads.empty();
				if (S.as<AstStatAssign>(Up)) return Mentions("isconnect") || Mentions(":Destroy") || Mentions("Clean") || Mentions("clean");
				return true;
			}

			AstExpr *OwnerOf(AstExpr *Signal) const {
				Signal = withoutParentheses(Signal);
				if (auto *Index = Signal->as<AstExprIndexName>()) return Index->expr;
				auto *C = Signal->as<AstExprCall>();
				return C && C->self ? ReceiverOf(C) : Signal;
			}

			void OnConnect(int I, AstExprCall *C, const std::string &Method, const Heat &H) {
				AstExpr *Receiver = ReceiverOf(C);
				std::string Signal = P.SignalOf(File, Receiver);
				int Function = S.functionOf(I), Loop = OpenLoopAround(I);
				if (Method == "Once" || !C->args.size) return;

				if (IsFrameSignal(Signal) && Loop >= 0) {
					Report(I, "handler-per-object", Severity::Warning, H, "one " + Signal + " handler per turn of " + Inside(Loop) + ": a single handler can walk the list");
					return;
				}
				if (Signal == "PlayerRemoving" && !IsClosingHandled()) Report(I, "save-without-close", Severity::Warning, H, "saves when players leave, and nothing in the project uses BindToClose: the last players of a server can lose their data");
				if (Function < 0 || IsKept(I)) return;

				Life Owner = LifeOf(Receiver, Function);
				const std::string &Name = P.FunctionOf(File, I).Name;
				bool IsConstructor = EndsWith(Name, ".new") || EndsWith(Name, ".New") || EndsWith(Name, ".create") || EndsWith(Name, ".Create");
				if (Owner == Life::Short) return;
				if (H.Repeats() && !H.IsGuarded)
					Report(I, "leaked-connection", H.IsConditional ? Severity::Warning : Severity::Error, H, "adds another handler to " + Text(Receiver) + " each time this runs, and nothing can disconnect it");
				else if (H.From <= Trigger::Load && Owner == Life::Game && IsConstructor)
					Report(I, "leaked-connection", Severity::Error, H, "each object made by `" + Name + "` connects to " + Text(Receiver) + " and keeps no connection, so the object is never freed");
			}

			bool IsClosingHandled() const {
				if (!Mentions(":SetAsync(") && !Mentions(":UpdateAsync(")) return true;
				for (const Module &Other : P.GetModules())
					if (Other.Code->source().find("BindToClose") != std::string::npos) return true;
				return false;
			}

			//===------------------------------------------------------------------===//
			// Tables that only grow
			//===------------------------------------------------------------------===//

			bool IsNil(int Target) const {
				auto *A = S.as<AstStatAssign>(S.parent(Target));
				for (size_t V = 0; A && V < A->vars.size; ++V)
					if (S.indexOf(A->vars.data[V]) == Target) return V < A->values.size && withoutParentheses(A->values.data[V])->is<AstExprConstantNil>();
				return false;
			}

			bool IsClearedOrShared(const AstLocal *Table) const {
				const Binding &B = S.binding(Table);
				if (!B.writes.empty() || !B.initial) return true;
				if (!withoutParentheses(B.initial)->is<AstExprTable>() && !StartsWith(S.text(B.initial), "table.create")) return true;
				for (int R : B.reads) {
					int Up = S.parent(R);
					if (auto *Index = S.as<AstExprIndexExpr>(Up)) {
						if (S.indexOf(Index->expr) != R || (S.isTarget(Up) && IsNil(Up))) return true;
					} else if (auto *C = S.as<AstExprCall>(Up)) {
						if (!Readers.count(S.calledBuiltin(C))) return true;
					} else if (!S.as<AstExprUnary>(Up) && !S.as<AstStatForIn>(Up) && !S.as<AstExprIndexName>(Up)) {
						return true;
					}
				}
				return false;
			}

			bool IsFieldCleared(const std::string &Field) const {
				auto IsIt = [&](AstExpr *E) {
					auto *Name = withoutParentheses(E)->as<AstExprIndexName>();
					return Name && Field == Name->index.value;
				};
				for (int I = 0; I < S.size(); ++I) {
					if (auto *Index = S.as<AstExprIndexExpr>(I); Index && S.isTarget(I) && IsNil(I) && IsIt(Index->expr)) return true;
					if (auto *C = S.as<AstExprCall>(I); C && C->args.size && Clearers.count(S.calledBuiltin(C)) && IsIt(C->args.data[0])) return true;
				}
				return false;
			}

			void OnGrowth(int I, AstExpr *Table, AstExpr *Key, const Heat &H) {
				if (!H.Repeats() || H.IsGuarded) return;
				Table = withoutParentheses(Table);
				int Function = S.functionOf(I);
				bool IsPlayerKey = Key && IsPlayer(Key);
				std::string Class = Key ? P.ClassOf(File, Key) : std::string();

				if (auto *L = Table->as<AstExprLocal>()) {
					if (S.contains(std::max(Function, 0), S.binding(L->local).declaration) && Function >= 0) return;
					if (IsClearedOrShared(L->local)) return;
				} else if (auto *Field = Table->as<AstExprIndexName>(); !Field || !IsPlayerKey || IsFieldCleared(Field->index.value)) {
					return;
				}
				auto *Base = Table->as<AstExprLocal>();
				Severity Level = Base && S.functionOf(S.binding(Base->local).declaration) >= 0 ? Severity::Info : Severity::Warning;
				std::string Name = Text(Table);
				if (!Once.insert("growth" + Name).second) return;

				if (IsPlayerKey)
					Report(I, "uncleared-entry", Level, H, Name + " gets an entry per player, and nothing in the file removes it when the player leaves");
				else if (!Class.empty())
					Report(I, "uncleared-entry", Level, H, Name + " gets an entry per " + Class + ", and keeps the object in memory after it is destroyed");
				else if (!Key)
					Report(I, "growing-list", H.IsHot() && !H.IsConditional && Level == Severity::Warning ? Severity::Error : Level, H, Name + " grows each time this runs, and nothing in the file removes from it");
				else if (IsSentByClient(Key, Function))
					Report(I, "client-key", Level, H, "a client chooses the key " + Text(Key) + ", so it can fill " + Name + " without limit");
			}

			bool IsSentByClient(AstExpr *Key, int Function) const {
				auto *L = withoutParentheses(Key)->as<AstExprLocal>();
				auto *F = S.as<AstExprFunction>(Function);
				auto *C = F ? S.as<AstExprCall>(S.parent(Function)) : nullptr;
				if (!L || !C || MethodOf(C) != "Connect" || P.SignalOf(File, ReceiverOf(C)) != "OnServerEvent") return false;
				bool IsArgument = false;
				for (size_t A = 1; A < F->args.size; ++A) IsArgument = IsArgument || F->args.data[A] == L->local;
				for (int R : S.binding(L->local).reads)
					for (int From = R, Up = S.parent(R); Up > Function; From = Up, Up = S.parent(Up))
						if (auto *If = S.as<AstStatIf>(Up); If && S.indexOf(If->condition) == From) return false;
				return IsArgument;
			}

			//===------------------------------------------------------------------===//
			// Loops
			//===------------------------------------------------------------------===//

			void OnLoop(int I) {
				Heat H = P.PlaceOf(File, I);
				double Wait = WaitOf(S, I);
				auto *While = S.as<AstStatWhile>(I);
				AstExpr *Condition = While ? withoutParentheses(While->condition) : nullptr;
				bool IsForever = Condition && Condition->is<AstExprConstantBool>() && Condition->as<AstExprConstantBool>()->value;

				if (IsForever && While->body->body.size && !While->body->body.data[0]->is<AstStatContinue>() && Wait < 0 && !Escapes(I) && OnlyComputes(I)) Report(I, "endless-loop", Severity::Error, H, "this loop never waits and never ends, so the script hangs until Roblox stops it");
				if (While && Wait >= 0 && !Escapes(I) && H.Repeats() && !H.IsGuarded && IsThreadLost(I)) {
					auto *Subject = Condition->as<AstExprLocal>();
					if (IsForever)
						Report(I, "endless-thread", H.IsConditional ? Severity::Warning : Severity::Error, H, "each time this runs, it starts a loop that never ends");
					else if (Subject && S.binding(Subject->local).writes.empty())
						Report(I, "endless-thread", Severity::Error, H, Text(Condition) + " stays true after the object is destroyed: the loop never ends, and keeps the object in memory");
				}
				if (Wait >= 0) return;

				std::string Walked = WalkedBy(I);
				OnNested(I, Walked, H);
				auto *Walk = S.as<AstStatForIn>(I);
				if (!Walk || Walked.empty()) return;

				auto *Add = Walk->body->body.size == 1 ? Walk->body->body.data[0]->as<AstStatCompoundAssign>() : nullptr;
				if (const double *One = Add && Add->op == AstExprBinary::Add ? numberValue(Add->value) : nullptr; One && *One == 1)
					Price(I, "count-by-walking", H, "walks the whole table to count it", Items * M.variants.get("FORGLOOP_PAIRS") * M.unitNs);
				for (int K = BodyOf(S, I); K < S.last(I); ++K) {
					AstExpr *Table = nullptr;
					if (auto *C = S.as<AstExprCall>(K); C && C->args.size == 2 && S.calledBuiltin(C) == "table.insert") Table = C->args.data[0];
					if (auto *Index = S.as<AstExprIndexExpr>(K); Index && S.isTarget(K) && IsAppend(Index)) Table = Index->expr;
					if (Table && S.canonical(Table) == Walked && !ExitsAfter(K) && S.functionOf(K) == S.functionOf(I))
						Report(K, "insert-while-walking", Severity::Error, P.PlaceOf(File, K), "adds to the table that " + Inside(I) + " is walking, which can visit the new elements or skip others");
				}
			}

			void OnNested(int I, const std::string &Walked, const Heat &H) {
				int Outer = OpenLoopAround(I);
				bool IsCalledInLoop = Outer < 0 && P.FunctionOf(File, I).Base.OpenLoops > 0;
				if ((Outer < 0 && !IsCalledInLoop) || Walked.empty() || !IsOpen(I)) return;

				bool IsPair = Outer >= 0 && WalkedBy(Outer) == Walked, HasDistance = false;
				AstExpr *Inner = S.as<AstStatForIn>(I) ? S.as<AstStatForIn>(I)->values.data[0] : S.as<AstStatFor>(I) ? S.as<AstStatFor>(I)->to : nullptr;
				if (!Inner || (!IsPair && DependsOn(Inner, std::max(IsCalledInLoop ? S.functionOf(I) : Outer, 0)))) return;
				for (int K = BodyOf(S, I); K < S.last(I) && !HasDistance; ++K) {
					auto *Index = S.as<AstExprIndexName>(K);
					HasDistance = Index && (Index->index == "Magnitude" || Index->index == "magnitude" || Index->index == "dot" || Index->index == "DistanceFromCharacter");
				}
				if (!HasDistance) return;
				Heat Pairs = P.PlaceOf(File, S.indexOf(S.as<AstStatForIn>(I) ? S.as<AstStatForIn>(I)->body : S.as<AstStatFor>(I)->body));
				if (IsCalledInLoop) {
					Price(I, "nested-scan", Pairs, "tests every item, and the function is called once per turn of a loop: the number of tests is items x items", PairNs);
					return;
				}
				Report(Outer, "nested-scan", H.From == Trigger::Load ? Severity::Info : Severity::Warning, Pairs,
					IsPair ? "tests every item against every other: twice the items, four times the work" : "tests every item of this loop against every item of " + Inside(I), PairNs);
			}

			bool OnlyComputes(int Loop) const {
				for (int K = Loop; K < S.last(Loop); ++K)
					if (auto *C = S.as<AstExprCall>(K)) {
						std::string Path = S.calledBuiltin(C);
						if (!StartsWith(Path, "math.") && !StartsWith(Path, "string.") && !StartsWith(Path, "table.") && Path != "print") return false;
					}
				return true;
			}

			bool IsThreadLost(int I) const {
				int Function = S.functionOf(I);
				auto *Runner = Function >= 0 ? S.as<AstExprCall>(S.parent(Function)) : nullptr;
				if (!Runner || MethodOf(Runner) == "Connect") return !Mentions("task.cancel") && !Mentions("coroutine.close");
				int Up = S.parent(S.parent(Function));
				auto *Started = S.as<AstExprCall>(Up);
				return S.as<AstStatExpr>(Up) || (Started && withoutParentheses(Started->func) == Runner);
			}

			bool IsAppend(AstExprIndexExpr *Index) const {
				auto *Next = withoutParentheses(Index->index)->as<AstExprBinary>();
				auto *Length = Next && Next->op == AstExprBinary::Add ? Next->left->as<AstExprUnary>() : nullptr;
				return Length && Length->op == AstExprUnary::Op::Len && S.canonical(Length->expr) == S.canonical(Index->expr);
			}

			//===------------------------------------------------------------------===//
			// Writes
			//===------------------------------------------------------------------===//

			AstExpr *ValueFor(int Target) const {
				if (auto *A = S.as<AstStatAssign>(S.parent(Target)))
					for (size_t V = 0; V < A->vars.size && V < A->values.size; ++V)
						if (S.indexOf(A->vars.data[V]) == Target) return A->values.data[V];
				auto *A = S.as<AstStatCompoundAssign>(S.parent(Target));
				return A ? A->value : nullptr;
			}

			void OnWrite(int I) {
				AstExpr *Value = ValueFor(I);
				if (!Value) return;
				Heat H = P.PlaceOf(File, I);
				int Loop = OpenLoopAround(I);

				if (auto *Target = S.as<AstExprIndexExpr>(I); Target && !IsNil(I)) {
					bool IsList = IsAppend(Target);
					if (IsList || !S.isConstant(Target->index)) OnGrowth(I, Target->expr, IsList ? nullptr : Target->index, H);
				}
				if (Loop >= 0) OnAccumulate(I, Value, H, Loop);
				if (auto *Target = S.as<AstExprIndexName>(I)) OnProperty(I, Target, Value, H);
			}

			void OnAccumulate(int I, AstExpr *Value, const Heat &H, int Loop) {
				AstExpr *Target = S.node(I)->asExpr(), *Base = Target;
				while (auto *Index = Base->as<AstExprIndexName>()) Base = Index->expr;
				std::string Name = S.canonical(Target);
				if (Name.empty() || (Base->is<AstExprLocal>() && S.contains(Loop, S.binding(Base->as<AstExprLocal>()->local).declaration))) return;

				auto *Compound = S.as<AstStatCompoundAssign>(S.parent(I));
				auto *Joined = withoutParentheses(Value)->as<AstExprBinary>();
				AstExpr *First = Joined;
				while (auto *Left = First ? First->as<AstExprBinary>() : nullptr) First = Left->left;
				if (Compound ? Compound->op == AstExprBinary::Concat : Joined && Joined->op == AstExprBinary::Concat && S.canonical(First) == Name) {
					double Average = Items * 5.0;
					Price(I, "join-in-loop", H, "copies the whole text again on every turn of " + Inside(Loop), Allocation("CONCAT", Average) + Average * M.strings.get("byte") * M.unitNs);
				}

				auto *Table = withoutParentheses(Value)->as<AstExprTable>();
				for (size_t K = 0; Table && K < Table->items.size; ++K) {
					auto *C = withoutParentheses(Table->items.data[K].value)->as<AstExprCall>();
					if (C && C->args.size && EndsWith(S.calledBuiltin(C), "unpack") && S.canonical(C->args.data[0]) == Name)
						Report(I, "copy-to-append", Severity::Warning, H, "builds a copy of the whole table to add to it, on every turn of " + Inside(Loop), Allocation("NEWTABLE", Items * 16));
				}
			}

			void OnProperty(int I, AstExprIndexName *Target, AstExpr *Value, const Heat &H) {
				std::string Property = Target->index.value, Class = P.ClassOf(File, Target->expr);
				auto *Made = withoutParentheses(Value)->as<AstExprCall>();
				std::string Path = Made ? S.calledBuiltin(Made) : std::string();

				if (const std::string *Better = Api.DeprecatedMember(Class, Property)) Report(I, "deprecated", Severity::Warning, H, "`" + Property + "` is deprecated" + Instead(*Better));
				if (S.text(Value).find("CollisionFidelity.PreciseConvexDecomposition") != std::string::npos) Report(I, "precise-collision", Severity::Info, H, "the most expensive collision shape to test and to keep in memory");
				if (Property == "__gc") Report(I, "no-finalizer", Severity::Warning, H, "Luau never calls `__gc`");
				if (!H.IsHot() || H.IsGuarded) return;

				bool IsSelf = Target->expr->is<AstExprLocal>() && Target->expr->as<AstExprLocal>()->local->name == "self";
				bool IsEngine = !Class.empty() && Class != "LuaSourceContainer";
				double Cost = Engine(M.api.set, Property);
				if (Property == "C0" || Property == "C1") {
					Report(I, "joint-offset", Severity::Warning, H, "writes `" + Property + "` on every frame, and each write moves the parts at once", Engine(M.api.set, "CFrame"));
				} else if ((Property == "CFrame" && !IsSelf) || (Property == "Position" && Api.IsA(Class, "BasePart"))) {
					if (H.OpenLoops && Class != "Camera") Price(I, "part-by-part", H, "moves one part per turn, on every frame", Cost);
				} else if (Class == "ParticleEmitter" || Path == "NumberSequence.new" || Path == "ColorSequence.new") {
					Report(I, "particle-rewrite", Severity::Warning, H, "changes `" + Property + "` of an effect on every frame");
				} else if (Property == "Value" && Api.IsA(Class, "ValueBase") && LifeOf(Target->expr, S.functionOf(I)) != Life::Short) {
					Report(I, "replicate-often", H.IsConditional ? Severity::Info : Severity::Warning, H, "writes a value object on every frame, and the server sends each change to every client");
				} else if (!IsSelf && !H.IsConditional && LifeOf(Target->expr, S.functionOf(I)) != Life::Short && (IsEngine || Redrawn.count(Property))) {
					bool IsFixed = S.isConstant(Value) || StartsWith(S.text(Value), "Enum.");
					if (IsFixed) Report(I, "same-write", Severity::Warning, H, "writes the same value to `" + Property + "` on every frame", Cost);
					else if (Property == "Text" || Property == "Parent") Report(I, "same-write", Severity::Warning, H, "sets `" + Property + "` on every frame, changed or not", Cost);
				}
			}

			//===------------------------------------------------------------------===//
			// Functions, tables, globals and reads
			//===------------------------------------------------------------------===//

			void OnFunction(int I) {
				int Self = P.GetModules()[size_t(File)].FunctionAt.at(I), Calls = 0;
				bool IsCapturing = false;
				for (int K = I; K < S.last(I); ++K) {
					if (auto *L = S.as<AstExprLocal>(K)) {
						int Declaration = S.binding(L->local).declaration;
						bool IsParameter = Declaration >= 0 && S.as<AstExprFunction>(Declaration);
						IsCapturing = IsCapturing || (!S.contains(I, Declaration) && (IsParameter || S.functionOf(Declaration) >= 0));
					}
					auto *Sum = S.as<AstExprBinary>(K);
					if (!Sum || S.functionOf(K) != I) continue;
					for (AstExpr *Side : {Sum->left, Sum->right}) {
						auto *C = withoutParentheses(Side)->as<AstExprCall>();
						auto *Less = C && C->args.size ? C->args.data[0]->as<AstExprBinary>() : nullptr;
						Calls += Less && Less->op == AstExprBinary::Sub && numberValue(Less->right) && P.Resolve(File, C->func) == Self;
					}
				}
				Heat H = P.PlaceOf(File, I);
				if (Calls >= 2) Report(I, "exponential-recursion", Severity::Warning, H, "calls itself twice with smaller numbers, so the same answers are computed over and over");
				if (IsCapturing && H.IsHot() && H.OpenLoops) Price(I, "closure-in-loop", H, "makes a new function object on every turn", Allocation("NEWCLOSURE", 56));
			}

			void OnTable(int I) {
				auto *T = S.as<AstExprTable>(I);
				for (const AstExprTable::Item &Item : T->items)
					if (Item.key && StringOf(S, Item.key) == "__gc") Report(I, "no-finalizer", Severity::Warning, P.PlaceOf(File, I), "Luau never calls `__gc`");

				auto *D = S.as<AstStatLocal>(S.parent(I));
				if (!D || D->vars.size != 1 || !T->items.size) return;
				Heat H = P.PlaceOf(File, I);
				if (!H.IsHot() || !H.OpenLoops) return;
				for (int R : S.binding(D->vars.data[0]).reads) {
					int Up = S.parent(R);
					auto *Entry = S.as<AstExprIndexExpr>(Up);
					bool IsRead = S.as<AstExprIndexName>(Up) || S.as<AstExprUnary>(Up) || S.as<AstStatForIn>(Up) || (Entry && S.indexOf(Entry->expr) == R);
					if (!IsRead) return;
				}
				Price(I, "table-in-loop", H, "makes a table on every turn that nothing keeps", Allocation("NEWTABLE", 48.0 + 16.0 * double(T->items.size)));
			}

			void OnGlobal(int I) {
				std::string Name = S.as<AstExprGlobal>(I)->name.value;
				Heat H = P.PlaceOf(File, I);
				if ((Name == "getfenv" || Name == "setfenv") && Once.insert(Name).second)
					Report(I, "environment-access", Severity::Warning, H, "`" + Name + "` anywhere in a script turns off inlining and fast builtins for all of it");
				if (!S.isTarget(I) || !Once.insert("global" + Name).second) return;

				if (isLibrary(Name) || Builtins.count(Name))
					Report(I, "builtin-overwritten", Severity::Warning, H, "writing to `" + Name + "` makes every use of it in the script an ordinary lookup");
				else if (S.functionOf(I) >= 0 && !S.as<AstStatFunction>(S.parent(I)))
					Report(I, "global-variable", Severity::Warning, H, "`" + Name + "` has no `local`, so this creates a global");
				else
					Report(I, "global-variable", Severity::Info, H, "`" + Name + "` is a global: each use is a table lookup");
			}

			void OnLookup(int I) {
				AstExpr *Key = withoutParentheses(S.as<AstExprIndexExpr>(I)->index);
				auto *Joined = Key->as<AstExprBinary>();
				auto *Made = Key->as<AstExprCall>();
				if (S.isTarget(I)) return;
				if (!(Joined && Joined->op == AstExprBinary::Concat) && !Key->is<AstExprInterpString>() && !(Made && S.calledBuiltin(Made) == "string.format")) return;
				Heat H = P.PlaceOf(File, I);
				if (H.OpenLoops && H.From != Trigger::Load)
					Price(I, "text-key", H, Text(Key) + " builds and hashes a new string for every lookup", Allocation("CONCAT", 40) + 2 * M.strings.get("number") * M.unitNs);
			}

			void OnRead(int I) {
				auto *Index = S.as<AstExprIndexName>(I);
				auto *Up = S.as<AstExprCall>(S.parent(I));
				if (S.isTarget(I) || (Up && Up->func == Index)) return;
				std::string Class = P.ClassOf(File, Index->expr), Property = Index->index.value;
				if (Class.empty()) return;

				if (const std::string *Better = Api.DeprecatedMember(Class, Property)) Report(I, "deprecated", Severity::Warning, P.PlaceOf(File, I), "`" + Property + "` is deprecated" + Instead(*Better));
				int Loop = OpenLoopAround(I);
				if (Loop < 0 || !M.api.get.contains(Property) || DependsOn(Index->expr, Loop) || S.effects(Loop).fields.count(Property)) return;
				Heat H = P.PlaceOf(File, I);
				if (H.IsHot() && Once.insert("read" + Text(Index) + Line(Loop)).second)
					Price(I, "read-in-loop", H, Text(Index) + " reads the same property from the engine on every turn of " + Inside(Loop), Engine(M.api.get, Property));
			}
		};
	} // namespace

	std::vector<Finding> Inspect(const Project &P, const Model &M, int File, double Items) { return Inspector(P, M, File, Items).Run(); }
} // namespace lms
