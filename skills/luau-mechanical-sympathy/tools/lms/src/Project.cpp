//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Project.h"

#include "RobloxApi.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <queue>
#include <set>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

using namespace Luau;

namespace lms {
	namespace {
		constexpr double FrameRate = 60.0;
		constexpr double GuardedShare = 0.1;
		constexpr double MostTurns = 1e9;

		const std::set<std::string> FrameSignals = {"Heartbeat", "RenderStepped", "Stepped", "PreRender", "PreAnimation", "PreSimulation", "PostSimulation"};
		const std::set<std::string> FrequentSignals = {"InputChanged", "MouseMoved", "TouchMoved", "TouchPan", "TouchPinch", "TouchRotate", "Move", "Property:Position", "Property:CFrame",
			"Property:AbsolutePosition", "Property:AbsoluteSize", "Property:CanvasPosition", "Property:Orientation", "Property:Rotation", "Property:TimePosition"};
		const std::set<std::string> PlayerSignals = {"PlayerAdded", "PlayerRemoving", "CharacterAdded", "CharacterRemoving", "CharacterAppearanceLoaded"};
		const std::set<std::string> RemoteSignals = {"OnServerEvent", "OnClientEvent", "OnServerInvoke", "OnClientInvoke"};
		const std::set<std::string> Runners = {"task.spawn", "task.defer", "task.delay", "coroutine.wrap", "coroutine.create", "pcall", "xpcall", "spawn", "delay"};

		Heat HeatOf(const std::string &Signal) {
			Heat Out;
			if (FrameSignals.count(Signal) || Signal == "BindToRenderStep")
				Out.From = Trigger::Frame, Out.Rate = FrameRate;
			else if (FrequentSignals.count(Signal))
				Out.From = Trigger::Frequent, Out.Rate = FrameRate;
			else if (PlayerSignals.count(Signal))
				Out.From = Trigger::Player, Out.Rate = 0.1;
			else if (RemoteSignals.count(Signal))
				Out.From = Trigger::Remote, Out.Rate = 5.0;
			else if (Signal == "BindToClose")
				Out.From = Trigger::Load;
			else
				Out.From = Trigger::Event, Out.Rate = Signal == "Touched" || Signal == "TouchEnded" ? 5.0 : 1.0;
			return Out;
		}

		int LineOf(const AstNode *N) { return int(N->location.begin.line) + 1; }

		bool IsClock(const std::string &Path) { return Path == "os.clock" || Path == "os.time" || Path == "tick" || Path == "time"; }

		std::string FileName(const std::string &Path) {
			std::filesystem::path P = std::filesystem::u8path(Path);
			std::string Stem = P.stem().u8string();
			for (const char *Suffix : {".server", ".client"})
				if (size_t At = Stem.rfind(Suffix); At != std::string::npos && At + std::string(Suffix).size() == Stem.size()) Stem.resize(At);
			return Stem == "init" ? P.parent_path().filename().u8string() : Stem;
		}
	} // namespace

	//===--------------------------------------------------------------------===//
	// Reading the tree
	//===--------------------------------------------------------------------===//

	bool IsFrameSignal(const std::string &Name) { return FrameSignals.count(Name) > 0; }

	bool IsLoop(const Syntax &S, int I) { return S.as<AstStatFor>(I) || S.as<AstStatForIn>(I) || S.as<AstStatWhile>(I) || S.as<AstStatRepeat>(I); }

	int BodyOf(const Syntax &S, int Loop) {
		if (auto *L = S.as<AstStatFor>(Loop)) return S.indexOf(L->body);
		if (auto *L = S.as<AstStatForIn>(Loop)) return S.indexOf(L->body);
		return Loop;
	}

	int LoopAround(const Syntax &S, int I) {
		for (int P = S.parent(I); P >= 0 && !S.as<AstExprFunction>(P); P = S.parent(P))
			if (IsLoop(S, P) && S.contains(BodyOf(S, P), I)) return P;
		return -1;
	}

