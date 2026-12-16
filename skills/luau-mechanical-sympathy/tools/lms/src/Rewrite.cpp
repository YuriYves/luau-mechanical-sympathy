//===--- Rewrite.cpp - Faster ways to write a piece of Luau -----*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Rewrite.h"

#include "Syntax.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <stdexcept>
#include <utility>

using namespace Luau;

namespace lms {
	namespace {
		/// How tightly an expression holds together, from 0 (if-then-else) to kPrimary.
		constexpr int kPrimary = 100;
		constexpr int kUnary = 8;

		int precedence(AstExprBinary::Op Op) {
			switch (Op) {
			case AstExprBinary::Or: return 1;
			case AstExprBinary::And: return 2;
			case AstExprBinary::Concat: return 5;
			case AstExprBinary::Add:
			case AstExprBinary::Sub: return 6;
			case AstExprBinary::Mul:
			case AstExprBinary::Div:
			case AstExprBinary::FloorDiv:
			case AstExprBinary::Mod: return 7;
			case AstExprBinary::Pow: return 10;
			default: return 3;
			}
		}

		int precedence(AstExpr *E) {
			if (auto *B = E->as<AstExprBinary>())
				return precedence(B->op);
			if (E->is<AstExprUnary>() || E->is<AstExprTypeAssertion>())
				return kUnary;
			return E->is<AstExprIfElse>() ? 0 : kPrimary;
		}

		/// The shortest text that reads back as \p N.
		std::string numberText(double N) {
			char Buffer[40];
			for (int Digits = 1; Digits <= 17; ++Digits) {
				std::snprintf(Buffer, sizeof(Buffer), "%.*g", Digits, N);
				if (std::strtod(Buffer, nullptr) == N)
					break;
			}
			return std::string(Buffer).find("e+") == std::string::npos ? Buffer : std::to_string(int64_t(N));
		}

		bool isPowerOfTwo(double N) {
			int Exponent;
			return N > 0 && std::isfinite(N) && std::frexp(N, &Exponent) == 0.5;
		}

		/// Every word of \p Code that could be a variable: not one right after a single dot.
		void addWords(std::string_view Code, std::set<std::string> &Out) {
			for (size_t I = 0; I < Code.size();) {
				if (!std::isalpha(static_cast<unsigned char>(Code[I])) && Code[I] != '_') {
					++I;
					continue;
				}
				size_t Begin = I;
				while (I < Code.size() && (std::isalnum(static_cast<unsigned char>(Code[I])) || Code[I] == '_'))
					++I;
				bool IsField = Begin > 0 && Code[Begin - 1] == '.' && !(Begin > 1 && Code[Begin - 2] == '.');
				if (!IsField)
					Out.emplace(Code.substr(Begin, I - Begin));
			}
		}

		class Rewriter {
		public:
			Rewriter(const std::string &Source, Level Most, std::string_view Around) : S(Source), Most(Most) {
				Taken = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while",
					"continue", "type", "export", "const", "class", "string", "table", "math", "vector", "buffer", "next", "select", "print", "game", "workspace", "script", "time", "tick", "error"};
				for (int I = 0; I < S.size(); ++I)
					if (auto *G = S.as<AstExprGlobal>(I))
						Taken.insert(G->name.value);
				for (const auto &[L, B] : S.bindings())
					Taken.insert(L->name.value);
				addWords(Around, Taken);
				addWords(Around, Outside);
				IsModuleWithWorkload = !Around.empty() && endsInReturn(Source);
				for (const auto &[L, B] : S.bindings())
					if (std::string_view Name = L->name.value; Name.size() > 1)
						++(std::isupper(static_cast<unsigned char>(Name[0])) ? Capitals : Lowers);
			}

			std::vector<Move> moves() {
				if (S.failed())
					return {};
				for (int I = 0; I < S.size(); ++I) {
					expression(I);
					if (auto *L = S.as<AstStatFor>(I))
						iterateValues(I, L);
					if (auto *L = S.as<AstStatForIn>(I))
						plainIteration(I, L);
					if (isLoop(I))
						hoistFrom(I);
					if (auto *L = S.as<AstStatLocal>(I)) {
						unusedLocal(I, L);
						tableBuiltInLoop(I, L);
						stringBuiltInLoop(I, L);
					}
				}
				repeatedReads();
				constantsOutOfFunctions();
				globalsToLocals();
				return std::move(Out);
			}

		private:
			Syntax S;
			Level Most;
			std::set<std::string> Taken, Outside;
			bool IsModuleWithWorkload = false;
			int Capitals = 0, Lowers = 0;
			std::vector<Move> Out;

			//===------------------------------------------------------------------===//
			// Building moves
			//===------------------------------------------------------------------===//

			int lineOf(int I) const { return int(S.node(I)->location.begin.line) + 1; }

			void addLines(Move &M, int I) const {
				for (unsigned L = S.node(I)->location.begin.line; L <= S.node(I)->location.end.line; ++L)
					if (std::find(M.lines.begin(), M.lines.end(), int(L) + 1) == M.lines.end())
						M.lines.push_back(int(L) + 1);
			}

			/// A move with assumptions is never safe.
			void propose(Move M) {
				if (!M.assumptions.empty() && M.level == Level::Safe)
					M.level = Level::Balanced;
				if (M.level <= Most && !M.edits.empty())
					Out.push_back(std::move(M));
			}

			Move start(const char *Rule, int At, Level L = Level::Safe) const {
				Move M;
				M.rule = Rule;
				M.level = L;
				addLines(M, At);
				return M;
			}

			std::string fresh(std::string Name) const {
				auto First = static_cast<unsigned char>(Name[0]);
				Name[0] = char(Capitals > Lowers ? std::toupper(First) : std::tolower(First));
				if (!Taken.count(Name))
					return Name;
				for (int N = 2;; ++N)
					if (std::string Next = Name + std::to_string(N); !Taken.count(Next))
						return Next;
			}

			/// \p E as an operand that has to hold together at least as tightly as \p Needed.
			std::string operand(AstExpr *E, int Needed) const {
				AstExpr *Inner = withoutParentheses(E);
				return precedence(Inner) >= Needed ? S.text(Inner) : "(" + S.text(Inner) + ")";
			}

			/// Puts \p Text, of precedence \p Holds, where expression \p At is, with the parentheses its place asks for.
			Edit replace(int At, const std::string &Text, int Holds) const {
				int Up = S.parent(At);
				// Parentheses around a call cut it to one value; nothing put here gives more than one.
				if (Holds == kPrimary)
					while (Up >= 0 && S.node(Up)->is<AstExprGroup>())
						At = std::exchange(Up, S.parent(Up));
				bool Wrap = false;
				if (auto *B = S.as<AstExprBinary>(Up)) {
					bool IsRight = S.node(At) == B->right, RightFirst = B->op == AstExprBinary::Pow || B->op == AstExprBinary::Concat;
					Wrap = Holds < precedence(B->op) || (Holds == precedence(B->op) && IsRight != RightFirst);
				} else if (S.as<AstExprUnary>(Up) || S.as<AstExprTypeAssertion>(Up)) {
					Wrap = Holds < kUnary;
				} else if (auto *I = S.as<AstExprIndexName>(Up)) {
					Wrap = Holds < kPrimary && S.node(At) == I->expr;
				} else if (auto *I = S.as<AstExprIndexExpr>(Up)) {
					Wrap = Holds < kPrimary && S.node(At) == I->expr;
				} else if (auto *C = S.as<AstExprCall>(Up)) {
					Wrap = Holds < kPrimary && S.node(At) == C->func;
				}
				return {S.begin(S.node(At)), S.end(S.node(At)), Wrap ? "(" + Text + ")" : Text};
			}

			/// What separates a new statement from statement \p Statement: a line with its indentation, or a semicolon when something else precedes it on its line.
			std::string separator(int Statement) const {
				size_t At = S.begin(S.node(Statement)), Line = At;
				while (Line > 0 && S.source()[Line - 1] != '\n')
					--Line;
				std::string Before = S.source().substr(Line, At - Line);
				return Before.find_first_not_of(" \t") == std::string::npos ? "\n" + Before : "; ";
			}

			Edit before(int Statement, const std::string &Text) const {
				size_t At = S.begin(S.node(Statement));
				return {At, At, Text + separator(Statement)};
			}

			Edit after(int Statement, const std::string &Text) const {
				size_t At = S.end(S.node(Statement));
				return {At, At, separator(Statement) + Text};
			}

			void expressionMove(const char *Rule, int At, const std::string &Text, int Holds, Level L, std::vector<std::string> Assumptions) {
				Move M = start(Rule, At, L);
				M.edits.push_back(replace(At, Text, Holds));
				M.before = S.text(S.node(At));
				M.after = Text;
				M.assumptions = std::move(Assumptions);
				propose(std::move(M));
			}

			/// "`x` is a number", unless the source proves it.
			std::vector<std::string> numbers(std::initializer_list<AstExpr *> List) const {
				std::vector<std::string> Found;
				for (AstExpr *E : List)
					if (!S.isNumber(E))
						Found.push_back("`" + S.text(withoutParentheses(E)) + "` is a number");
				return Found;
			}

			/// The square root of vector.dot(v, v).
			void rootOfDot(int I, AstExpr *Square) {
				auto *Dot = withoutParentheses(Square)->as<AstExprCall>();
				if (!Dot || S.calledBuiltin(Dot) != "vector.dot" || Dot->args.size != 2 || S.canonical(Dot->args.data[0]).empty() || S.canonical(Dot->args.data[0]) != S.canonical(Dot->args.data[1]))
					return;
				expressionMove("vector-function", I, "vector.magnitude(" + S.text(Dot->args.data[0]) + ")", kPrimary, Level::Aggressive, {"32-bit rounding is enough"});
			}

