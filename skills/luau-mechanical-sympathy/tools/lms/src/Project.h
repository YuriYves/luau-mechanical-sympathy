#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Syntax.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <map>
#include <memory>
#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	enum class Trigger { Unknown, Load, Player, Event, Remote, Timer, Frequent, Frame };

	struct Heat {
		Trigger From = Trigger::Unknown;
		double Rate = 0.0;
		double Turns = 1.0;
		int OpenLoops = 0;
		bool IsConditional = false;
		bool IsGuarded = false;
		std::string Path;

		bool IsHot() const { return Rate >= 20.0; }
		bool Repeats() const { return From > Trigger::Load; }
		double PerSecond() const { return Rate * Turns; }
	};

	struct SourceText {
		std::string Path;
		std::string Text;
	};

	struct FunctionInfo {
		int File = 0;
		int Node = -1;
		std::string Name;
		const Luau::AstLocal *Owner = nullptr;
		Heat Base;
		bool IsReached = false;
		bool IsHandler = false;
	};

	struct Module {
		std::string Path;
		std::string Name;
		std::unique_ptr<Syntax> Code;
		std::map<int, int> FunctionAt;
		std::map<std::string, std::vector<int>> Named;
	};

	class Project {
	public:
		Project(const std::vector<SourceText> &Files, double Items);

		const std::vector<Module> &GetModules() const { return Modules; }
		const std::vector<FunctionInfo> &GetFunctions() const { return Functions; }
		const FunctionInfo &FunctionOf(int File, int Node) const;

		Heat PlaceOf(int File, int Node) const;
		int Resolve(int File, Luau::AstExpr *E) const;
		bool IsDefined(const std::string &Method) const { return Anywhere.count(Method) > 0; }
		std::string ClassOf(int File, Luau::AstExpr *E) const;
		std::string SignalOf(int File, Luau::AstExpr *E) const;

	private:
		struct Edge {
			int File;
			int Node;
			int Target;
			double Turns;
		};

		double Items;
		std::vector<Module> Modules;
		std::vector<FunctionInfo> Functions;
		std::map<std::string, int> ModuleNamed;
		std::map<std::string, std::vector<int>> Anywhere;
		std::map<int, std::vector<Edge>> Edges;

		void FindFunctions(int File);
		void FindCalls(int File);
		void Connect(int File, int Node, Luau::AstExpr *Handler, const std::string &Signal);
		void Spread();
		int RequiredBy(int File, Luau::AstExpr *E) const;
		Heat Within(int File, int Node, Heat Base) const;
		bool IsGuardedAt(int File, int Node, int Function) const;
		bool ResetsItself(int File, Luau::AstExpr *Condition, int Region, int Function) const;
	};

	bool IsLoop(const Syntax &S, int I);
	int BodyOf(const Syntax &S, int Loop);
	int LoopAround(const Syntax &S, int I);
	double ConstantNumber(const Syntax &S, Luau::AstExpr *E, double Fallback);
	double WaitOf(const Syntax &S, int Loop);
	double TurnsOf(const Syntax &S, int Loop, double Unknown);
	std::string MethodOf(Luau::AstExprCall *C);
	std::string StringOf(const Syntax &S, Luau::AstExpr *E);
	bool IsFrameSignal(const std::string &Name);
} // namespace lms