	std::string MethodOf(AstExprCall *C) {
		auto *Method = C->self ? C->func->as<AstExprIndexName>() : nullptr;
		return Method ? Method->index.value : std::string();
	}

	std::string StringOf(const Syntax &S, AstExpr *E) {
		E = withoutParentheses(E);
		if (auto *Text = E->as<AstExprConstantString>()) return std::string(Text->value.data, Text->value.size);
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = S.binding(L->local);
			if (B.initial && B.writes.empty() && B.initial->is<AstExprConstantString>()) return StringOf(S, B.initial);
		}
		return {};
	}

	double ConstantNumber(const Syntax &S, AstExpr *E, double Fallback) {
		E = withoutParentheses(E);
		if (auto *N = E->as<AstExprConstantNumber>()) return N->value;
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = S.binding(L->local);
			return B.initial && B.writes.empty() && !B.isCounter ? ConstantNumber(S, B.initial, Fallback) : Fallback;
		}
		if (auto *U = E->as<AstExprUnary>(); U && U->op == AstExprUnary::Op::Minus) return -ConstantNumber(S, U->expr, -Fallback);
		if (auto *B = E->as<AstExprBinary>()) {
			double Left = ConstantNumber(S, B->left, NAN), Right = ConstantNumber(S, B->right, NAN);
			double Out = B->op == AstExprBinary::Add ? Left + Right : B->op == AstExprBinary::Sub ? Left - Right : B->op == AstExprBinary::Mul ? Left * Right : B->op == AstExprBinary::Div ? Left / Right : NAN;
			return Out == Out ? Out : Fallback;
		}
		return Fallback;
	}

	double WaitOf(const Syntax &S, int Loop) {
		double Total = -1.0;
		for (int I = BodyOf(S, Loop); I < S.last(Loop); ++I) {
			auto *C = S.as<AstExprCall>(I);
			if (!C) continue;

			bool IsDirect = true;
			for (int P = S.parent(I); P != Loop && IsDirect; P = S.parent(P))
				IsDirect = !S.as<AstStatIf>(P) && !S.as<AstExprFunction>(P) && !IsLoop(S, P);
			if (!IsDirect) continue;

			std::string Path = S.calledBuiltin(C), Method = MethodOf(C);
			double Wait = -1.0;
			if (Path == "task.wait" || Path == "wait") {
				Wait = C->args.size ? std::max(ConstantNumber(S, C->args.data[0], 1.0), 1.0 / FrameRate) : 1.0 / FrameRate;
			} else if (Method == "Wait" || Method == "wait") {
				auto *Signal = withoutParentheses(C->func->as<AstExprIndexName>()->expr)->as<AstExprIndexName>();
				Wait = Signal && IsFrameSignal(Signal->index.value) ? 1.0 / FrameRate : 1.0;
			} else if (RobloxApi::Get().Yields(Method) && Method != "WaitForChild") {
				Wait = 0.1;
			}
			if (Wait >= 0) Total = std::max(Total, 0.0) + Wait;
		}
		return Total;
	}

	double TurnsOf(const Syntax &S, int Loop, double Unknown) {
		if (auto *L = S.as<AstStatFor>(Loop)) {
			double From = ConstantNumber(S, L->from, NAN), To = ConstantNumber(S, L->to, NAN), Step = L->step ? ConstantNumber(S, L->step, NAN) : 1.0;
			double Turns = (To - From) / Step;
			return Turns == Turns && Turns < 1e12 ? std::max(std::floor(Turns) + 1.0, 0.0) : Unknown;
		}
		auto *L = S.as<AstStatForIn>(Loop);
		AstExpr *Walked = L && L->values.size ? withoutParentheses(L->values.data[0]) : nullptr;
		if (auto *C = Walked ? Walked->as<AstExprCall>() : nullptr) Walked = !C->self && C->args.size ? withoutParentheses(C->args.data[0]) : nullptr;
		if (auto *T = Walked ? Walked->as<AstExprLocal>() : nullptr) Walked = S.binding(T->local).writes.empty() ? S.binding(T->local).initial : nullptr;
		auto *Table = Walked ? Walked->as<AstExprTable>() : nullptr;
		return Table && Table->items.size ? double(Table->items.size) : Unknown;
	}

	//===--------------------------------------------------------------------===//
	// Building the project
	//===--------------------------------------------------------------------===//

	Project::Project(const std::vector<SourceText> &Files, double ItemsPerLoop) : Items(ItemsPerLoop) {
		for (const SourceText &File : Files) {
			Module M;
			M.Path = File.Path;
			M.Name = FileName(File.Path);
			M.Code = std::make_unique<Syntax>(File.Text);
			auto [It, IsNew] = ModuleNamed.emplace(M.Name, int(Modules.size()));
			if (!IsNew) It->second = -1;
			Modules.push_back(std::move(M));
		}
		for (int File = 0; File < int(Modules.size()); ++File)
			if (!Modules[size_t(File)].Code->failed()) FindFunctions(File);
		for (int File = 0; File < int(Modules.size()); ++File)
			if (!Modules[size_t(File)].Code->failed()) FindCalls(File);
		Spread();
	}

	void Project::FindFunctions(int File) {
		Module &M = Modules[size_t(File)];
		const Syntax &S = *M.Code;

		auto Add = [&](int Node, std::string Name, const AstLocal *Owner) {
			M.FunctionAt[Node] = int(Functions.size());
			FunctionInfo F;
			F.File = File;
			F.Node = Node;
			F.Name = std::move(Name);
			F.Owner = Owner;
			Functions.push_back(std::move(F));
		};

		Add(-1, M.Name, nullptr);
		Functions.back().Base.From = Trigger::Load;

		for (int I = 0; I < S.size(); ++I) {
			auto *F = S.as<AstExprFunction>(I);
			if (!F) continue;

			int Up = S.parent(I);
			std::string Name, Field;
			const AstLocal *Owner = nullptr;
			if (auto *D = S.as<AstStatFunction>(Up)) {
				Name = S.text(D->name);
				if (auto *Index = D->name->as<AstExprIndexName>()) {
					Field = Index->index.value;
					if (auto *L = Index->expr->as<AstExprLocal>()) Owner = L->local;
				}
			} else if (auto *D = S.as<AstStatLocalFunction>(Up)) {
				Name = D->name->name.value;
			} else if (auto *D = S.as<AstStatLocal>(Up)) {
				for (size_t V = 0; V < D->vars.size && V < D->values.size; ++V)
					if (D->values.data[V] == F) Name = D->vars.data[V]->name.value;
			} else if (auto *D = S.as<AstStatAssign>(Up)) {
				for (size_t V = 0; V < D->vars.size && V < D->values.size; ++V)
					if (D->values.data[V] == F) {
						Name = S.text(D->vars.data[V]);
						if (auto *Index = D->vars.data[V]->as<AstExprIndexName>()) Field = Index->index.value;
					}
			} else if (auto *T = S.as<AstExprTable>(Up)) {
				for (const AstExprTable::Item &Item : T->items)
					if (Item.value == F && Item.key) Name = Field = StringOf(S, Item.key);
			}
			if (!Field.empty()) {
				M.Named[Field].push_back(int(Functions.size()));
				Anywhere[Field].push_back(int(Functions.size()));
			}
			Add(I, Name.empty() ? "the function at line " + std::to_string(LineOf(F)) : Name, Owner);
		}
	}

	int Project::RequiredBy(int File, AstExpr *E) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		E = withoutParentheses(E);
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = S.binding(L->local);
			return B.initial && B.writes.empty() ? RequiredBy(File, B.initial) : -1;
		}
		if (auto *T = E->as<AstExprTypeAssertion>()) return RequiredBy(File, T->expr);
		auto *C = E->as<AstExprCall>();
		if (!C || C->args.size != 1 || S.calledBuiltin(C) != "require") return -1;

		AstExpr *Target = withoutParentheses(C->args.data[0]);
		std::string Name;
		if (auto *Index = Target->as<AstExprIndexName>())
			Name = Index->index.value;
		else if (auto *Wait = Target->as<AstExprCall>(); Wait && Wait->args.size)
			Name = StringOf(S, Wait->args.data[0]);
		else if (std::string Text = StringOf(S, Target); !Text.empty())
			Name = Text.substr(Text.find_last_of('/') + 1);
		auto It = ModuleNamed.find(Name);
		return It == ModuleNamed.end() ? -1 : It->second;
	}

	int Project::Resolve(int File, AstExpr *E) const {
		const Module &M = Modules[size_t(File)];
		const Syntax &S = *M.Code;
		E = withoutParentheses(E);
		if (E->is<AstExprFunction>()) return M.FunctionAt.at(S.indexOf(E));
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = S.binding(L->local);
			if (B.initial && B.writes.empty()) return B.initial->is<AstExprFunction>() || B.initial->is<AstExprLocal>() ? Resolve(File, B.initial) : -1;
			if (B.writes.size() != 1) return -1;
			int Statement = S.parent(B.writes[0]);
			if (auto *D = S.as<AstStatFunction>(Statement)) return M.FunctionAt.at(S.indexOf(D->func));
			if (auto *D = S.as<AstStatAssign>(Statement); D && D->values.size == 1 && D->values.data[0]->is<AstExprFunction>()) return Resolve(File, D->values.data[0]);
			return -1;
		}
		auto *Index = E->as<AstExprIndexName>();
		if (!Index) return -1;

		std::string Name = Index->index.value;
		if (int Required = RequiredBy(File, Index->expr); Required >= 0) {
			const auto &Named = Modules[size_t(Required)].Named;
			auto It = Named.find(Name);
			return It == Named.end() ? -1 : It->second.front();
		}
		if (!S.globalPath(E).empty()) return -1;

		auto *Base = withoutParentheses(Index->expr)->as<AstExprLocal>();
		bool IsOwnMethod = Index->op == ':' && !RobloxApi::Get().IsMethod(Name);
		if (auto It = M.Named.find(Name); It != M.Named.end()) {
			for (int Candidate : It->second)
				if (Base && Functions[size_t(Candidate)].Owner == Base->local) return Candidate;
			if (It->second.size() == 1 && IsOwnMethod) return It->second.front();
		}
		auto It = Anywhere.find(Name);
		return It != Anywhere.end() && It->second.size() == 1 && IsOwnMethod ? It->second.front() : -1;
	}

	std::string Project::SignalOf(int File, AstExpr *E) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		E = withoutParentheses(E);
		if (auto *Index = E->as<AstExprIndexName>()) return Index->index.value;
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = S.binding(L->local);
			return B.initial && B.writes.empty() ? SignalOf(File, B.initial) : L->local->name.value;
		}
		if (auto *C = E->as<AstExprCall>())
			if (MethodOf(C) == "GetPropertyChangedSignal" && C->args.size) return "Property:" + StringOf(S, C->args.data[0]);
		return {};
	}

	std::string Project::ClassOf(int File, AstExpr *E) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		const RobloxApi &Api = RobloxApi::Get();
		E = withoutParentheses(E);

		auto Annotated = [&](AstType *T) -> std::string {
			auto *Reference = T ? T->as<AstTypeReference>() : nullptr;
			return Reference && !Reference->prefix && Api.IsClass(Reference->name.value) ? Reference->name.value : std::string();
		};

		if (auto *G = E->as<AstExprGlobal>()) return G->name == "workspace" ? "Workspace" : G->name == "game" ? "DataModel" : G->name == "script" ? "LuaSourceContainer" : "";
		if (auto *T = E->as<AstExprTypeAssertion>()) {
			std::string Class = Annotated(T->annotation);
			return Class.empty() ? ClassOf(File, T->expr) : Class;
		}
		if (auto *L = E->as<AstExprLocal>()) {
			if (L->local->annotation) return Annotated(L->local->annotation);
			const Binding &B = S.binding(L->local);
			if (!B.writes.empty()) return {};
			if (B.initial) return ClassOf(File, B.initial);
			auto *F = S.as<AstExprFunction>(B.declaration);
			auto *Connected = F ? S.as<AstExprCall>(S.parent(B.declaration)) : nullptr;
			if (!Connected || !Connected->self || !F->args.size || F->args.data[0] != L->local) return {};
			std::string Signal = SignalOf(File, Connected->func->as<AstExprIndexName>()->expr);
			return Signal == "PlayerAdded" || Signal == "PlayerRemoving" || Signal == "OnServerEvent" ? "Player" : Signal == "CharacterAdded" || Signal == "CharacterRemoving" ? "Model" : "";
		}
		if (auto *Index = E->as<AstExprIndexName>()) {
			std::string Name = Index->index.value, Base = ClassOf(File, Index->expr);
			if (Base == "DataModel" && Api.IsClass(Name)) return Name;
			if (Base == "Workspace" && Name == "CurrentCamera") return "Camera";
			if (Base == "Players" && Name == "LocalPlayer") return "Player";
			if (Base == "Player" && Name == "Character") return "Model";
			return Name == "PrimaryPart" && !Base.empty() ? "BasePart" : "";
		}
		if (auto *C = E->as<AstExprCall>()) {
			std::string Method = MethodOf(C), Named = C->args.size ? StringOf(S, C->args.data[0]) : std::string();
			if (S.calledBuiltin(C) == "Instance.new" || Method == "GetService" || Method == "FindFirstChildOfClass" || Method == "FindFirstChildWhichIsA" || Method == "FindFirstAncestorOfClass" || Method == "FindFirstAncestorWhichIsA")
				return Api.IsClass(Named) ? Named : "";
			if (Method == "GetPlayerFromCharacter") return "Player";
			if (Method == "Clone") return ClassOf(File, C->func->as<AstExprIndexName>()->expr);
		}
		return {};
	}

	//===--------------------------------------------------------------------===//
	// Who calls whom
	//===--------------------------------------------------------------------===//

	void Project::Connect(int File, int Node, AstExpr *Handler, const std::string &Signal) {
		const Syntax &S = *Modules[size_t(File)].Code;
		int Target = Resolve(File, Handler);
		if (Target < 0) return;

		FunctionInfo &F = Functions[size_t(Target)];
		Heat New = HeatOf(Signal);
		std::string Name = Signal.rfind("Property:", 0) == 0 ? Signal.substr(9) + " changed" : Signal.empty() ? "a signal" : Signal;
		New.Path = Name + " at line " + std::to_string(LineOf(S.node(Node)));
		for (int Loop = LoopAround(S, Node); Loop >= 0; Loop = LoopAround(S, Loop)) {
			double Turns = TurnsOf(S, Loop, Items);
			New.Turns *= WaitOf(S, Loop) < 0 ? Turns : 1.0;
			New.OpenLoops += WaitOf(S, Loop) < 0 && Turns == Items;
		}
		F.IsHandler = true;
		if (F.IsReached && New.PerSecond() <= F.Base.PerSecond()) return;
		F.IsReached = true;
		F.Base = New;
	}

	void Project::FindCalls(int File) {
		const Syntax &S = *Modules[size_t(File)].Code;
		auto Call = [&](int Node, int Target, double Turns) {
			int Function = S.functionOf(Node);
			if (Target >= 0) Edges[Modules[size_t(File)].FunctionAt.at(Function)].push_back({File, Node, Target, Turns});
		};

		for (int I = 0; I < S.size(); ++I) {
			if (auto *A = S.as<AstStatAssign>(I)) {
				for (size_t V = 0; V < A->vars.size && V < A->values.size; ++V)
					if (auto *Index = A->vars.data[V]->as<AstExprIndexName>(); Index && RemoteSignals.count(Index->index.value)) Connect(File, I, A->values.data[V], Index->index.value);
				continue;
			}
			auto *C = S.as<AstExprCall>(I);
			if (!C) continue;

			std::string Path = S.calledBuiltin(C), Method = MethodOf(C);
			if (!Runners.count(Path)) Call(I, Resolve(File, C->func), 1.0);

			bool IsConnect = Method == "Connect" || Method == "ConnectParallel" || Method == "Once" || Method == "connect";
			for (size_t A = 0; A < C->args.size; ++A) {
				AstExpr *Argument = withoutParentheses(C->args.data[A]);
				if (IsConnect && A == 0)
					Connect(File, I, Argument, SignalOf(File, C->func->as<AstExprIndexName>()->expr));
				else if (Method == "BindToRenderStep" || Method == "BindToClose" || Method == "BindAction" || Method == "BindActionAtPriority")
					Connect(File, I, Argument, Method);
				else if (Argument->is<AstExprFunction>() || Runners.count(Path) || Path == "table.sort")
					Call(I, Resolve(File, Argument), Path == "table.sort" ? Items * std::max(std::log2(Items), 1.0) : 1.0);
			}
		}
	}

	//===--------------------------------------------------------------------===//
	// How often each place runs
	//===--------------------------------------------------------------------===//

	bool Project::ResetsItself(int File, AstExpr *Condition, int Region, int Function) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		const Effects &Written = S.effects(Region);
		int Root = S.indexOf(Condition);
		for (int I = Root; I < S.last(Root); ++I) {
			if (auto *L = S.as<AstExprLocal>(I)) {
				const Binding &B = S.binding(L->local);
				bool IsOutside = Function < 0 || !S.contains(Function, B.declaration);
				if (IsOutside && Written.locals.count(L->local)) return true;
				if (!IsOutside && B.initial)
					for (int K = S.indexOf(B.initial); K < S.last(S.indexOf(B.initial)); ++K)
						if (auto *C = S.as<AstExprCall>(K); C && IsClock(S.calledBuiltin(C))) return true;
			} else if (auto *Index = S.as<AstExprIndexName>(I)) {
				if (Written.fields.count(Index->index.value)) return true;
			} else if (auto *Entry = S.as<AstExprIndexExpr>(I)) {
				if (Written.tables.count(S.canonical(Entry->expr))) return true;
			} else if (auto *C = S.as<AstExprCall>(I)) {
				if (IsClock(S.calledBuiltin(C))) return true;
			} else if (auto *B = S.as<AstExprBinary>(I)) {
				if (B->op == AstExprBinary::Mod) return true;
			}
		}
		return false;
	}

	bool Project::IsGuardedAt(int File, int Node, int Function) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		for (int I = Node, Up = S.parent(I); Up > Function && Up >= 0; I = Up, Up = S.parent(Up)) {
			if (auto *If = S.as<AstStatIf>(Up); If && S.indexOf(If->condition) != I && ResetsItself(File, If->condition, I, Function)) return true;
			auto *Block = S.as<AstStatBlock>(Up);
			if (!Block) continue;
			for (AstStat *Statement : Block->body) {
				if (S.indexOf(Statement) >= I) break;
				auto *If = Statement->as<AstStatIf>();
				if (!If || If->elsebody || !If->thenbody->body.size) continue;
				AstStat *Last = If->thenbody->body.data[If->thenbody->body.size - 1];
				if ((Last->is<AstStatReturn>() || Last->is<AstStatContinue>()) && ResetsItself(File, If->condition, Up, Function)) return true;
			}
		}
		return false;
	}

	Heat Project::Within(int File, int Node, Heat Base) const {
		const Syntax &S = *Modules[size_t(File)].Code;
		int Function = S.functionOf(Node);
		Heat Out = Base;
		bool IsFiltered = false;
		for (int I = Node, Up = S.parent(I); Up > Function && Up >= 0; I = Up, Up = S.parent(Up)) {
			if (S.as<AstStatIf>(Up) || S.as<AstExprIfElse>(Up)) IsFiltered = true;
			if (!IsLoop(S, Up) || !S.contains(BodyOf(S, Up), Node)) continue;

			double Wait = WaitOf(S, Up);
			if (Wait < 0) {
				double Turns = TurnsOf(S, Up, Items);
				Out.Turns = std::min(Out.Turns * Turns, MostTurns);
				Out.OpenLoops += Turns == Items;
				IsFiltered = false;
			} else if (S.as<AstStatWhile>(Up) || S.as<AstStatRepeat>(Up)) {
				Out.Turns /= Base.Turns;
				Out.OpenLoops -= Base.OpenLoops;
				Out.From = Trigger::Timer;
				Out.Rate = std::min(1.0 / std::max(Wait, 1e-3), FrameRate);
				Out.Path = "the waiting loop at line " + std::to_string(LineOf(S.node(Up)));
				break;
			}
		}
		Out.IsConditional = Out.IsConditional || IsFiltered;
		if (IsGuardedAt(File, Node, Function)) {
			Out.IsGuarded = true;
			Out.Rate *= GuardedShare;
		}
		return Out;
	}

	const FunctionInfo &Project::FunctionOf(int File, int Node) const {
		const Module &M = Modules[size_t(File)];
		return Functions[size_t(M.FunctionAt.at(M.Code->functionOf(Node)))];
	}

	Heat Project::PlaceOf(int File, int Node) const { return Within(File, Node, FunctionOf(File, Node).Base); }

	void Project::Spread() {
		using Entry = std::pair<std::pair<double, Trigger>, int>;
		std::vector<bool> IsDone(Functions.size());
		std::priority_queue<Entry> Waiting;
		auto Push = [&](int F) {
			const Heat &Base = Functions[size_t(F)].Base;
			Waiting.push({{Base.PerSecond(), Base.From}, F});
		};
		for (size_t F = 0; F < Functions.size(); ++F)
			if (Functions[F].IsReached || Functions[F].Node < 0) Push(int(F));

		auto Run = [&] {
			while (!Waiting.empty()) {
				int Caller = Waiting.top().second;
				Waiting.pop();
				if (IsDone[size_t(Caller)]) continue;
				IsDone[size_t(Caller)] = true;
				Functions[size_t(Caller)].IsReached = true;

				for (const Edge &E : Edges[Caller]) {
					if (IsDone[size_t(E.Target)]) continue;
					FunctionInfo &Target = Functions[size_t(E.Target)];
					Heat New = Within(E.File, E.Node, Functions[size_t(Caller)].Base);
					New.Turns = std::min(New.Turns * E.Turns, MostTurns);
					New.OpenLoops += E.Turns > 1.0;
					bool IsNamed = Target.Name.rfind("the function", 0) != 0;
					if (IsNamed && !New.Path.empty()) New.Path += " > " + Target.Name;
					bool IsHotter = std::make_pair(New.PerSecond(), New.From) > std::make_pair(Target.Base.PerSecond(), Target.Base.From);
					if (Target.IsReached && !IsHotter) continue;
					Target.IsReached = true;
					Target.Base = New;
					Push(E.Target);
				}
			}
		};
		Run();
		std::set<int> Called;
		for (const auto &[Caller, List] : Edges)
			for (const Edge &E : List)
				if (E.Target != Caller) Called.insert(E.Target);
		for (bool OnlyRoots : {true, false})
			for (size_t F = 0; F < Functions.size(); ++F)
				if (!IsDone[F] && (!OnlyRoots || !Called.count(int(F)))) {
					Push(int(F));
					Run();
				}
	}
} // namespace lms