			void addOrder(AstExpr *Low, AstExpr *High, std::vector<std::string> &Assumptions) const {
				const double *A = numberValue(Low), *B = numberValue(High);
				if (!A || !B || *A > *B)
					Assumptions.push_back("`" + S.text(withoutParentheses(Low)) + "` is not above `" + S.text(withoutParentheses(High)) + "`");
			}

			/// math.min(math.max(x, low), high), in any order, is math.clamp.
			bool isNestedLimit(int I, AstExprCall *C, const std::string &Path) {
				for (size_t K = 0; K < 2; ++K) {
					auto *Inner = withoutParentheses(C->args.data[K])->as<AstExprCall>();
					std::string Other = Inner && Inner->args.size == 2 ? S.calledBuiltin(Inner) : "";
					if ((Other != "math.max" && Other != "math.min") || Other == Path)
						continue;
					// Of the inner two, the constant is the limit.
					size_t Limit = S.isConstant(Inner->args.data[0]) ? 0 : 1;
					AstExpr *X = Inner->args.data[1 - Limit], *Near = Inner->args.data[Limit], *Far = C->args.data[1 - K];
					AstExpr *Low = Path == "math.min" ? Near : Far, *High = Path == "math.min" ? Far : Near;
					std::vector<std::string> Assumptions = numbers({X, Low, High});
					addOrder(Low, High, Assumptions);
					if (K != 0 || Limit != 1)
						Assumptions.push_back("`" + S.text(withoutParentheses(X)) + "` is not NaN");
					expressionMove("clamp", I, "math.clamp(" + S.text(withoutParentheses(X)) + ", " + S.text(withoutParentheses(Low)) + ", " + S.text(withoutParentheses(High)) + ")", kPrimary, Level::Safe,
						Assumptions);
					return true;
				}
				return false;
			}

			std::vector<std::string> strings(AstExpr *E) const {
				return S.isString(E) ? std::vector<std::string>() : std::vector<std::string>{"`" + S.text(withoutParentheses(E)) + "` is a string"};
			}

			std::string where(int First, int Last) const {
				int From = lineOf(First), To = int(S.node(Last)->location.end.line) + 1;
				return From == To ? "line " + std::to_string(From) : "lines " + std::to_string(From) + "-" + std::to_string(To);
			}

			//===------------------------------------------------------------------===//
			// Expressions
			//===------------------------------------------------------------------===//

			bool isName(AstExpr *E) const { return withoutParentheses(E)->is<AstExprLocal>(); }
			bool isSimple(AstExpr *E) const { return isName(E) || S.isConstant(E); }

			void expression(int I) {
				if (S.isTarget(I))
					return;
				if (auto *C = S.as<AstExprCall>(I))
					call(I, C);
				else if (auto *B = S.as<AstExprBinary>(I))
					binary(I, B);
				else if (auto *N = S.as<AstExprIndexName>(I))
					member(I, N);
			}

			void call(int I, AstExprCall *C) {
				auto Argument = [&](size_t K) { return C->args.data[K]; };
				size_t Count = C->args.size;
				if (C->self) {
					method(I, C, C->func->as<AstExprIndexName>());
					return;
				}
				std::string Path = S.calledBuiltin(C);
				if (Path == "math.floor" && Count == 1) {
					if (auto *Division = withoutParentheses(Argument(0))->as<AstExprBinary>(); Division && Division->op == AstExprBinary::Div)
						expressionMove("floor-division", I, operand(Division->left, 7) + " // " + operand(Division->right, 8), 7, Level::Safe, numbers({Division->left, Division->right}));
					expressionMove("floor", I, operand(Argument(0), 7) + " // 1", 7, Level::Safe, numbers({Argument(0)}));
				} else if (Path == "math.pow" && Count == 2) {
					expressionMove("power", I, operand(Argument(0), 11) + " ^ " + operand(Argument(1), 10), 10, Level::Safe, numbers({Argument(0), Argument(1)}));
				} else if (Path == "math.sqrt" && Count == 1) {
					// The VM takes the square root itself for a constant power of 0.5.
					expressionMove("power", I, operand(Argument(0), 11) + " ^ 0.5", 10, Level::Safe, numbers({Argument(0)}));
					rootOfDot(I, Argument(0));
				} else if (Path == "math.clamp" && Count == 3 && isSimple(Argument(0)) && isSimple(Argument(1)) && isSimple(Argument(2))) {
					std::string X = S.text(withoutParentheses(Argument(0))), Low = S.text(withoutParentheses(Argument(1))), High = S.text(withoutParentheses(Argument(2)));
					std::vector<std::string> Assumptions = numbers({Argument(0), Argument(1), Argument(2)});
					addOrder(Argument(1), Argument(2), Assumptions);
					expressionMove("clamp", I, "if " + X + " < " + Low + " then " + Low + " elseif " + X + " > " + High + " then " + High + " else " + X, 0, Level::Safe, Assumptions);
				} else if ((Path == "math.max" || Path == "math.min") && Count == 2 && isNestedLimit(I, C, Path)) {
					return;
				} else if ((Path == "math.max" || Path == "math.min") && Count == 2 && isSimple(Argument(0)) && isSimple(Argument(1))) {
					std::string A = S.text(withoutParentheses(Argument(0))), B = S.text(withoutParentheses(Argument(1)));
					expressionMove("min-max", I, "if " + B + (Path == "math.max" ? " > " : " < ") + A + " then " + B + " else " + A, 0, Level::Safe, numbers({Argument(0), Argument(1)}));
				} else if (Path == "bit32.lshift" || Path == "bit32.rshift" || Path == "bit32.band") {
					bits(I, C, Path);
				} else if (Path == "string.len" && Count == 1) {
					expressionMove("length", I, "#" + operand(Argument(0), kUnary), kUnary, Level::Safe, strings(Argument(0)));
				} else if (Path == "tostring" && Count == 1) {
					auto *Joined = S.as<AstExprBinary>(S.parent(I));
					if (Joined && Joined->op == AstExprBinary::Concat) {
						std::vector<std::string> Assumptions;
						if (!S.isNumber(Argument(0)) && !S.isString(Argument(0)))
							Assumptions.push_back("`" + S.text(Argument(0)) + "` is a string or a number");
						expressionMove("concat-number", I, operand(Argument(0), 6), 6, Level::Safe, Assumptions);
					}
				} else if (Path == "Vector3.new" && Count == 3) {
					expressionMove("vector-create", I, "vector.create" + S.text(C).substr(S.text(C->func).size()), kPrimary, Level::Safe, {});
				} else if (Path == "table.insert" && Count == 2 && S.as<AstStatExpr>(S.parent(I)) && isPath(Argument(0))) {
					std::string Table = S.text(Argument(0)), Text = Table + "[#" + Table + " + 1] = " + S.text(Argument(1));
					Move M = start("append", I);
					M.edits.push_back({S.begin(C), S.end(C), Text});
					M.before = S.text(C);
					M.after = Text;
					if (!S.isNeverNil(Argument(1)))
						M.assumptions.push_back("`" + S.text(Argument(1)) + "` is never nil");
					// The length is now read before the value is computed.
					if (const Effects &Value = S.effects(S.indexOf(Argument(1))); Value.calls || !Value.tables.empty())
						M.assumptions.push_back("`" + S.text(Argument(1)) + "` does not append to `" + Table + "`");
					propose(std::move(M));
				}
			}

			void method(int I, AstExprCall *C, AstExprIndexName *Method) {
				if (!Method)
					return;
				std::string Name = Method->index.value, Base = S.text(withoutParentheses(Method->expr)), Arguments;
				if (C->args.size) {
					size_t From = S.begin(C->args.data[0]);
					Arguments = ", " + S.source().substr(From, S.end(C->args.data[C->args.size - 1]) - From);
				}
				if (Name == "len" && C->args.size == 0)
					expressionMove("length", I, "#" + operand(Method->expr, kUnary), kUnary, Level::Safe, strings(Method->expr));
				else if (Name == "byte" || Name == "sub" || Name == "format" || Name == "rep" || Name == "lower" || Name == "upper")
					expressionMove("string-function", I, "string." + Name + "(" + Base + Arguments + ")", kPrimary, Level::Safe, strings(Method->expr));
				else if ((Name == "Dot" || Name == "Cross") && C->args.size == 1)
					expressionMove("vector-function", I, std::string("vector.") + (Name == "Dot" ? "dot" : "cross") + "(" + Base + Arguments + ")", kPrimary, Level::Balanced,
						{"`" + Base + "` is a Vector3"});
			}

			void bits(int I, AstExprCall *C, const std::string &Path) {
				if (C->args.size != 2)
					return;
				AstExpr *X = C->args.data[0];
				const double *K = numberValue(C->args.data[1]);
				if (!K || *K != std::floor(*K) || *K < 0)
					return;
				std::string Range = "`" + S.text(withoutParentheses(X)) + "` is a whole number from 0 to ";
				if (Path == "bit32.band") {
					if (isPowerOfTwo(*K + 1) && *K < 4294967296.0)
						expressionMove("bits-to-arithmetic", I, operand(X, 7) + " % " + numberText(*K + 1), 7, Level::Balanced, {Range + "4294967295"});
				} else if (*K < 32) {
					bool IsLeft = Path == "bit32.lshift";
					expressionMove("bits-to-arithmetic", I, operand(X, 7) + (IsLeft ? " * " : " // ") + numberText(std::ldexp(1, int(*K))), 7, Level::Balanced,
						{Range + numberText(IsLeft ? std::ldexp(1, 32 - int(*K)) - 1 : 4294967295.0)});
				}
			}

