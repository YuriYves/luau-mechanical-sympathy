//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Syntax.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <cmath>

//===----------------------------------------------------------------------===//
// Namespace
//===----------------------------------------------------------------------===//

using namespace Luau;

namespace lms {
	namespace {
		bool startsWith(const std::string &S, std::string_view Prefix) { return S.compare(0, Prefix.size(), Prefix) == 0; }
		bool isPureBuiltin(const std::string &Path) {
			static const std::set<std::string> Others = {"string.byte", "string.sub", "string.len", "string.char", "string.rep", "string.upper", "string.lower", "string.format", "type",
				"typeof", "Vector3.new", "Vector2.new", "CFrame.new", "CFrame.Angles", "CFrame.fromEulerAnglesXYZ", "CFrame.fromEulerAnglesYXZ", "CFrame.fromOrientation",
				"CFrame.fromAxisAngle", "CFrame.lookAt", "Color3.new", "Color3.fromRGB", "Color3.fromHSV", "Color3.fromHex", "UDim.new", "UDim2.new", "UDim2.fromScale",
				"UDim2.fromOffset", "TweenInfo.new", "NumberRange.new"};
			if (startsWith(Path, "math."))
				return Path != "math.random" && Path != "math.randomseed";
			return startsWith(Path, "bit32.") || startsWith(Path, "vector.") || Others.count(Path) > 0;
		}
		bool isHarmlessBuiltin(const std::string &Path) {
			static const std::set<std::string> Others = {"print", "warn", "tostring", "tonumber", "select", "rawlen", "rawequal", "rawget", "table.create", "table.concat", "table.find", "table.clone", "table.pack", "table.unpack", "table.freeze", "unpack", "Instance.new", "Random.new", "error", "assert", "tick", "time"};
			return isPureBuiltin(Path) || startsWith(Path, "string.") || startsWith(Path, "buffer.") || startsWith(Path, "os.") || startsWith(Path, "utf8.") || Path == "math.random" || Path == "math.randomseed" || Others.count(Path) > 0;
		}
		bool isTableWriter(const std::string &Path) { return Path == "table.insert" || Path == "table.remove" || Path == "table.sort" || Path == "table.clear" || Path == "table.move" || Path == "rawset"; }
		bool isArithmetic(AstExprBinary::Op Op) { return Op <= AstExprBinary::Pow; }
		bool isComparison(AstExprBinary::Op Op) { return Op >= AstExprBinary::CompareNe && Op <= AstExprBinary::CompareGe; }
		bool isNamedType(AstType *T, const char *Name) {
			auto *Reference = T ? T->as<AstTypeReference>() : nullptr;
			return Reference && !Reference->prefix && Reference->name == Name;
		}
	} // namespace

	AstExpr *withoutParentheses(AstExpr *E) {
		while (auto *Group = E->as<AstExprGroup>()) E = Group->expr;
		return E;
	}
	
	std::string engineRead(AstExprCall *C) {
		static const std::set<std::string> Names = {"FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA", "FindFirstAncestor", "FindFirstAncestorOfClass",
			"FindFirstAncestorWhichIsA", "GetAttribute", "GetService", "IsA", "IsDescendantOf", "IsAncestorOf", "HasTag", "GetPivot"};
		auto *Method = C->self ? C->func->as<AstExprIndexName>() : nullptr;
		return Method && Names.count(Method->index.value) ? Method->index.value : "";
	}

	const double *numberValue(AstExpr *E) {
		auto *Number = withoutParentheses(E)->as<AstExprConstantNumber>();
		return Number ? &Number->value : nullptr;
	}
	
	bool isLibrary(const std::string &Global) {
		static const std::set<std::string> Names = {"math", "string", "table", "bit32", "vector", "buffer", "os", "task", "utf8", "debug", "coroutine", "Enum", "Vector3", "Vector2", "CFrame", "Color3", "UDim", "UDim2", "Instance", "Random", "TweenInfo", "RaycastParams", "OverlapParams", "NumberRange", "NumberSequence", "ColorSequence", "BrickColor", "Region3", "Ray", "DateTime", "Font", "Vector3int16", "Rect", "PhysicalProperties"};
		return Names.count(Global) > 0;
	}
	
	Syntax::Syntax(const std::string &Text) : Source(Text), Names(Memory), Parsed(Parser::parse(Source.c_str(), Source.size(), Names, Memory)) {
		Lines.push_back(0);
		for (size_t I = 0; I < Source.size(); ++I)
			if (Source[I] == '\n')
				Lines.push_back(I + 1);
		if (failed())
			return;
		Parsed.root->visit(this);
		for (int I : Open)
			Ends[size_t(I)] = size();
		bind();
	}

