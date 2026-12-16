//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#pragma once

#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lms {
	struct Effects {
		std::set<const Luau::AstLocal *> locals;
		std::set<std::string> fields;
		std::set<std::string> tables;
		bool calls = false;
	};

	enum class Stability { Sure, Assumed, Killed };

	struct Binding {
		int declaration = -1;
		Luau::AstExpr *initial = nullptr;
		bool isCounter = false;
		std::vector<int> reads;
		std::vector<int> writes;
	};

	class Syntax : Luau::AstVisitor {
	public:
		explicit Syntax(const std::string &Source);

		bool failed() const { return !Parsed.errors.empty() || !Parsed.root; }
		const std::vector<Luau::ParseError> &errors() const { return Parsed.errors; }
		Luau::AstStatBlock *root() const { return Parsed.root; }

		int size() const { return int(Nodes.size()); }
		Luau::AstNode *node(int I) const { return Nodes[size_t(I)]; }
		template <typename T> T *as(int I) const { return I < 0 ? nullptr : Nodes[size_t(I)]->as<T>(); }
		int parent(int I) const { return Parents[size_t(I)]; }
		int last(int I) const { return Ends[size_t(I)]; }
		int indexOf(const Luau::AstNode *N) const { return Indices.at(N); }
		bool contains(int Outer, int Inner) const { return Outer <= Inner && Inner < last(Outer); }
		bool isTarget(int I) const { return Targets.count(I) > 0; }

		size_t offset(Luau::Position P) const { return Lines[P.line] + P.column; }
		size_t begin(const Luau::AstNode *N) const { return offset(N->location.begin); }
		size_t end(const Luau::AstNode *N) const { return offset(N->location.end); }
		std::string text(const Luau::AstNode *N) const { return Source.substr(begin(N), end(N) - begin(N)); }
		const std::string &source() const { return Source; }

		int functionOf(int I) const;
		int statementOf(int I) const;
		int blockOf(int Statement) const;

		const Binding &binding(const Luau::AstLocal *L) const { return Bindings.at(L); }
		const std::map<const Luau::AstLocal *, Binding> &bindings() const { return Bindings; }

		std::string globalPath(Luau::AstExpr *E) const;
		std::string calledBuiltin(Luau::AstExprCall *C) const { return C->self ? std::string() : globalPath(C->func); }
		std::string canonical(Luau::AstExpr *E) const;

		bool isNumber(Luau::AstExpr *E) const;
		bool isString(Luau::AstExpr *E) const;
		bool isNeverNil(Luau::AstExpr *E) const;
		bool isConstant(Luau::AstExpr *E) const;

		bool isConstantLookup(Luau::AstExpr *E) const;

		const Effects &effects(int I) const;
		Stability stability(Luau::AstExpr *E, const Effects &During) const;

	private:
		std::string Source;
		std::vector<size_t> Lines;
		Luau::Allocator Memory;
		Luau::AstNameTable Names;
		Luau::ParseResult Parsed;
		std::vector<Luau::AstNode *> Nodes;
		std::vector<int> Parents, Ends, Open;
		std::unordered_map<const Luau::AstNode *, int> Indices;
		std::set<int> Targets;
		std::map<const Luau::AstLocal *, Binding> Bindings;
		mutable std::map<int, Effects> Cached;
		mutable std::map<const Luau::AstLocal *, bool> Numbers;

		bool visit(Luau::AstNode *N) override;
		void bind();
		bool isNumberLocal(const Luau::AstLocal *L) const;
	};

	Luau::AstExpr *withoutParentheses(Luau::AstExpr *E);
	std::string engineRead(Luau::AstExprCall *C);
	const double *numberValue(Luau::AstExpr *E);
	bool isLibrary(const std::string &Global);
} // namespace lms