			void member(int I, AstExprIndexName *N) {
				std::string Name = N->index.value;
				if ((Name != "Magnitude" && Name != "Unit") || N->op != '.')
					return;
				std::string Base = S.text(withoutParentheses(N->expr));
				expressionMove("vector-function", I, (Name == "Unit" ? "vector.normalize(" : "vector.magnitude(") + Base + ")", kPrimary, Level::Balanced, {"`" + Base + "` is a Vector3"});
			}

			void binary(int I, AstExprBinary *B) {
				const double *K = numberValue(B->right);
				std::string Left = S.text(withoutParentheses(B->left));
				const std::string Rounds = "the last digit may round differently";
				switch (B->op) {
				case AstExprBinary::Div:
					// Multiplying by 1/c is exact when c is a power of two, whose inverse has no rounding.
					if (K && *K != 0 && std::fabs(*K) != 1 && !S.isConstant(B->left)) {
						if (isPowerOfTwo(std::fabs(*K)) && std::fabs(*K) < 1e15)
							expressionMove("reciprocal", I, operand(B->left, 7) + " * " + numberText(1 / *K), 7, Level::Safe, {});
						else
							expressionMove("reciprocal", I, operand(B->left, 7) + " * (1 / " + S.text(withoutParentheses(B->right)) + ")", 7, Level::Aggressive, {Rounds});
					}
					break;
				case AstExprBinary::FloorDiv:
					if (K && *K == 1)
						expressionMove("floor", I, "math.floor(" + Left + ")", kPrimary, Level::Safe, numbers({B->left}));
					break;
				case AstExprBinary::Mod:
					if (K && isPowerOfTwo(*K) && *K > 1 && *K <= 2147483648.0)
						expressionMove("arithmetic-to-bits", I, "bit32.band(" + Left + ", " + numberText(*K - 1) + ")", kPrimary, Level::Balanced,
							{"`" + Left + "` is a whole number from 0 to 4294967295"});
					break;
				case AstExprBinary::Pow: {
					if (K && *K == 0.5)
						rootOfDot(I, B->left);
					if (!K || !isName(B->left))
						break;
					std::vector<std::string> Inexact = numbers({B->left});
					Inexact.push_back(Rounds);
					if (*K == 0.5)
						expressionMove("power", I, "math.sqrt(" + Left + ")", kPrimary, Level::Safe, numbers({B->left}));
					else if (*K == 1.5)
						expressionMove("power", I, Left + " * math.sqrt(" + Left + ")", 7, Level::Aggressive, Inexact);
					else if (*K == 2 || *K == 3)
						expressionMove("power", I, Left + " * " + Left + (*K == 3 ? " * " + Left : ""), 7, Level::Safe, numbers({B->left}));
					else if (*K == 4)
						expressionMove("power", I, "(" + Left + " * " + Left + ") * (" + Left + " * " + Left + ")", 7, Level::Aggressive, Inexact);
					break;
				}
				case AstExprBinary::Mul: {
					// x * x * x
					auto *Square = withoutParentheses(B->left)->as<AstExprBinary>();
					if (Square && Square->op == AstExprBinary::Mul && isName(B->right) && S.canonical(Square->left) == S.canonical(B->right) && S.canonical(Square->right) == S.canonical(B->right))
						expressionMove("power", I, S.text(withoutParentheses(B->right)) + " ^ 3", 10, Level::Safe, numbers({B->right}));
					break;
				}
				case AstExprBinary::Add: dotProduct(I, B); break;
				case AstExprBinary::CompareLt:
				case AstExprBinary::CompareLe:
				case AstExprBinary::CompareGt:
				case AstExprBinary::CompareGe: squaredDistance(I, B); break;
				case AstExprBinary::And:
				case AstExprBinary::Or: cheapTestFirst(I, B); break;
				default: break;
				}
			}

			/// a.X * b.X + a.Y * b.Y + a.Z * b.Z
			void dotProduct(int I, AstExprBinary *Sum) {
				std::vector<AstExpr *> Terms;
				std::function<void(AstExpr *)> Flatten = [&](AstExpr *E) {
					E = withoutParentheses(E);
					auto *B = E->as<AstExprBinary>();
					if (!B || B->op != AstExprBinary::Add) {
						Terms.push_back(E);
						return;
					}
					Flatten(B->left);
					Flatten(B->right);
				};
				Flatten(Sum);
				if (Terms.size() != 3)
					return;
				if (squaredParts(I, Terms))
					return;
				std::string Axes, A, B;
				AstExpr *First = nullptr, *Second = nullptr;
				for (AstExpr *Term : Terms) {
					auto *Product = Term->as<AstExprBinary>();
					auto *L = Product && Product->op == AstExprBinary::Mul ? withoutParentheses(Product->left)->as<AstExprIndexName>() : nullptr;
					auto *R = L ? withoutParentheses(Product->right)->as<AstExprIndexName>() : nullptr;
					if (!R || L->index != R->index)
						return;
					std::string Left = S.canonical(L->expr), Right = S.canonical(R->expr);
					if (Left.empty() || Right.empty() || (First && !((Left == A && Right == B) || (Left == B && Right == A))))
						return;
					if (!First) {
						A = Left;
						B = Right;
						First = L->expr;
						Second = R->expr;
					}
					Axes += L->index.value;
				}
				std::sort(Axes.begin(), Axes.end());
				if (Axes != "XYZ" && Axes != "xyz")
					return;
				std::string One = S.text(withoutParentheses(First)), Two = S.text(withoutParentheses(Second));
				expressionMove("dot", I, "vector.dot(" + One + ", " + Two + ")", kPrimary, Level::Aggressive,
					{"`" + One + "`" + (One == Two ? " is a Vector3" : " and `" + Two + "` are Vector3"), "32-bit rounding is enough"});
			}

			/// dx * dx + dy * dy + dz * dz, where dx is a.X - b.X and so on.
			bool squaredParts(int I, const std::vector<AstExpr *> &Terms) {
				std::string Axes, A, B, Difference;
				for (AstExpr *Term : Terms) {
					auto *Product = Term->as<AstExprBinary>();
					AstExpr *Factor = Product ? withoutParentheses(Product->left) : nullptr;
					bool IsSquare = Product && ((Product->op == AstExprBinary::Mul && S.canonical(Product->right) == S.canonical(Factor)) ||
						(Product->op == AstExprBinary::Pow && numberValue(Product->right) && *numberValue(Product->right) == 2));
					auto *Part = IsSquare ? Factor->as<AstExprLocal>() : nullptr;
					if (!Part)
						return false;
					const Binding &Kept = S.binding(Part->local);
					auto *Minus = Kept.initial && Kept.writes.empty() ? withoutParentheses(Kept.initial)->as<AstExprBinary>() : nullptr;
					auto *L = Minus && Minus->op == AstExprBinary::Sub ? withoutParentheses(Minus->left)->as<AstExprIndexName>() : nullptr;
					auto *R = L ? withoutParentheses(Minus->right)->as<AstExprIndexName>() : nullptr;
					if (!R || L->index != R->index || !isPath(L->expr) || !isPath(R->expr))
						return false;
					std::string Left = S.canonical(L->expr), Right = S.canonical(R->expr);
					if (!A.empty() && (Left != A || Right != B))
						return false;
					int Statement = S.statementOf(I);
					if (Statement < 0 || S.functionOf(Kept.declaration) != S.functionOf(I) || Kept.declaration >= Statement)
						return false;
					for (AstExpr *Source : {L->expr, R->expr})
						if (S.stability(Source, effectsOf({S.last(Kept.declaration), Statement})) != Stability::Sure)
							return false;
					A = Left;
					B = Right;
					Difference = S.text(L->expr) + " - " + S.text(R->expr);
					Axes += L->index.value;
				}
				std::sort(Axes.begin(), Axes.end());
				if (Axes != "XYZ" && Axes != "xyz")
					return false;
				std::string Name = fresh("offset"), Declaration = "local " + Name + " = " + Difference, Dot = "vector.dot(" + Name + ", " + Name + ")";
				Move M = start("dot", I, Level::Aggressive);
				M.edits.push_back(before(S.statementOf(I), Declaration));
				M.edits.push_back(replace(I, Dot, kPrimary));
				M.before = S.text(S.node(I));
				M.after = Declaration + "; " + Dot;
				M.assumptions = {"`" + Difference + "` subtracts two Vector3", "32-bit rounding is enough"};
				propose(std::move(M));
				return true;
			}

			/// The vector whose length \p E is.
			AstExpr *lengthOf(AstExpr *E) const {
				E = withoutParentheses(E);
				if (auto *N = E->as<AstExprIndexName>(); N && N->op == '.' && N->index == "Magnitude")
					return withoutParentheses(N->expr);
				auto *C = E->as<AstExprCall>();
				return C && C->args.size == 1 && S.calledBuiltin(C) == "vector.magnitude" ? withoutParentheses(C->args.data[0]) : nullptr;
			}