	bool Syntax::visit(AstNode *N) {
		while (!Open.empty() && !Nodes[size_t(Open.back())]->location.encloses(N->location)) {
			Ends[size_t(Open.back())] = size();
			Open.pop_back();
		}
		Indices[N] = size();
		Parents.push_back(Open.empty() ? -1 : Open.back());
		Open.push_back(size());
		Nodes.push_back(N);
		Ends.push_back(0);
		return true;
	}

	void Syntax::bind() {
		auto Declare = [&](const AstLocal *L, int At) -> Binding & {
			Binding &B = Bindings[L];
			B.declaration = At;
			return B;
		};
		for (int I = 0; I < size(); ++I) {
			if (auto *S = as<AstStatLocal>(I)) {
				for (size_t V = 0; V < S->vars.size; ++V) {
					Binding &B = Declare(S->vars.data[V], I);
					if (V < S->values.size && (V + 1 < S->values.size || S->vars.size == S->values.size))
						B.initial = S->values.data[V];
				}
			} else if (auto *S = as<AstStatFor>(I)) {
				Declare(S->var, I).isCounter = true;
			} else if (auto *S = as<AstStatForIn>(I)) {
				for (AstLocal *L : S->vars)
					Declare(L, I);
			} else if (auto *S = as<AstStatLocalFunction>(I)) {
				Declare(S->name, I).initial = S->func;
			} else if (auto *F = as<AstExprFunction>(I)) {
				if (F->self)
					Declare(F->self, I);
				for (AstLocal *L : F->args)
					Declare(L, I);
			} else if (auto *S = as<AstStatAssign>(I)) {
				for (AstExpr *Target : S->vars)
					Targets.insert(indexOf(Target));
			} else if (auto *S = as<AstStatCompoundAssign>(I)) {
				Targets.insert(indexOf(S->var));
			} else if (auto *S = as<AstStatFunction>(I)) {
				Targets.insert(indexOf(S->name));
			}
		}
		for (int I = 0; I < size(); ++I)
			if (auto *L = as<AstExprLocal>(I)) {
				Binding &B = Bindings[L->local];
				(isTarget(I) ? B.writes : B.reads).push_back(I);
			}
	}

	int Syntax::functionOf(int I) const {
		for (int P = parent(I); P >= 0; P = parent(P))
			if (node(P)->is<AstExprFunction>())
				return P;
		return -1;
	}

	int Syntax::statementOf(int I) const {
		for (; I > 0; I = parent(I))
			if (node(parent(I))->is<AstStatBlock>())
				return I;
		return -1;
	}

	int Syntax::blockOf(int Statement) const { return Statement > 0 ? parent(Statement) : -1; }