			/// (a - b).Magnitude < r, without the square root.
			void squaredDistance(int I, AstExprBinary *B) {
				bool IsLeft = lengthOf(B->left) != nullptr;
				AstExpr *Vector = IsLeft ? lengthOf(B->left) : lengthOf(B->right), *Radius = IsLeft ? B->right : B->left;
				if (!Vector || S.canonical(Vector).empty() || S.canonical(Radius).empty() || (!isPath(Radius) && !S.isConstant(Radius)))
					return;
				Move M = start("squared-distance", I, Level::Aggressive);
				std::string Name = S.text(Vector);
				if (!isName(Vector)) {
					int Statement = S.statementOf(I);
					auto *Test = S.as<AstStatIf>(Statement);
					if (!Test || !S.contains(S.indexOf(Test->condition), I))
						return;
					Name = fresh("offset");
					M.edits.push_back(before(Statement, "local " + Name + " = " + S.text(Vector)));
					if (isConditional(I, Statement))
						M.assumptions.push_back("`" + S.text(Vector) + "` can be worked out before the tests in front of it");
				}
				std::string Squared = "vector.dot(" + Name + ", " + Name + ")", Text = operand(Radius, 7) + " * " + operand(Radius, 8);
				std::string After = (IsLeft ? Squared : Text) + " " + toString(B->op) + " " + (IsLeft ? Text : Squared);
				M.after = M.edits.empty() ? After : "local " + Name + " = " + S.text(Vector) + "; " + After;
				M.edits.push_back(replace(I, After, 3));
				M.before = S.text(B);
				if (const double *K = numberValue(Radius); !K || *K < 0)
					M.assumptions.push_back("`" + S.text(withoutParentheses(Radius)) + "` is not negative");
				M.assumptions.push_back("a distance that equals the limit to the last digit may fall on the other side");
				propose(std::move(M));
			}

			bool isTest(AstExpr *E) const {
				E = withoutParentheses(E);
				if (auto *U = E->as<AstExprUnary>())
					return U->op == AstExprUnary::Op::Not;
				auto *B = E->as<AstExprBinary>();
				if (!B)
					return false;
				if (B->op == AstExprBinary::And || B->op == AstExprBinary::Or)
					return isTest(B->left) && isTest(B->right);
				return B->op >= AstExprBinary::CompareNe && B->op <= AstExprBinary::CompareGe;
			}

			void cheapTestFirst(int I, AstExprBinary *B) {
				if (!isTest(B->left) || !isTest(B->right) || S.canonical(B).empty())
					return;
				int Holds = precedence(B->op);
				expressionMove("test-order", I, operand(B->right, Holds) + " " + toString(B->op) + " " + operand(B->left, Holds), Holds, Level::Aggressive,
					{"neither test guards the other: `" + S.text(withoutParentheses(B->right)) + "` never fails by itself"});
			}

			//===------------------------------------------------------------------===//
			// Values read again and again
			//===------------------------------------------------------------------===//

			/// A variable, or fields and elements of one.
			bool isPath(AstExpr *E) const {
				E = withoutParentheses(E);
				if (auto *N = E->as<AstExprIndexName>())
					return N->op == '.' && isPath(N->expr);
				if (auto *N = E->as<AstExprIndexExpr>())
					return isPath(N->expr) && isSimple(N->index);
				return E->is<AstExprLocal>() || E->is<AstExprGlobal>();
			}

			/// Costs something each time and gives the same value while nothing it reads changes.
			bool isWorthKeeping(int I) const {
				AstExpr *E = S.node(I)->asExpr();
				if (!E || S.isTarget(I) || E->is<AstExprGroup>() || E->is<AstExprLocal>() || E->is<AstExprGlobal>() || E->is<AstExprTypeAssertion>())
					return false;
				if (E->is<AstExprTable>())
					return S.isConstantLookup(E);
				if (auto *B = E->as<AstExprBinary>(); B && (B->op == AstExprBinary::And || B->op == AstExprBinary::Or))
					return false;
				if (S.isConstant(E) || !S.globalPath(E).empty() || S.canonical(E).empty())
					return false;
				// Enum.Material.Grass is read once, when the script loads.
				AstExpr *Base = E;
				while (auto *N = Base->as<AstExprIndexName>())
					Base = N->expr;
				auto *G = Base->as<AstExprGlobal>();
				return !G || !isLibrary(G->name.value);
			}

			/// Fails on nil or on the wrong type, so that working it out earlier may fail where the source did not.
			bool mayFail(AstExpr *E) const {
				int Root = S.indexOf(E);
				for (int I = Root; I < S.last(Root); ++I) {
					if ((S.as<AstExprIndexName>(I) || S.as<AstExprIndexExpr>(I)) && S.globalPath(S.node(I)->asExpr()).empty())
						return true;
					if (auto *B = S.as<AstExprBinary>(I); B && !S.isNumber(B))
						return true;
					if (auto *U = S.as<AstExprUnary>(I); U && U->op != AstExprUnary::Op::Not)
						return true;
				}
				return false;
			}

			/// Whether something inside \p Statement decides if node \p I is evaluated.
			bool isConditional(int I, int Statement) const {
				while (I != Statement) {
					int Up = S.parent(I);
					if (auto *B = S.as<AstExprBinary>(Up); B && (B->op == AstExprBinary::And || B->op == AstExprBinary::Or) && S.node(I) == B->right)
						return true;
					if (auto *E = S.as<AstExprIfElse>(Up); E && S.node(I) != E->condition)
						return true;
					if (auto *T = S.as<AstStatIf>(Up); T && S.node(I) != T->condition)
						return true;
					if (S.as<AstStatBlock>(Up) || S.as<AstExprFunction>(Up))
						return true;
					I = Up;
				}
				return false;
			}

			std::string singular(AstExpr *E) const {
				E = withoutParentheses(E);
				std::string Name;
				if (auto *L = E->as<AstExprLocal>())
					Name = L->local->name.value;
				else if (auto *N = E->as<AstExprIndexName>())
					Name = N->index.value;
				if (Name.size() > 4 && Name.compare(Name.size() - 3, 3, "ies") == 0)
					return Name.substr(0, Name.size() - 3) + "y";
				return Name.size() > 3 && Name.back() == 's' && Name[Name.size() - 2] != 's' ? Name.substr(0, Name.size() - 1) : "item";
			}

			std::string nameFor(AstExpr *E) const {
				E = withoutParentheses(E);
				if (auto *N = E->as<AstExprIndexName>())
					return fresh(N->index.value);
				if (auto *N = E->as<AstExprIndexExpr>())
					return fresh(singular(N->expr));
				if (auto *U = E->as<AstExprUnary>(); U && U->op == AstExprUnary::Op::Len)
					return fresh(U->expr->is<AstExprLocal>() ? std::string(U->expr->as<AstExprLocal>()->local->name.value) + "Count" : "count");
				if (auto *C = E->as<AstExprCall>()) {
					if (std::string Read = engineRead(C); !Read.empty()) {
						auto *Text = C->args.size ? C->args.data[0]->as<AstExprConstantString>() : nullptr;
						std::string Word = Text ? std::string(Text->value.data, Text->value.size) : "";
						bool IsWord = !Word.empty() && std::isalpha(static_cast<unsigned char>(Word[0])) &&
							std::all_of(Word.begin(), Word.end(), [](unsigned char Letter) { return std::isalnum(Letter) || Letter == '_'; });
						return fresh(!IsWord ? "found" : Read == "IsA" || Read == "HasTag" ? "is" + Word : Word);
					}
					std::string Path = S.calledBuiltin(C);
					size_t Dot = Path.find('.');
					if (Path.rfind("math.", 0) == 0 || Path.rfind("vector.", 0) == 0 || Path.rfind("bit32.", 0) == 0)
						return fresh(Path.substr(Dot + 1) == "create" ? "fixedVector" : Path.substr(Dot + 1) + "Result");
					return fresh("fixed" + Path.substr(0, Dot));
				}
				if (E->is<AstExprTable>())
					return fresh("options");
				if (auto *B = E->as<AstExprBinary>())
					switch (B->op) {
					case AstExprBinary::Sub: return fresh("difference");
					case AstExprBinary::Add: return fresh("sum");
					case AstExprBinary::Mul: return fresh("product");
					case AstExprBinary::Div: return fresh("ratio");
					default: break;
					}
				return fresh("value");
			}

			bool isLoop(int I) const { return S.as<AstStatFor>(I) || S.as<AstStatForIn>(I) || S.as<AstStatWhile>(I) || S.as<AstStatRepeat>(I); }

			/// Nodes [first, last) that a loop runs on every turn.
			std::pair<int, int> repeated(int Loop) const {
				if (auto *L = S.as<AstStatFor>(Loop))
					return {S.indexOf(L->body), S.last(Loop)};
				if (auto *L = S.as<AstStatForIn>(Loop))
					return {S.indexOf(L->body), S.last(Loop)};
				return {Loop + 1, S.last(Loop)};
			}

			Effects effectsOf(std::pair<int, int> Range) const {
				Effects All;
				// Subtrees that start inside the range and end in it cover it without overlap.
				for (int I = Range.first; I < Range.second; I = S.last(I) <= Range.second ? S.last(I) : I + 1) {
					if (S.last(I) > Range.second)
						continue;
					const Effects &E = S.effects(I);
					All.locals.insert(E.locals.begin(), E.locals.end());
					All.fields.insert(E.fields.begin(), E.fields.end());
					All.tables.insert(E.tables.begin(), E.tables.end());
					All.calls |= E.calls;
				}
				return All;
			}

			bool usesLocalsOf(AstExpr *E, std::pair<int, int> Range, int Loop) const {
				int Root = S.indexOf(E);
				for (int I = Root; I < S.last(Root); ++I)
					if (auto *L = S.as<AstExprLocal>(I)) {
						int At = S.binding(L->local).declaration;
						if (At < 0 || At == Loop || (At >= Range.first && At < Range.second))
							return true;
					}
				return false;
			}

			/// An expression that gives the same value on every turn of the loop moves in front of it.
			void hoistFrom(int Loop) {
				if (S.statementOf(Loop) != Loop)
					return;
				std::pair<int, int> Range = repeated(Loop);
				Effects During = effectsOf(Range);
				std::map<std::string, std::vector<int>> Found;
				std::vector<std::string> Order;
				for (int I = Range.first; I < Range.second; ++I) {
					if (S.as<AstExprFunction>(I)) {
						closure(I, Range, Loop);
						I = S.last(I) - 1;
						continue;
					}
					if (!isWorthKeeping(I))
						continue;
					AstExpr *E = S.node(I)->asExpr();
					if (usesLocalsOf(E, Range, Loop) || S.stability(E, During) == Stability::Killed)
						continue;
					std::string Key = S.canonical(E);
					if (Found[Key].empty())
						Order.push_back(Key);
					Found[Key].push_back(I);
					// What is inside goes with it.
					I = S.last(I) - 1;
				}
				for (const std::string &Key : Order) {
					const std::vector<int> &Places = Found[Key];
					AstExpr *E = S.node(Places.front())->asExpr();
					std::vector<std::string> Assumptions;
					std::string Text = S.text(E);
					if (S.stability(E, During) == Stability::Assumed)
						Assumptions.push_back("nothing in the loop changes `" + Text + "`");
					if (mayFail(E))
						Assumptions.push_back("`" + Text + "` can be read before the loop, even when the loop has no turns");
					keep("hoist", E, Places, Loop, Assumptions);
				}
			}

			/// A function that uses nothing of the loop it is made in can be made once, in front of it.
			void closure(int I, std::pair<int, int> Range, int Loop) {
				auto *F = S.as<AstExprFunction>(I);
				for (int N = I; N < S.last(I); ++N)
					if (auto *L = S.as<AstExprLocal>(N)) {
						int At = S.binding(L->local).declaration;
						if (At < 0 || At == Loop || (At >= Range.first && At < Range.second && !S.contains(I, At)))
							return;
					}
				std::string Text = S.text(F), Inner = separator(S.statementOf(I)), Outer = separator(Loop), Out;
				if (Inner[0] != '\n' || Outer[0] != '\n' || S.node(S.parent(I))->is<AstStatFunction>())
					return;
				// The body moves out as far as its first line does.
				for (size_t At = 0; At < Text.size();) {
					if (Text.compare(At, Inner.size(), Inner) == 0) {
						Out += Outer;
						At += Inner.size();
					} else {
						Out += Text[At++];
					}
				}
				Move M = start("hoist-closure", I);
				auto *Named = S.as<AstStatLocal>(S.parent(I));
				auto *Function = S.as<AstStatLocalFunction>(S.parent(I));
				const AstLocal *Known = Function ? Function->name : Named && Named->vars.size == 1 && Named->values.size == 1 ? Named->vars.data[0] : nullptr;
				std::string Name = Known ? Known->name.value : fresh("callback");
				if (Known) {
					// The whole statement moves, when no other variable has its name.
					for (const auto &[L, B] : S.bindings())
						if (L != Known && L->name == Known->name)
							return;
					int Statement = S.parent(I);
					if (!S.binding(Known).writes.empty() || S.statementOf(Statement) != Statement)
						return;
					size_t End = S.source().find_first_not_of(" \t\r\n;", S.end(S.node(Statement)));
					M.edits.push_back({S.begin(S.node(Statement)), End, ""});
				} else {
					M.edits.push_back({S.begin(F), S.end(F), Name});
				}
				M.edits.push_back(before(Loop, "local function " + Name + Out.substr(Out.find('('))));
				M.before = S.text(F).substr(0, S.text(F).find('\n')) + " ... made on every turn";
				M.after = "local function " + Name + " before line " + std::to_string(lineOf(Loop));
				propose(std::move(M));
			}

			/// A local nothing reads is work for nothing.
			void unusedLocal(int Statement, AstStatLocal *L) {
				if (L->values.size != L->vars.size || S.statementOf(Statement) != Statement || L->isExported)
					return;
				std::vector<std::string> Assumptions;
				for (size_t V = 0; V < L->vars.size; ++V) {
					const Binding &B = S.binding(L->vars.data[V]);
					if (!B.reads.empty() || !B.writes.empty() || S.canonical(L->values.data[V]).empty() || Outside.count(L->vars.data[V]->name.value))
						return;
					if (mayFail(L->values.data[V]))
						Assumptions.push_back("`" + S.text(L->values.data[V]) + "` is not there to fail on a wrong value");
				}
				size_t End = S.source().find_first_not_of(" \t\r\n;", S.end(L));
				Move M = start("unused-local", Statement);
				M.edits.push_back({S.begin(L), End == std::string::npos ? S.source().size() : End, ""});
				M.before = S.text(L);
				M.after = "nothing, since no one reads it";
				M.assumptions = std::move(Assumptions);
				propose(std::move(M));
			}

			/// Puts \p E in a local before \p Statement and the local's name in \p Places.
			void keep(const char *Rule, AstExpr *E, const std::vector<int> &Places, int Statement, std::vector<std::string> Assumptions) {
				std::string Name = nameFor(E), Declaration = "local " + Name + " = " + S.text(E);
				Move M = start(Rule, Places.front());
				M.edits.push_back(before(Statement, Declaration));
				for (int At : Places) {
					addLines(M, At);
					M.edits.push_back(replace(At, Name, kPrimary));
				}
				M.before = S.text(E);
				M.after = Declaration + " before line " + std::to_string(lineOf(Statement)) + (Places.size() > 1 ? ", used " + std::to_string(Places.size()) + " times" : "");
				M.assumptions = std::move(Assumptions);
				propose(std::move(M));
			}

			/// The same value worked out twice in a block is kept in a local.
			void repeatedReads() {
				std::map<std::pair<int, std::string>, std::vector<int>> Groups;
				for (int I = 0; I < S.size(); ++I)
					if (isWorthKeeping(I) && !S.as<AstExprTable>(I))
						Groups[{S.functionOf(I), S.canonical(S.node(I)->asExpr())}].push_back(I);
				std::vector<const std::vector<int> *> Ordered;
				for (const auto &[Key, Places] : Groups)
					if (Places.size() > 1)
						Ordered.push_back(&Places);
				// The key has addresses in it, which change from run to run.
				std::sort(Ordered.begin(), Ordered.end(), [](auto *A, auto *B) { return A->front() < B->front(); });
				for (const std::vector<int> *Places : Ordered) {
					std::set<int> Blocks;
					for (int At : *Places)
						for (int Statement = S.statementOf(At); Statement > 0 && S.functionOf(Statement) == S.functionOf(At); Statement = S.statementOf(S.blockOf(Statement)))
							Blocks.insert(S.blockOf(Statement));
					for (int Block : Blocks)
						repeatedIn(Block, *Places);
				}
			}

			void repeatedIn(int Block, const std::vector<int> &All) {
				std::vector<int> Places;
				for (int At : All)
					if (S.contains(Block, At))
						Places.push_back(At);
				if (Places.size() < 2)
					return;
				AstExpr *E = S.node(Places.front())->asExpr();
				std::vector<int> Segment;
				int First = -1;
				bool IsAssumed = false;
				auto Finish = [&] {
					if (Segment.size() > 1)
						keepRepeated(Block, First, Segment, IsAssumed);
					Segment.clear();
					First = -1;
					IsAssumed = false;
				};
				for (AstStat *Stat : S.as<AstStatBlock>(Block)->body) {
					int Statement = S.indexOf(Stat);
					std::vector<int> Here;
					for (int At : Places)
						if (S.contains(Statement, At))
							Here.push_back(At);
					if (Here.empty() && First < 0)
						continue;
					Stability Keeps = S.stability(E, S.effects(Statement));
					// An assignment reads before it writes, so what it reads still belongs to the segment it ends.
					bool ReadsFirst = Stat->is<AstStatAssign>() || Stat->is<AstStatCompoundAssign>();
					if (Keeps != Stability::Killed || ReadsFirst) {
						if (First < 0 && !Here.empty())
							First = Statement;
						Segment.insert(Segment.end(), Here.begin(), Here.end());
						IsAssumed |= Keeps == Stability::Assumed && First >= 0;
					}
					if (Keeps == Stability::Killed)
						Finish();
				}
				Finish();
			}

			/// Whether every place is inside the same larger expression that repeats with it.
			bool isPartOfRepeated(const std::vector<int> &Places) const {
				std::string Around;
				for (int At : Places) {
					int Up = S.parent(At);
					while (S.as<AstExprGroup>(Up))
						Up = S.parent(Up);
					std::string Text = isWorthKeeping(Up) ? S.canonical(S.node(Up)->asExpr()) : "";
					if (Text.empty() || (!Around.empty() && Around != Text))
						return false;
					Around = Text;
				}
				// Both inside one expression, as a.x in a.x * a.x: nothing larger repeats.
				int Up = S.parent(Places[0]);
				return !S.contains(Up, Places[1]);
			}