	std::string Syntax::globalPath(AstExpr *E) const {
		E = withoutParentheses(E);
		if (auto *G = E->as<AstExprGlobal>())
			return G->name.value;
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = binding(L->local);
			return B.initial && B.writes.empty() && !B.initial->is<AstExprLocal>() ? globalPath(B.initial) : std::string();
		}
		if (auto *I = E->as<AstExprIndexName>())
			if (auto *G = I->expr->as<AstExprGlobal>(); G && I->op == '.' && isLibrary(G->name.value))
				return std::string(G->name.value) + "." + I->index.value;
		return {};
	}

	std::string Syntax::canonical(AstExpr *E) const {
		E = withoutParentheses(E);
		auto Wrap = [&](const std::string &Open, AstExpr *Inner, const std::string &Close) {
			std::string Text = canonical(Inner);
			return Text.empty() ? Text : Open + Text + Close;
		};
		if (auto *L = E->as<AstExprLocal>())
			return std::string(L->local->name.value) + "@" + std::to_string(reinterpret_cast<uintptr_t>(L->local));
		if (auto *G = E->as<AstExprGlobal>())
			return G->name.value;
		if (E->is<AstExprConstantNil>() || E->is<AstExprConstantBool>() || E->is<AstExprConstantNumber>() || E->is<AstExprConstantString>())
			return text(E);
		if (auto *I = E->as<AstExprIndexName>())
			return I->op == '.' ? Wrap("", I->expr, std::string(".") + I->index.value) : std::string();
		if (auto *I = E->as<AstExprIndexExpr>()) {
			std::string Index = canonical(I->index);
			return Index.empty() ? Index : Wrap("", I->expr, "[" + Index + "]");
		}
		if (auto *U = E->as<AstExprUnary>())
			return Wrap(toString(U->op) + "(", U->expr, ")");
		if (auto *B = E->as<AstExprBinary>()) {
			std::string Right = canonical(B->right);
			return Right.empty() ? Right : Wrap("(", B->left, toString(B->op) + Right + ")");
		}
		if (auto *A = E->as<AstExprTypeAssertion>())
			return canonical(A->expr);
		if (auto *C = E->as<AstExprCall>()) {
			std::string Path = calledBuiltin(C), Read = engineRead(C);
			if (!isPureBuiltin(Path) && Read.empty())
				return {};
			if (!Read.empty()) {
				Path = canonical(C->func->as<AstExprIndexName>()->expr);
				if (Path.empty())
					return {};
				Path += ":" + Read;
			}
			std::string Out = Path + "(";
			for (AstExpr *Argument : C->args) {
				std::string Text = canonical(Argument);
				if (Text.empty())
					return {};
				Out += Text + ",";
			}
			return Out + ")";
		}
		return isConstantLookup(E) ? text(E) : std::string();
	}

	bool Syntax::isNumberLocal(const AstLocal *L) const {
		if (L->annotation)
			return isNamedType(L->annotation, "number");
		const Binding &B = binding(L);
		if (B.isCounter)
			return true;
		if (auto Known = Numbers.find(L); Known != Numbers.end())
			return Known->second;
		Numbers[L] = true;
		bool Ok = B.initial && isNumber(B.initial);
		for (size_t W = 0; Ok && W < B.writes.size(); ++W) {
			AstNode *Statement = node(parent(B.writes[W]));
			if (auto *C = Statement->as<AstStatCompoundAssign>()) {
				Ok = isArithmetic(C->op) && isNumber(C->value);
			} else if (auto *A = Statement->as<AstStatAssign>()) {
				Ok = A->vars.size == A->values.size;
				for (size_t V = 0; Ok && V < A->vars.size; ++V)
					if (indexOf(A->vars.data[V]) == B.writes[W])
						Ok = isNumber(A->values.data[V]);
			} else {
				Ok = false;
			}
		}
		if (!Ok)
			Numbers.clear();
		return Numbers[L] = Ok;
	}

	bool Syntax::isNumber(AstExpr *E) const {
		E = withoutParentheses(E);
		if (E->is<AstExprConstantNumber>())
			return true;
		if (auto *L = E->as<AstExprLocal>())
			return isNumberLocal(L->local);
		if (auto *U = E->as<AstExprUnary>())
			return U->op == AstExprUnary::Op::Len || (U->op == AstExprUnary::Op::Minus && isNumber(U->expr));
		if (auto *B = E->as<AstExprBinary>())
			return isArithmetic(B->op) && isNumber(B->left) && isNumber(B->right);
		if (auto *I = E->as<AstExprIfElse>())
			return isNumber(I->trueExpr) && isNumber(I->falseExpr);
		if (auto *A = E->as<AstExprTypeAssertion>())
			return isNamedType(A->annotation, "number");
		if (auto *C = E->as<AstExprCall>()) {
			std::string Path = calledBuiltin(C);
			return (startsWith(Path, "math.") && Path != "math.randomseed" && Path != "math.lerp") || startsWith(Path, "bit32.") || Path == "string.len" || Path == "os.clock" ||
				Path == "vector.dot" || Path == "vector.magnitude" || Path == "vector.angle";
		}
		return false;
	}

	bool Syntax::isString(AstExpr *E) const {
		E = withoutParentheses(E);
		if (E->is<AstExprConstantString>() || E->is<AstExprInterpString>())
			return true;
		if (auto *L = E->as<AstExprLocal>()) {
			if (L->local->annotation)
				return isNamedType(L->local->annotation, "string");
			const Binding &B = binding(L->local);
			return B.initial && B.writes.empty() && isString(B.initial);
		}
		if (auto *A = E->as<AstExprTypeAssertion>())
			return isNamedType(A->annotation, "string");
		if (auto *B = E->as<AstExprBinary>())
			return B->op == AstExprBinary::Concat && (isString(B->left) || isNumber(B->left)) && (isString(B->right) || isNumber(B->right));
		if (auto *C = E->as<AstExprCall>()) {
			static const std::set<std::string> Makers = {"tostring", "string.sub", "string.char", "string.rep", "string.upper", "string.lower", "string.format", "table.concat", "type", "typeof"};
			return Makers.count(calledBuiltin(C)) > 0;
		}
		return false;
	}

	bool Syntax::isNeverNil(AstExpr *E) const {
		E = withoutParentheses(E);
		if (isNumber(E) || isString(E) || E->is<AstExprTable>() || E->is<AstExprFunction>() || E->is<AstExprConstantBool>())
			return true;
		if (auto *U = E->as<AstExprUnary>())
			return U->op != AstExprUnary::Op::Minus || isNeverNil(U->expr);
		// An operator fails on nil and never gives it back, short of a metamethod.
		if (auto *B = E->as<AstExprBinary>())
			return isArithmetic(B->op) || isComparison(B->op) || B->op == AstExprBinary::Concat;
		if (auto *C = E->as<AstExprCall>())
			return calledBuiltin(C).find(".new") != std::string::npos || calledBuiltin(C) == "vector.create" || calledBuiltin(C) == "table.create";
		return false;
	}

	bool Syntax::isConstant(AstExpr *E) const {
		E = withoutParentheses(E);
		if (E->is<AstExprConstantNil>() || E->is<AstExprConstantBool>() || E->is<AstExprConstantNumber>() || E->is<AstExprConstantString>())
			return true;
		if (auto *L = E->as<AstExprLocal>()) {
			const Binding &B = binding(L->local);
			return B.initial && B.writes.empty() && isConstant(B.initial);
		}
		if (auto *U = E->as<AstExprUnary>())
			return isConstant(U->expr);
		if (auto *B = E->as<AstExprBinary>())
			return isConstant(B->left) && isConstant(B->right);
		return false;
	}

	bool Syntax::isConstantLookup(AstExpr *E) const {
		auto *Table = E->as<AstExprTable>();
		if (!Table || Table->items.size == 0)
			return false;
		for (const AstExprTable::Item &Item : Table->items)
			if ((Item.key && !isConstant(Item.key)) || !isConstant(Item.value))
				return false;
		int At = indexOf(E), Up = parent(At);
		while (node(Up)->is<AstExprGroup>())
			At = std::exchange(Up, parent(Up));
		if (auto *Index = as<AstExprIndexExpr>(Up))
			return indexOf(Index->expr) == At && !isTarget(Up);
		if (auto *Call = as<AstExprCall>(Up))
			return calledBuiltin(Call) == "table.find";
		return false;
	}

	const Effects &Syntax::effects(int Root) const {
		auto [It, IsNew] = Cached.try_emplace(Root);
		Effects &Out = It->second;
		if (!IsNew)
			return Out;
		for (int I = Root; I < last(Root); ++I) {
			if (isTarget(I)) {
				AstNode *N = node(I);
				if (auto *L = N->as<AstExprLocal>())
					Out.locals.insert(L->local);
				else if (auto *G = N->as<AstExprGlobal>())
					Out.fields.insert(G->name.value);
				else if (auto *F = N->as<AstExprIndexName>())
					Out.fields.insert(F->index.value);
				else if (auto *T = N->as<AstExprIndexExpr>())
					Out.tables.insert(canonical(T->expr));
			} else if (auto *C = as<AstExprCall>(I)) {
				std::string Path = calledBuiltin(C);
				if (isTableWriter(Path))
					Out.tables.insert(C->args.size ? canonical(C->args.data[Path == "table.move" && C->args.size > 4 ? 4 : 0]) : std::string());
				else if (!isHarmlessBuiltin(Path) && engineRead(C).empty())
					Out.calls = true;
			}
		}
		return Out;
	}

	Stability Syntax::stability(AstExpr *E, const Effects &During) const {
		Stability Out = Stability::Sure;
		int Root = indexOf(E);
		for (int I = Root; I < last(Root); ++I) {
			AstNode *N = node(I);
			AstExpr *Table = nullptr;
			if (auto *L = N->as<AstExprLocal>()) {
				if (During.locals.count(L->local))
					return Stability::Killed;
				if (During.calls)
					for (int W : binding(L->local).writes)
						if (functionOf(W) != functionOf(Root))
							Out = Stability::Assumed;
			} else if (auto *G = N->as<AstExprGlobal>()) {
				if (During.fields.count(G->name.value))
					return Stability::Killed;
				if (During.calls && !isLibrary(G->name.value))
					Out = Stability::Assumed;
			} else if (auto *F = N->as<AstExprIndexName>()) {
				if (During.fields.count(F->index.value))
					return Stability::Killed;
				if (globalPath(F).empty())
					Table = F->expr;
			} else if (auto *T = N->as<AstExprIndexExpr>()) {
				Table = T->expr;
			} else if (auto *U = N->as<AstExprUnary>(); U && U->op == AstExprUnary::Op::Len && !isString(U->expr)) {
				Table = U->expr;
			}
			if (auto *C = N->as<AstExprCall>(); C && C->self)
				Out = Stability::Assumed;
			if (!Table || isConstantLookup(withoutParentheses(Table)))
				continue;
			if (During.tables.count(canonical(Table)) || During.tables.count(""))
				return Stability::Killed;
			// A field of a table is safe from a write to another field, but not from t[k] = v.
			if (During.calls || !During.tables.empty() || (N->is<AstExprIndexExpr>() && !During.fields.empty()))
				Out = Stability::Assumed;
		}
		return Out;
	}
} // namespace lms