			void keepRepeated(int Block, int Statement, const std::vector<int> &Places, bool IsAssumed) {
				// When one nested block has them all, that block is the place for the local.
				for (int I = Statement; I < S.last(Statement); ++I)
					if (S.as<AstStatBlock>(I) && std::all_of(Places.begin(), Places.end(), [&](int At) { return S.contains(I, At); }))
						return;
				if (isPartOfRepeated(Places))
					return;
				AstExpr *E = S.node(Places.front())->asExpr();
				std::vector<std::string> Assumptions;
				std::string Text = S.text(E);
				if (IsAssumed)
					Assumptions.push_back("nothing in " + where(Places.front(), Places.back()) + " changes `" + Text + "`");
				// A local that already holds it needs no second one.
				auto *Local = S.as<AstStatLocal>(Statement);
				if (Local && Local->vars.size == 1 && Local->values.size == 1 && withoutParentheses(Local->values.data[0]) == E && S.binding(Local->vars.data[0]).writes.empty()) {
					const AstLocal *Known = Local->vars.data[0];
					for (const auto &[L, B] : S.bindings())
						if (L != Known && L->name == Known->name && B.declaration > Statement && S.contains(Block, B.declaration))
							return;
					Move M = start("repeated-read", Places[1]);
					for (size_t P = 1; P < Places.size(); ++P) {
						addLines(M, Places[P]);
						M.edits.push_back(replace(Places[P], Known->name.value, kPrimary));
					}
					M.before = Text;
					M.after = std::string(Known->name.value) + ", which already holds it";
					M.assumptions = std::move(Assumptions);
					propose(std::move(M));
					return;
				}
				if (isConditional(Places.front(), Statement) && mayFail(E))
					Assumptions.push_back("`" + Text + "` can be read at line " + std::to_string(lineOf(Statement)) + " whatever the tests in front of it say");
				keep("repeated-read", E, Places, Statement, Assumptions);
			}

			bool usesAnyLocal(AstExpr *E) const {
				int Root = S.indexOf(E);
				for (int I = Root; I < S.last(Root); ++I)
					if (S.as<AstExprLocal>(I))
						return true;
				return false;
			}

			/// A constant object that a function makes on every call is made once, at the top.
			void constantsOutOfFunctions() {
				std::map<std::string, std::vector<int>> Found;
				for (int I = 0; I < S.size(); ++I) {
					AstExpr *E = S.node(I)->asExpr();
					if (!E || S.functionOf(I) < 0 || usesAnyLocal(E))
						continue;
					auto *C = E->as<AstExprCall>();
					std::string Path = C ? S.calledBuiltin(C) : "";
					bool IsObject = !Path.empty() && std::isupper(static_cast<unsigned char>(Path[0])) && Path[0] != 'V' && !S.canonical(C).empty();
					for (size_t A = 0; IsObject && A < C->args.size; ++A)
						IsObject = S.isConstant(C->args.data[A]);
					if (IsObject || S.isConstantLookup(E))
						Found[S.canonical(E)].push_back(I);
				}
				for (const auto &[Key, Places] : Found) {
					int Top = Places.front();
					while (S.blockOf(S.statementOf(Top)) > 0)
						Top = S.blockOf(S.statementOf(Top));
					keep("constant", S.node(Places.front())->asExpr(), Places, S.statementOf(Top), {});
				}
			}

			//===------------------------------------------------------------------===//
			// Loops over arrays
			//===------------------------------------------------------------------===//

			bool countsFromOne(AstStatFor *L) const {
				const double *From = numberValue(L->from), *Step = L->step ? numberValue(L->step) : nullptr;
				return From && *From == 1 && (!L->step || (Step && *Step == 1));
			}

			/// for i = 1, #t do ... t[i] ... end
			void iterateValues(int Loop, AstStatFor *L) {
				auto *Length = withoutParentheses(L->to)->as<AstExprUnary>();
				if (!countsFromOne(L) || !Length || Length->op != AstExprUnary::Op::Len || !isPath(Length->expr) || !S.binding(L->var).writes.empty())
					return;
				std::string Table = S.canonical(Length->expr), Text = S.text(Length->expr);
				int Body = S.indexOf(L->body);
				auto IsElement = [&](int I) {
					auto *E = S.as<AstExprIndexExpr>(I);
					auto *Index = E ? withoutParentheses(E->index)->as<AstExprLocal>() : nullptr;
					return Index && Index->local == L->var && S.canonical(E->expr) == Table;
				};
				Effects During = S.effects(Body);
				During.tables.erase(Table);
				Stability Keeps = S.stability(Length->expr, During);
				if (Keeps == Stability::Killed)
					return;
				std::vector<int> Reads;
				// The first node after the statement that writes t[i].
				int Written = S.size();
				for (int I = Body; I < S.last(Body); ++I) {
					if (IsElement(I)) {
						if (!S.isTarget(I))
							Reads.push_back(I);
						else if (S.node(S.parent(I))->is<AstStatCompoundAssign>() || S.blockOf(S.statementOf(I)) != Body)
							return;
						else
							Written = std::min(Written, S.last(S.parent(I)));
					} else if (auto *E = S.as<AstExprIndexExpr>(I); E && S.isTarget(I) && S.canonical(E->expr) == Table) {
						return;
					} else if (auto *C = S.as<AstExprCall>(I); C && C->args.size && S.effects(I).tables.count(Table)) {
						return;
					}
				}
				if (Reads.empty() || Reads.back() >= Written)
					return;
				Move M = start("iterate-values", Loop);
				M.lines = {lineOf(Loop)};
				std::string Value = fresh(singular(Length->expr)), Annotation;
				size_t Kept = 0;
				// local point = points[i] names the value already.
				auto *Named = L->body->body.size ? L->body->body.data[0]->as<AstStatLocal>() : nullptr;
				if (Named && Named->vars.size == 1 && Named->values.size == 1 && withoutParentheses(Named->values.data[0]) == S.node(Reads[0])) {
					Value = Named->vars.data[0]->name.value;
					if (AstType *T = Named->vars.data[0]->annotation)
						Annotation = ": " + S.text(T);
					size_t End = L->body->body.size > 1 ? S.begin(L->body->body.data[1]) : S.end(Named);
					// A comment between the two stays.
					if (S.source().substr(S.end(Named), End - S.end(Named)).find_first_not_of(" \t\r\n;") != std::string::npos)
						End = S.end(Named);
					M.edits.push_back({S.begin(Named), End, ""});
					Kept = 1;
					addLines(M, Reads[0]);
				}
				for (size_t R = Kept; R < Reads.size(); ++R) {
					addLines(M, Reads[R]);
					M.edits.push_back(replace(Reads[R], Value, kPrimary));
				}
				bool UsesIndex = S.binding(L->var).reads.size() > Reads.size();
				std::string Header = "for " + (UsesIndex ? std::string(L->var->name.value) : "_") + ", " + Value + Annotation + " in " + Text + " ";
				size_t Do = S.offset(L->doLocation.begin);
				M.edits.push_back({S.begin(L), Do, Header});
				M.before = S.source().substr(S.begin(L), Do - S.begin(L)) + "do ... " + S.text(S.node(Reads[0]));
				M.after = Header + "do ... " + Value;
				M.assumptions.push_back("`" + Text + "` is an array without holes or other keys");
				if (Keeps == Stability::Assumed)
					M.assumptions.push_back("nothing in the loop replaces `" + Text + "` or changes its length");
				propose(std::move(M));
			}

			/// for _, v in ipairs(t) do
			void plainIteration(int Loop, AstStatForIn *L) {
				auto *C = L->values.size == 1 ? L->values.data[0]->as<AstExprCall>() : nullptr;
				std::string Path = C && C->args.size == 1 ? S.calledBuiltin(C) : "";
				if (Path != "ipairs" && Path != "pairs")
					return;
				std::string Text = S.text(C->args.data[0]);
				Move M = start("plain-iteration", Loop);
				M.lines = {lineOf(Loop)};
				M.edits.push_back({S.begin(C), S.end(C), Text});
				M.before = S.text(C);
				M.after = Text;
				M.assumptions.push_back(Path == "ipairs" ? "`" + Text + "` is an array without holes or other keys" : "`" + Text + "` has no __iter metamethod");
				propose(std::move(M));
			}

			//===------------------------------------------------------------------===//
			// Tables and strings built in a loop
			//===------------------------------------------------------------------===//

			struct Append {
				int statement;
				AstExpr *value;
				/// The node that names the table.
				int table;
			};

			bool isLocal(AstExpr *E, const AstLocal *L) const {
				auto *Name = withoutParentheses(E)->as<AstExprLocal>();
				return Name && Name->local == L;
			}

			/// t[#t + 1] = v, or table.insert(t, v)
			std::optional<Append> appendTo(const AstLocal *T, int Statement) const {
				if (auto *E = S.as<AstStatExpr>(Statement)) {
					auto *C = E->expr->as<AstExprCall>();
					if (C && C->args.size == 2 && S.calledBuiltin(C) == "table.insert" && isLocal(C->args.data[0], T))
						return Append{Statement, C->args.data[1], S.indexOf(C->args.data[0])};
				}
				auto *A = S.as<AstStatAssign>(Statement);
				auto *Target = A && A->vars.size == 1 && A->values.size == 1 ? A->vars.data[0]->as<AstExprIndexExpr>() : nullptr;
				auto *Next = Target && isLocal(Target->expr, T) ? withoutParentheses(Target->index)->as<AstExprBinary>() : nullptr;
				auto *Length = Next && Next->op == AstExprBinary::Add ? withoutParentheses(Next->left)->as<AstExprUnary>() : nullptr;
				const double *One = Next ? numberValue(Next->right) : nullptr;
				if (Length && Length->op == AstExprUnary::Op::Len && isLocal(Length->expr, T) && One && *One == 1)
					return Append{Statement, A->values.data[0], S.indexOf(Target->expr)};
				return std::nullopt;
			}

			/// The statement in the block of \p Declaration around node \p Use, or -1.
			int besides(int Declaration, int Use) const {
				int At = S.statementOf(Use);
				while (At > 0 && S.blockOf(At) != S.blockOf(Declaration))
					At = S.statementOf(S.blockOf(At));
				return At;
			}

			void tableBuiltInLoop(int Declaration, AstStatLocal *D) {
				if (D->vars.size != 1 || D->values.size != 1 || S.statementOf(Declaration) != Declaration)
					return;
				const AstLocal *T = D->vars.data[0];
				const Binding &Uses = S.binding(T);
				AstExpr *Initial = withoutParentheses(D->values.data[0]);
				auto *Literal = Initial->as<AstExprTable>();
				auto *Made = Initial->as<AstExprCall>();
				bool IsEmpty = Literal && Literal->items.size == 0, IsSized = Made && S.calledBuiltin(Made) == "table.create" && Made->args.size == 1;
				if ((!IsEmpty && !IsSized) || !Uses.writes.empty() || Uses.reads.empty())
					return;
				// The first statement after it that uses it has to be the loop that fills it.
				int Loop = besides(Declaration, Uses.reads.front());
				if (Loop < 0 || !isLoop(Loop))
					return;
				std::vector<Append> Appends;
				bool OnlyAppends = true, OnlyElements = true;
				for (int Use : Uses.reads) {
					if (S.functionOf(Use) != S.functionOf(Declaration))
						return;
					if (!S.contains(Loop, Use))
						continue;
					std::optional<Append> A = appendTo(T, S.statementOf(Use));
					if (A && A->table == Use) {
						Appends.push_back(*A);
						continue;
					}
					bool IsLength = A && S.as<AstExprUnary>(S.parent(Use)) && A->table < Use && Use < S.indexOf(A->value);
					auto *Element = S.as<AstExprIndexExpr>(S.parent(Use));
					bool IsElement = Element && S.node(Use) == Element->expr;
					OnlyAppends &= IsLength || (IsElement && !S.isTarget(S.parent(Use)));
					OnlyElements &= IsLength || IsElement;
				}
				if (OnlyAppends && !Appends.empty())
					countAppends(T, Loop, Appends);
				if (IsEmpty && OnlyElements)
					presize(T, Declaration, D->values.data[0], Loop, Appends);
			}

			bool runsEveryTurn(int Statement, int Loop) const {
				std::pair<int, int> Range = repeated(Loop);
				if (S.blockOf(Statement) != Range.first)
					return false;
				for (int I = Range.first; I < Range.second; ++I)
					if (S.as<AstStatBreak>(I) || S.as<AstStatContinue>(I) || S.as<AstStatReturn>(I))
						return false;
				return true;
			}

			void countAppends(const AstLocal *T, int Loop, const std::vector<Append> &Appends) {
				std::string Table = T->name.value, Count = fresh(Table + "Count");
				std::vector<std::string> Assumptions;
				for (const Append &A : Appends)
					if (!S.isNeverNil(A.value))
						Assumptions.push_back("`" + S.text(A.value) + "` is never nil");
				AstNode *Only = S.node(Appends[0].statement);
				Move M = start("append-count", Appends[0].statement);
				M.before = S.text(Only);
				M.assumptions = Assumptions;
				M.edits.push_back(before(Loop, "local " + Count + " = 0"));
				for (const Append &A : Appends) {
					addLines(M, A.statement);
					std::string Step = Count + " += 1", Store = Table + "[" + Count + "] = " + S.text(A.value);
					M.edits.push_back({S.begin(S.node(A.statement)), S.end(S.node(A.statement)), Step + separator(A.statement) + Store});
					M.after = "local " + Count + " = 0 before the loop, then " + Step + "; " + Store;
				}
				propose(std::move(M));

				// A loop that appends once on every turn counts already.
				if (Appends.size() != 1 || !runsEveryTurn(Appends[0].statement, Loop))
					return;
				std::string Index;
				Move Direct = start("append-index", Appends[0].statement);
				if (auto *L = S.as<AstStatFor>(Loop); L && countsFromOne(L) && S.binding(L->var).writes.empty()) {
					Index = L->var->name.value;
				} else if (auto *L = S.as<AstStatForIn>(Loop); L && L->values.size == 1 && S.binding(L->vars.data[0]).writes.empty()) {
					auto *C = L->values.data[0]->as<AstExprCall>();
					if (C && S.calledBuiltin(C) != "ipairs")
						return;
					Index = L->vars.data[0]->name.value;
					if (Index == "_") {
						Index = fresh("index");
						size_t At = S.offset(L->vars.data[0]->location.begin);
						Direct.edits.push_back({At, At + 1, Index});
					}
					if (!C)
						Assumptions.push_back("`" + S.text(L->values.data[0]) + "` is an array without holes or other keys");
				}
				if (Index.empty())
					return;
				// An inner variable of the same name would be taken instead.
				for (const auto &[L, B] : S.bindings())
					if (Index == L->name.value && B.declaration > Loop && S.contains(Loop, B.declaration))
						return;
				Direct.before = S.text(Only);
				Direct.after = Table + "[" + Index + "] = " + S.text(Appends[0].value);
				Direct.assumptions = Assumptions;
				Direct.edits.push_back({S.begin(Only), S.end(Only), Direct.after});
				propose(std::move(Direct));
			}

			/// {} that a loop fills gets its size from the start.
			void presize(const AstLocal *T, int Declaration, AstExpr *Empty, int Loop, const std::vector<Append> &Appends) {
				Move M = start("presize", Declaration);
				bool Fills = false;
				for (const Append &A : Appends) {
					addLines(M, A.statement);
					Fills |= S.blockOf(A.statement) == repeated(Loop).first;
				}
				for (int Use : S.binding(T).reads) {
					auto *Element = S.contains(Loop, Use) ? S.as<AstExprIndexExpr>(S.parent(Use)) : nullptr;
					if (!Element || !S.isTarget(S.parent(Use)) || !S.isNumber(Element->index))
						continue;
					addLines(M, S.parent(Use));
					Fills |= S.blockOf(S.statementOf(Use)) == repeated(Loop).first;
				}
				if (!Fills)
					return;
				std::string Count;
				AstExpr *From = nullptr;
				if (auto *L = S.as<AstStatFor>(Loop)) {
					if (!countsFromOne(L))
						return;
					From = L->to;
					Count = S.text(From);
					const double *K = numberValue(From);
					auto *Length = withoutParentheses(From)->as<AstExprUnary>();
					if (!(K && *K >= 0) && !(Length && Length->op == AstExprUnary::Op::Len))
						M.assumptions.push_back("`" + Count + "` is not negative");
				} else if (auto *L = S.as<AstStatForIn>(Loop); L && L->values.size == 1) {
					From = L->values.data[0];
					if (auto *C = From->as<AstExprCall>())
						From = C->args.size == 1 && (S.calledBuiltin(C) == "ipairs" || S.calledBuiltin(C) == "pairs") ? C->args.data[0] : nullptr;
					if (!From || !isPath(From))
						return;
					Count = "#" + S.text(From);
					M.assumptions.push_back("`" + S.text(From) + "` is an array");
				}
				if (!From || S.canonical(From).empty() || usesLocalsOf(From, {Declaration, Loop}, Declaration) || S.stability(From, effectsOf({S.last(Declaration), Loop})) == Stability::Killed)
					return;
				std::string Name = "local " + std::string(T->name.value) + " = ";
				M.edits.push_back({S.begin(Empty), S.end(Empty), "table.create(" + Count + ")"});
				M.before = Name + "{}";
				M.after = Name + "table.create(" + Count + ")";
				propose(std::move(M));
			}

			/// s = s .. piece in a loop copies s every time.
			void stringBuiltInLoop(int Declaration, AstStatLocal *D) {
				if (D->vars.size != 1 || D->values.size != 1 || !D->values.data[0]->is<AstExprConstantString>())
					return;
				const AstLocal *T = D->vars.data[0];
				const Binding &Uses = S.binding(T);
				if (Uses.writes.empty())
					return;
				int Loop = besides(Declaration, Uses.writes.front());
				if (Loop < 0 || !isLoop(Loop))
					return;
				std::vector<std::pair<int, AstExpr *>> Pieces;
				size_t Expected = 0, ReadsInLoop = 0;
				for (int Use : Uses.writes) {
					int Statement = S.statementOf(Use);
					if (S.functionOf(Use) != S.functionOf(Declaration) || !S.contains(Loop, Use))
						return;
					if (auto *C = S.as<AstStatCompoundAssign>(Statement)) {
						if (C->op != AstExprBinary::Concat)
							return;
						Pieces.push_back({Statement, C->value});
						continue;
					}
					auto *A = S.as<AstStatAssign>(Statement);
					auto *Joined = A && A->vars.size == 1 && A->values.size == 1 ? withoutParentheses(A->values.data[0])->as<AstExprBinary>() : nullptr;
					if (!Joined || Joined->op != AstExprBinary::Concat || !isLocal(Joined->left, T))
						return;
					Pieces.push_back({Statement, Joined->right});
					Expected += 1;
				}
				for (int Use : Uses.reads)
					ReadsInLoop += S.contains(Loop, Use);
				if (ReadsInLoop != Expected)
					return;
				std::string Name = T->name.value, Parts = fresh(Name + "Parts"), Count = fresh(Name + "Count");
				Move M = start("join-parts", Pieces.front().first);
				M.edits.push_back(before(Loop, "local " + Parts + ", " + Count + " = {}, 0"));
				M.before = S.text(S.node(Pieces.front().first));
				for (const auto &[Statement, Piece] : Pieces) {
					addLines(M, Statement);
					std::string Step = Count + " += 1", Store = Parts + "[" + Count + "] = " + S.text(Piece);
					M.edits.push_back({S.begin(S.node(Statement)), S.end(S.node(Statement)), Step + separator(Statement) + Store});
					M.after = Step + "; " + Store + "; after the loop " + Name + " ..= table.concat(" + Parts + ")";
					if (!S.isString(Piece) && !S.isNumber(Piece) && !withoutParentheses(Piece)->is<AstExprBinary>())
						M.assumptions.push_back("`" + S.text(Piece) + "` is a string or a number");
				}
				M.edits.push_back(after(Loop, Name + " ..= table.concat(" + Parts + ")"));
				propose(std::move(M));
			}

			//===------------------------------------------------------------------===//
			// Globals
			//===------------------------------------------------------------------===//

			void globalsToLocals() {
				std::map<std::string, std::vector<int>> Uses;
				for (int I = 0; I < S.size(); ++I)
					if (auto *G = S.as<AstExprGlobal>(I))
						Uses[G->name.value].push_back(I);
				for (const auto &[Name, Places] : Uses) {
					int First = Places.front(), Statement = S.parent(First);
					if (!S.isTarget(First) || isLibrary(Name) || S.statementOf(Statement) != Statement || S.blockOf(Statement) != 0)
						continue;
					// The workload cannot see the locals of a module.
					if (IsModuleWithWorkload && Outside.count(Name))
						continue;
					size_t At = S.begin(S.node(Statement));
					bool IsFunction = S.as<AstStatFunction>(Statement) != nullptr;
					auto *A = S.as<AstStatAssign>(Statement);
					if (IsFunction)
						At = S.source().find("function", At);
					else if (!A || A->vars.size != 1 || Places.size() == 1 || S.contains(Statement, Places[1]))
						continue;
					Move M = start("local-name", First);
					M.edits.push_back({At, At, "local "});
					for (int Place : Places)
						addLines(M, Place);
					M.before = (IsFunction ? "function " : "") + Name + " as a global";
					M.after = (IsFunction ? "local function " : "local ") + Name;
					propose(std::move(M));
				}
			}
		};
	} // namespace

	const char *levelName(Level L) { return L == Level::Safe ? "safe" : L == Level::Balanced ? "balanced" : "aggressive"; }

	Level levelNamed(const std::string &Name) {
		for (Level L : {Level::Safe, Level::Balanced, Level::Aggressive})
			if (Name == levelName(L))
				return L;
		throw std::runtime_error("no level '" + Name + "': use safe, balanced or aggressive");
	}

	std::vector<Move> findMoves(const std::string &Source, Level Most, std::string_view Around) { return Rewriter(Source, Most, Around).moves(); }

	std::string applyMove(const std::string &Source, const Move &M) {
		std::vector<Edit> Edits = M.edits;
		std::stable_sort(Edits.begin(), Edits.end(), [](const Edit &A, const Edit &B) { return A.begin < B.begin; });
		std::string Out;
		size_t At = 0;
		for (const Edit &E : Edits) {
			// Two edits of one move over the same text: the move makes no sense as a whole.
			if (E.begin < At)
				return Source;
			Out.append(Source, At, E.begin - At).append(E.text);
			At = E.end;
		}
		return Out.append(Source, At, std::string::npos);
	}

	std::string syntaxError(const std::string &Source) {
		Syntax S(Source);
		if (!S.failed())
			return {};
		const ParseError &First = S.errors().front();
		return "line " + std::to_string(First.getLocation().begin.line + 1) + ": " + First.getMessage();
	}

	bool isExpression(const std::string &Text) { return syntaxError("return (" + Text + "\n)\n").empty(); }

	bool endsInReturn(const std::string &Source) {
		Syntax S(Source);
		return !S.failed() && S.root()->body.size > 0 && S.root()->body.data[S.root()->body.size - 1]->is<AstStatReturn>();
	}

	std::string joinWorkload(std::string Source, const std::string &Run, int &RunOffset) {
		if (Source.empty() || Source.back() != '\n')
			Source += '\n';
		RunOffset = int(std::count(Source.begin(), Source.end(), '\n'));
		if (Run.empty())
			return Source;
		if (!endsInReturn(Source))
			return Source + Run;
		RunOffset += 1;
		return "local module = (function() " + Source + "end)()\n" + Run;
	}

	//===--------------------------------------------------------------------===//
	// Hints
	//===--------------------------------------------------------------------===//

	std::vector<Hint> findHints(const std::string &Source) {
		Syntax S(Source);
		std::vector<Hint> Out;
		if (S.failed())
			return Out;
		auto IsLoop = [&](int I) { return S.as<AstStatFor>(I) || S.as<AstStatForIn>(I) || S.as<AstStatWhile>(I) || S.as<AstStatRepeat>(I); };
		auto IsInLoop = [&](int I) {
			for (int P = S.parent(I); P >= 0 && !S.as<AstExprFunction>(P); P = S.parent(P))
				if (IsLoop(P))
					return true;
			return false;
		};
		auto Add = [&](int I, const char *Solution, const char *Advice) {
			int First = int(S.node(I)->location.begin.line) + 1;
			for (const Hint &H : Out)
				if (H.solution == Solution && H.line == First)
					return;
			Out.push_back({First, int(S.node(I)->location.end.line) + 1, Solution, Advice});
		};
		// What a loop walks: "points" for `for i = 1, #points` and for `in points`.
		auto Walked = [&](int I) -> std::string {
			AstExpr *E = nullptr;
			if (auto *L = S.as<AstStatFor>(I))
				E = withoutParentheses(L->to);
			if (auto *L = S.as<AstStatForIn>(I); L && L->values.size)
				E = withoutParentheses(L->values.data[0]);
			if (auto *C = E ? E->as<AstExprCall>() : nullptr)
				E = C->args.size ? C->args.data[0] : nullptr;
			if (auto *U = E ? E->as<AstExprUnary>() : nullptr)
				E = U->expr;
			return E ? S.canonical(E) : std::string();
		};
		for (int I = 0; I < S.size(); ++I) {
			if (IsLoop(I)) {
				std::string Text = S.text(S.node(I)), Table = Walked(I);
				auto Has = [&](const char *Word) { return Text.find(Word) != std::string::npos; };
				int Outer = S.parent(I);
				while (Outer >= 0 && !IsLoop(Outer) && !S.as<AstExprFunction>(Outer))
					Outer = S.parent(Outer);
				if (Outer >= 0 && IsLoop(Outer) && !Table.empty() && (Has(".Magnitude") || Has("vector.magnitude") || Has("vector.dot"))) {
					if (Walked(Outer) == Table)
						Add(Outer, "spatial-grid", "every pair is tested: a grid of cells visits only the neighbours");
					else if (!Walked(Outer).empty())
						Add(Outer, "influence-field", "every item tests every source: the sources can write into a grid that each item reads once");
				}
				if (Has("elocity") && (Has("amp") || Has("tiff")) && Has("1 - "))
					Add(I, "spring-bank", "a spring stepped by hand: the exact step shares four coefficients over all the springs and stays stable for any frame time");
			}
			if (auto *R = S.as<AstStatReturn>(I); R && R->list.size == 1 && S.functionOf(I) >= 0) {
				auto *Table = R->list.data[0]->as<AstExprTable>();
				bool IsTuple = Table && Table->items.size > 0 && Table->items.size <= 4;
				for (size_t K = 0; IsTuple && K < Table->items.size; ++K)
					IsTuple = Table->items.data[K].kind == AstExprTable::Item::Kind::List;
				if (IsTuple)
					Add(I, "", "a new table on every call: when the caller takes it apart at once, return the values themselves (return a, b)");
			}
			auto *C = S.as<AstExprCall>(I);
			if (!C)
				continue;
			// Only a local function is inlined.
			if (auto *Called = C->func->as<AstExprIndexName>(); Called && S.calledBuiltin(C).empty())
				for (int D = 0; D < S.size(); ++D)
					if (auto *F = S.as<AstStatFunction>(D); F && F->name->is<AstExprIndexName>() && F->name->as<AstExprIndexName>()->index == Called->index) {
						Add(I, "", "a function reached through a table is never inlined: a local function that does the work, called here and stored in the table, can be");
						break;
					}
			std::string Path = S.calledBuiltin(C), Method = C->self && C->func->is<AstExprIndexName>() ? C->func->as<AstExprIndexName>()->index.value : "";
			bool Repeats = S.functionOf(I) >= 0 || IsInLoop(I);
			if (Path == "table.sort" && Repeats)
				Add(I, "update-queue", "a sort on every call: when only the first items are used, a heap gives them without sorting the rest");
			if (Path == "table.remove" && C->args.size == 2 && Repeats)
				Add(I, "sparse-set", "removing from the middle moves everything after it: swap the last element into the hole, or use a sparse set when items are looked up by id");
			if (Path == "table.find" && IsInLoop(I))
				Add(I, "", "table.find walks the array on every turn: a table keyed by the value answers in one read");
			if ((Method.rfind("FindFirst", 0) == 0 || Method == "GetAttribute") && IsInLoop(I))
				Add(I, "", "an engine call on every turn for what seldom changes: read it once into a Lua table and update the table when it changes");
			if ((Method == "SetPosition" || Method == "SetVertexPosition") && IsInLoop(I))
				Add(I, "mesh-batch", "one engine call per vertex: one batched call per frame sends them all");
		}
		return Out;
	}
} // namespace lms
