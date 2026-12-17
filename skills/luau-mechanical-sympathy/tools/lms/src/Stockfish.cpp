//===--- Stockfish.cpp - Search for a faster program ------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Stockfish.h"

#include "Embedded.h"
#include "Runtime.h"
#include "Score.h"
#include "Verdict.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace lms {
	namespace {
		using State = std::map<std::string, std::vector<Leaf>>;

		constexpr double kMinimumGainPct = 0.5;
		constexpr double kMinimumConfidence = 0.75;

		constexpr size_t kQuietMoves = 12;
		constexpr size_t kStateLimit = 20000;
		constexpr double kMaxSecondsPerRun = 10.0;
		constexpr size_t kMaxBytes = size_t(1) << 30;

		std::vector<std::string> splitLines(const std::string &Text) {
			std::vector<std::string> Lines;
			std::stringstream In(Text);
			for (std::string Line; std::getline(In, Line);) {
				if (!Line.empty() && Line.back() == '\r')
					Line.pop_back();
				Lines.push_back(Line);
			}
			return Lines;
		}

		std::string shortened(std::string Text) {
			if (Text.size() > 60)
				Text = Text.substr(0, 57) + "...";
			return Text;
		}

		bool isNan(const Leaf &L) { return L.isNumber && std::isnan(L.number); }

		bool sameLeaf(const Leaf &A, const Leaf &B, Level L) {
			if (A.path != B.path || A.isNumber != B.isNumber)
				return false;
			if (A.value == B.value || (isNan(A) && isNan(B)))
				return true;
			if (!A.isNumber || L == Level::Safe)
				return false;
			// -0 and 0 are the same number.
			if (A.number == B.number)
				return true;
			return L == Level::Aggressive && std::fabs(A.number - B.number) <= 1e-5 * std::max({1.0, std::fabs(A.number), std::fabs(B.number)});
		}

		std::string difference(const State &A, const State &B, Level L, const std::set<std::string> &Unsteady) {
			for (const std::string Key : {"print", "result"})
				if (A.count(Key) != B.count(Key))
					return Key == "print" ? "what is printed" : "the returned values";
			for (const auto &[Key, Old] : A) {
				auto It = B.find(Key);
				if (It == B.end() || Unsteady.count(Key))
					continue;
				const std::vector<Leaf> &New = It->second;
				for (size_t I = 0; I < std::max(Old.size(), New.size()); ++I) {
					if (I >= New.size())
						return Old[I].path + " is missing, was " + shortened(Old[I].value);
					if (I >= Old.size())
						return New[I].path + " is new: " + shortened(New[I].value);
					if (Old[I].path != New[I].path)
						return "the keys of " + Key + ": " + Old[I].path + " became " + New[I].path;
					if (!sameLeaf(Old[I], New[I], L))
						return Old[I].path + " is " + shortened(New[I].value) + ", was " + shortened(Old[I].value);
				}
			}
			return {};
		}

		struct Position {
			std::string source;
			Score score;
			double own = 0;
			std::shared_ptr<State> state;
		};

		struct OutOfBudget {};

		class Engine {
		public:
			Engine(const Model &M, const SearchOptions &Options) : M(M), Options(Options), Judge(M), Started(std::chrono::steady_clock::now()) {
				Judge.verdict.noise = 0;
				for (double &Shared : Judge.verdict.nonCancel)
					Shared = 0;
			}

			double seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - Started).count(); }

			Position evaluate(const std::string &Source) {
				if (Evaluations >= Options.budget || seconds() > Options.seconds)
					throw OutOfBudget();
				++Evaluations;
				Position P;
				P.source = Source;
				int RunOffset = 0;
				std::string Program = joinWorkload(Source, Options.run, RunOffset);
				RuntimeOptions R;
				R.capture = true;
				R.maxSeconds = std::max(0.5, std::min(kMaxSecondsPerRun, Options.seconds - seconds()));
				R.maxBytes = kMaxBytes;
				Runtime Machine(R, embeddedMock());
				Machine.load(Program, Options.name);
				TraceMap Traced = Machine.run();
				P.score = score(M, Machine.functions(), Traced, ScoreOptions());
				for (auto [Line, Ns] : P.score.lines)
					if (Line <= RunOffset)
						P.own += std::max(Ns, 0.0);
				P.state = std::make_shared<State>(Machine.state(kStateLimit));
				return P;
			}

			Position begin(const std::string &Source) {
				Position A, B;
				try {
					A = evaluate(Source);
					B = evaluate(Source);
				} catch (OutOfBudget) {
					throw std::runtime_error("the budget has to allow at least two runs of the source");
				}
				for (const auto &[Key, Leaves] : *A.state) {
					if (!difference({{Key, Leaves}}, {{Key, (*B.state)[Key]}}, Level::Safe, {}).empty())
						Unsteady.insert(Key);
					else
						Compared += size_t(std::count_if(Leaves.begin(), Leaves.end(), [](const Leaf &L) { return !L.isFixed; }));
				}
				Noise = A.score.ns > 0 ? std::fabs(A.score.ns - B.score.ns) : 0;
				return A;
			}

			double gain(const Position &From, const Position &To) const { return From.score.ns - To.score.ns; }

			double confidence(const Position &From, const Position &To) const { return compare(Judge, From.score, To.score).confidence; }

			bool isBetter(const Position &From, const Position &To) const {
				double Gain = gain(From, To);
				return Gain > 4 * Noise && Gain >= 0.01 * kMinimumGainPct * From.own && confidence(From, To) >= kMinimumConfidence;
			}

			std::string changeOf(const Position &From, const Position &To) const { return difference(*From.state, *To.state, Options.level, Unsteady); }

			int evaluations() const { return Evaluations; }
			size_t compared() const { return Compared; }

			std::vector<std::string> warnings() const {
				std::vector<std::string> Out;
				if (Compared == 0)
					Out.push_back("The workload leaves nothing to compare, so no change was checked: print or return what the code computes.");
				for (const std::string &Key : Unsteady)
					Out.push_back("`" + Key + "` differs between two equal runs and was not compared.");
				return Out;
			}

		private:
			const Model &M;
			const SearchOptions &Options;
			Model Judge;
			std::chrono::steady_clock::time_point Started;
			int Evaluations = 0;
			std::set<std::string> Unsteady;
			size_t Compared = 0;
			double Noise = 0;
		};

		constexpr const char *kOwnRule = "yours";

		size_t countOf(const std::string &Text, const std::string &Find) {
			size_t Count = 0;
			for (size_t At = Text.find(Find); At != std::string::npos; At = Text.find(Find, At + Find.size()))
				++Count;
			return Count;
		}

		Move ownMove(const std::string &Source, const std::string &Find, const std::string &Option) {
			Move M;
			M.rule = kOwnRule;
			M.before = Find;
			M.after = Option;
			M.assumptions = {"only this workload was checked: the two must agree on every value the real callers pass"};
			for (size_t At = Source.find(Find); At != std::string::npos; At = Source.find(Find, At + Find.size())) {
				M.edits.push_back({At, At + Find.size(), Option});
				int First = 1 + int(std::count(Source.begin(), Source.begin() + long(At), '\n'));
				for (int L = First, Last = First + int(std::count(Find.begin(), Find.end(), '\n')); L <= Last; ++L)
					if (std::find(M.lines.begin(), M.lines.end(), L) == M.lines.end())
						M.lines.push_back(L);
			}
			return M;
		}

		void checkAlternatives(const std::string &Source, const std::vector<Alternative> &List) {
			for (const Alternative &A : List) {
				if (A.find.empty() || A.options.empty())
					throw std::runtime_error("every alternative needs `find` and at least one option");
				if (!countOf(Source, A.find))
					throw std::runtime_error("the source has no `" + shortened(A.find) + "`");
			}
		}

		//===----------------------------------------------------------------------===//
		// Search
		//===----------------------------------------------------------------------===//

		class Search {
		public:
			Search(const Model &M, const std::string &Source, const SearchOptions &Options) : M(M), Options(Options), E(M, Options), Current(E.begin(Source)) {}

			SearchResult run() {
				Position First = Current;
				SearchResult Out;
				try {
					while (singles() || together() || pairs())
						;
					Out.complete = true;
				} catch (OutOfBudget) {
				}
				Out.source = Current.source;
				Out.changes = std::move(Changes);
				Out.before = First.score.ns;
				Out.after = Current.score.ns;
				Verdict V = compare(M, First.score, Current.score);
				Out.confidence = Out.changes.empty() ? 0.5 : V.confidence;
				Out.evaluations = E.evaluations();
				Out.seconds = E.seconds();
				Out.compared = E.compared();
				Out.warnings = E.warnings();
				std::set<std::string> Left;
				for (const Move &Next : legalMoves(Current))
					Left.insert(Next.key());
				for (auto &[Key, R] : Rejected)
					if (Left.count(Key) && R.move.rule != kOwnRule)
						Out.rejections.push_back(std::move(R));
				std::stable_sort(Out.rejections.begin(), Out.rejections.end(), [&](const Rejection &A, const Rejection &B) { return reach(Current, A.move) > reach(Current, B.move); });
				std::vector<Rejection> Own = ownRejections(First, Out.changes);
				Out.rejections.insert(Out.rejections.begin(), Own.begin(), Own.end());
				Out.hints = hints();
				return Out;
			}

		private:
			const Model &M;
			const SearchOptions &Options;
			Engine E;
			Position Current;
			std::vector<Change> Changes;
			std::map<std::string, Rejection> Rejected;
			std::set<std::string> Known;
			std::map<std::string, std::pair<double, int>> History;
			std::vector<std::pair<Move, double>> Small, Quiet;

			std::vector<Rejection> ownRejections(const Position &First, const std::vector<Change> &Taken) const {
				std::vector<Rejection> Out;
				for (const Alternative &A : Options.alternatives)
					for (const std::string &Option : A.options) {
						Move Next = ownMove(First.source, A.find, Option);
						bool IsTaken = std::any_of(Taken.begin(), Taken.end(), [&](const Change &C) {
							return std::any_of(C.moves.begin(), C.moves.end(), [&](const Move &Played) { return Played.key() == Next.key(); });
						});
						if (IsTaken)
							continue;
						if (auto It = Rejected.find(Next.key()); It != Rejected.end())
							Out.push_back(It->second);
						else
							Out.push_back({Next, "not tried", "the search ended before its turn, or another change took its place"});
					}
				return Out;
			}

			double reach(const Position &P, const Move &Next) const {
				if (Next.rule == kOwnRule)
					return P.own;
				double Ns = 0;
				for (int Line : Next.lines)
					if (auto It = P.score.lines.find(Line); It != P.score.lines.end())
						Ns += std::max(It->second, 0.0);
				return Ns;
			}

			std::vector<Move> legalMoves(const Position &P) const {
				std::vector<Move> All = findMoves(P.source, Options.level, Options.run);
				for (const Alternative &A : Options.alternatives)
					for (const std::string &Option : A.options)
						if (countOf(P.source, A.find))
							All.push_back(ownMove(P.source, A.find, Option));
				std::set<std::string> Seen = {P.source};
				std::vector<Move> Out;
				for (Move &Next : All)
					if (reach(P, Next) >= 0.01 * kMinimumGainPct * P.own && Seen.insert(applyMove(P.source, Next)).second)
						Out.push_back(std::move(Next));
				auto Promise = [&](const Move &Next) {
					auto It = History.find(Next.rule);
					double Prior = It == History.end() ? 0.3 : (0.3 + It->second.first) / (1 + It->second.second);
					return reach(P, Next) * Prior;
				};
				std::stable_sort(Out.begin(), Out.end(), [&](const Move &A, const Move &B) { return Promise(A) > Promise(B); });
				return Out;
			}

			void reject(const Move &Next, std::string Reason, std::string Detail) { Rejected[Next.key()] = {Next, std::move(Reason), std::move(Detail)}; }

			std::optional<Position> play(const Position &From, const Move &Next) {
				Position To;
				auto &[Gained, Times] = History[Next.rule];
				++Times;
				try {
					To = E.evaluate(applyMove(From.source, Next));
				} catch (const std::runtime_error &Error) {
					reject(Next, "fails", Error.what());
					return std::nullopt;
				}
				if (std::string Change = E.changeOf(From, To); !Change.empty()) {
					reject(Next, "changes the result", Change);
					return std::nullopt;
				}
				double Gain = E.gain(From, To);
				if (!E.isBetter(From, To)) {
					char Detail[64];
					std::snprintf(Detail, sizeof(Detail), "%.1f%%", 100 * std::fabs(Gain) / std::max(From.own, 1e-9));
					bool IsSlower = E.isBetter(To, From);
					reject(Next, IsSlower ? "slower" : "no gain", IsSlower ? Detail : "");
					(Gain > 0 ? Small : Quiet).push_back({Next, Gain});
					return std::nullopt;
				}
				Gained += std::min(1.0, Gain / std::max(reach(From, Next), 1e-9));
				Rejected.erase(Next.key());
				return To;
			}

			void accept(std::vector<Move> Moves, Position To) {
				Changes.push_back({std::move(Moves), Current.score.ns, To.score.ns, E.confidence(Current, To)});
				Current = std::move(To);
			}

			std::optional<Move> again(const Position &P, const Move &Wanted) const {
				std::optional<Move> Best;
				for (Move &Next : legalMoves(P))
					if (Next.key() == Wanted.key() && (!Best || std::abs(Next.line() - Wanted.line()) < std::abs(Best->line() - Wanted.line())))
						Best = std::move(Next);
				return Best;
			}

			bool singles() {
				Small.clear();
				Quiet.clear();
				std::vector<Move> New, Old;
				for (Move &Next : legalMoves(Current))
					(Known.insert(Next.key()).second ? New : Old).push_back(std::move(Next));
				for (const std::vector<Move> *Batch : {&New, &Old}) {
					std::vector<std::pair<Move, Position>> Paying;
					try {
						for (const Move &Next : *Batch)
							if (std::optional<Position> To = play(Current, Next))
								Paying.push_back({Next, std::move(*To)});
					} catch (OutOfBudget) {
						if (!Paying.empty()) {
							auto Best = std::min_element(Paying.begin(), Paying.end(), [](const auto &A, const auto &B) { return A.second.score.ns < B.second.score.ns; });
							accept({Best->first}, std::move(Best->second));
						}
						throw;
					}
					if (Paying.empty())
						continue;
					std::stable_sort(Paying.begin(), Paying.end(), [](const auto &A, const auto &B) { return A.second.score.ns < B.second.score.ns; });
					accept({Paying[0].first}, std::move(Paying[0].second));
					for (size_t I = 1; I < Paying.size(); ++I)
						if (std::optional<Move> Next = again(Current, Paying[I].first))
							if (std::optional<Position> To = play(Current, *Next))
								accept({*Next}, std::move(*To));
					return true;
				}
				return false;
			}

			bool together() {
				if (Small.size() < 2)
					return false;
				std::vector<std::pair<Move, double>> Moves = std::move(Small);
				Small.clear();
				std::stable_sort(Moves.begin(), Moves.end(), [](const auto &A, const auto &B) { return A.second > B.second; });
				Position P = Current;
				std::vector<Move> Played;
				for (const auto &[Wanted, Gain] : Moves)
					if (std::optional<Move> Next = again(P, Wanted)) {
						P.source = applyMove(P.source, *Next);
						Played.push_back(std::move(*Next));
						P.own = 0;
					}
				if (Played.size() < 2)
					return false;
				Position To;
				try {
					To = E.evaluate(P.source);
				} catch (const std::runtime_error &) {
					return false;
				}
				if (!E.isBetter(Current, To) || !E.changeOf(Current, To).empty())
					return false;
				accept(std::move(Played), std::move(To));
				return true;
			}

			bool pairs() {
				std::set<std::string> Before;
				for (const Move &Next : legalMoves(Current))
					Before.insert(Next.key());
				std::vector<std::pair<Move, double>> First = Quiet;
				std::stable_sort(First.begin(), First.end(), [&](const auto &A, const auto &B) { return reach(Current, A.first) > reach(Current, B.first); });
				if (First.size() > kQuietMoves)
					First.resize(kQuietMoves);
				for (const auto &[Opening, Gain] : First) {
					Position Middle = Current;
					Middle.source = applyMove(Current.source, Opening);
					Middle.own = 0;
					for (const Move &Next : legalMoves(Middle)) {
						if (Before.count(Next.key()) || isUndo(Opening, Next))
							continue;
						Position To;
						try {
							To = E.evaluate(applyMove(Middle.source, Next));
						} catch (const std::runtime_error &) {
							continue;
						}
						if (!E.isBetter(Current, To) || !E.changeOf(Current, To).empty())
							continue;
						accept({Opening, Next}, std::move(To));
						return true;
					}
				}
				return false;
			}

			static bool isUndo(const Move &A, const Move &B) { return A.before == B.after && A.after == B.before; }

			double costOf(int First, int Last) const {
				double Ns = 0;
				for (auto It = Current.score.lines.lower_bound(First); It != Current.score.lines.end() && It->first <= Last; ++It)
					Ns += std::max(It->second, 0.0);
				return Ns;
			}

			std::vector<Hint> hints() const {
				std::vector<Hint> Out;
				for (Hint &H : findHints(Current.source))
					if (costOf(H.line, H.lastLine) >= 0.05 * Current.own)
						Out.push_back(std::move(H));
				constexpr std::string_view kMark = "-- remark: inlining failed: ";
				std::vector<std::string> Source = splitLines(Current.source), Waiting;
				size_t Next = 0;
				RuntimeOptions R;
				for (const std::string &Line : splitLines(compilerRemarks(Current.source, R))) {
					size_t At = Line.find_first_not_of(" \t");
					bool IsRemark = At != std::string::npos && Line.compare(At, 11, "-- remark: ") == 0 && (Next >= Source.size() || Source[Next] != Line);
					if (IsRemark) {
						if (Line.compare(At, kMark.size(), kMark) == 0)
							Waiting.push_back(Line.substr(At + kMark.size()));
						continue;
					}
					++Next;
					for (const std::string &Why : Waiting)
						if (costOf(int(Next), int(Next)) >= 0.05 * Current.own)
							Out.push_back({int(Next), int(Next), "", "the compiler does not inline the call here (" + Why + "). Inlining it by hand saves the call and grows the bytecode: your decision"});
					Waiting.clear();
				}
				return Out;
			}
		};
	} // namespace

	SearchResult searchFaster(const Model &M, const std::string &Source, const SearchOptions &Options) {
		if (std::string Error = syntaxError(Source); !Error.empty())
			throw std::runtime_error(Error);
		checkAlternatives(Source, Options.alternatives);
		return Search(M, Source, Options).run();
	}

	//===--------------------------------------------------------------------===//
	// caller alternatives
	//===--------------------------------------------------------------------===//

	AttemptResult tryAlternatives(const Model &M, const std::string &Source, const SearchOptions &Options) {
		const std::vector<Alternative> &Sites = Options.alternatives;
		checkAlternatives(Source, Sites);
		Engine E(M, Options);
		Position First = E.begin(Source);
		AttemptResult Out;
		Out.source = First.score.ns;
		std::set<std::vector<int>> Done;
		std::map<std::pair<size_t, int>, double> Alone;

		auto Run = [&](const std::vector<int> &Choice) {
			if (!Done.insert(Choice).second)
				return;
			std::string Text = Source;
			Attempt A;
			A.choice = Choice;
			try {
				for (size_t S = 0; S < Sites.size(); ++S) {
					if (Choice[S] < 0)
						continue;
					if (!countOf(Text, Sites[S].find))
						throw std::runtime_error("another option removed `" + shortened(Sites[S].find) + "`");
					Text = applyMove(Text, ownMove(Text, Sites[S].find, Sites[S].options[size_t(Choice[S])]));
				}
				if (std::string Error = syntaxError(Text); !Error.empty())
					throw std::runtime_error(Error);
				Position To = E.evaluate(Text);
				A.ns = To.score.ns;
				A.confidence = E.confidence(First, To);
				A.difference = E.changeOf(First, To);
				A.isSame = A.difference.empty();
			} catch (const std::runtime_error &Error) {
				A.ns = INFINITY;
				A.difference = std::string("fails: ") + Error.what();
			}
			Out.attempts.push_back(std::move(A));
		};

		Out.combinations = 1;
		for (const Alternative &A : Sites)
			Out.combinations = std::min<size_t>(Out.combinations * (A.options.size() + 1), 1000000);
		try {
			std::vector<int> None(Sites.size(), -1);
			for (size_t S = 0; S < Sites.size(); ++S)
				for (size_t O = 0; O < Sites[S].options.size(); ++O) {
					std::vector<int> Choice = None;
					Choice[S] = int(O);
					Run(Choice);
					Alone[{S, int(O)}] = Out.attempts.back().ns;
				}
			std::vector<std::pair<double, std::vector<int>>> Rest = {{0.0, {}}};
			constexpr size_t kBeam = 4096;
			for (size_t S = 0; S < Sites.size(); ++S) {
				std::vector<std::pair<double, std::vector<int>>> Longer;
				for (const auto &[Cost, Choice] : Rest)
					for (int O = -1; O < int(Sites[S].options.size()); ++O) {
						double Added = O < 0 ? 0.0 : Alone[{S, O}] - First.score.ns;
						if (!std::isfinite(Added))
							continue;
						Longer.push_back({Cost + Added, Choice});
						Longer.back().second.push_back(O);
					}
				std::sort(Longer.begin(), Longer.end());
				if (Longer.size() > kBeam)
					Longer.resize(kBeam);
				Rest = std::move(Longer);
			}
			Done.insert(None);
			for (const auto &[Cost, Choice] : Rest)
				Run(Choice);
		} catch (OutOfBudget) {
			Out.warnings.push_back("The budget ended after " + std::to_string(Out.attempts.size()) + " of " + std::to_string(Out.combinations - 1) + " combinations, most promising first.");
		}
		std::stable_sort(Out.attempts.begin(), Out.attempts.end(), [](const Attempt &A, const Attempt &B) { return A.isSame != B.isSame ? A.isSame : A.ns < B.ns; });
		Out.compared = E.compared();
		for (std::string &W : E.warnings())
			Out.warnings.push_back(std::move(W));
		return Out;
	}

	//===--------------------------------------------------------------------===//
	// Questions about one expression
	//===--------------------------------------------------------------------===//

	namespace {
		struct Kind {
			const char *name;
			const char *ordinary;
			const char *edges;
		};

		constexpr Kind kKinds[] = {
			{"number", "(math.random() - 0.5) * 2000", "{0, -0, 1, -1, 0.5, -0.5, 1.5, -1.5, 2.5, 1e15, -1e15, 2 ^ 53, 1e300, math.huge, -math.huge, 0 / 0}"},
			{"positive", "math.random() * 1000 + 0.001", "{0.001, 0.5, 1, 1.5, 2.5, 255, 1e6, 1e15}"},
			{"integer", "math.random(-1000, 1000)", "{0, 1, -1, 2, -2, 7, -7, 255, 256, -256, 65536, 2 ^ 31 - 1, -2 ^ 31, 2 ^ 32}"},
			{"index", "math.random(1, 256)", "{1, 2, 3, 127, 128, 255, 256}"},
			{"unit", "math.random()", "{0, 0.25, 0.5, 0.75, 1}"},
			{"string", "string.rep(string.char(math.random(97, 122)), math.random(1, 12))", "{\"\", \"a\", \"abc\", \"10\", \"ab cd\", \"\\0\\255\"}"},
			{"vector", "vector.create((math.random() - 0.5) * 200, (math.random() - 0.5) * 200, (math.random() - 0.5) * 200)",
				"{vector.zero, vector.one, vector.create(1, 0, 0), vector.create(-1, -2, -3), vector.create(1e-20, 0, 0), vector.create(1e15, 1, -1e15)}"},
			{"boolean", "math.random() < 0.5", "{true, false}"},
		};

		std::string inputCode(const Question &Q) {
			std::string Out = "local _ordinary, _edges = {}, {} ";
			for (const auto &[Name, What] : Q.inputs) {
				auto Known = std::find_if(std::begin(kKinds), std::end(kKinds), [&, Wanted = What](const Kind &K) { return Wanted == K.name; });
				if (Known == std::end(kKinds))
					Out += "do local given = " + What + " table.insert(_edges, given) table.insert(_ordinary, function(i) return given[(i - 1) % #given + 1] end) end ";
				else
					Out += "table.insert(_edges, " + std::string(Known->edges) + ") table.insert(_ordinary, function() return " + Known->ordinary + " end) ";
			}
			Out += "local _count = 1 for _, list in _edges do _count *= #list end _count = math.min(_count, 256) ";
			for (size_t I = 0; I < Q.inputs.size(); ++I) {
				std::string Name = Q.inputs[I].first, N = std::to_string(I + 1);
				Out += "local _" + Name + ", _edge_" + Name + " = {}, {} for i = 1, 256 do _" + Name + "[i] = _ordinary[" + N + "](i) end ";
				Out += "do local step = 1 for k = 1, " + std::to_string(I) + " do step *= #_edges[k] end ";
				Out += "for i = 1, _count do _edge_" + Name + "[i] = _edges[" + N + "][(i - 1) // step % #_edges[" + N + "] + 1] end end ";
			}
			return Out;
		}
	} // namespace

	std::vector<OptionAnswer> answerQuestion(const Model &M, const Question &Q) {
		if (Q.options.empty())
			throw std::runtime_error("a question needs `options`");
		std::string Names, Values, EdgeValues;
		for (const auto &[Name, What] : Q.inputs) {
			std::string Comma = Names.empty() ? "" : ", ";
			Names += Comma + Name;
			Values += Comma + "_" + Name + "[_i]";
			EdgeValues += Comma + "_edge_" + Name + "[_i]";
		}
		std::string Load = Names.empty() ? "" : "local " + Names + " = " + Values, LoadEdge = Names.empty() ? "" : "local " + Names + " = " + EdgeValues;

		struct Ran {
			double ns = 0;
			State state;
		};
		auto Measure = [&](const std::string &Option) {
			bool Expression = isExpression(Option);
			std::string Text = inputCode(Q) + "\n" + Q.setup + "\n";
			int First = 0, Last = 0, BodyFirst = 1, BodyLast = 0;
			auto Lines = [&] { return int(std::count(Text.begin(), Text.end(), '\n')); };
			if (!Expression) {
				BodyFirst = Lines() + 1;
				Text += "local function _option(" + Names + ")\n" + Option + "\nend\n";
				BodyLast = Lines();
			}
			std::string Value = Expression ? Option : "_option(" + Names + ")";
			Text += "local _results = table.create(256)\nfor _i = 1, 256 do\n" + Load + "\n";
			First = Lines() + 1;
			Text += "local _value = " + Value + "\n_results[_i] = _value\n";
			Last = Lines();
			Text += "end\nlocal _atEdges = {}\nfor _i = 1, _count do\n" + LoadEdge + "\nlocal _ok, _value = pcall(function() return " + Value +
				"\nend)\n_atEdges[_i] = if not _ok then \"an error\" elseif _value == nil then \"nil\" else _value\nend\n";
			RuntimeOptions R;
			R.capture = true;
			R.maxSeconds = kMaxSecondsPerRun;
			R.maxBytes = kMaxBytes;
			Runtime Machine(R, embeddedMock());
			Machine.load(Text, "option");
			TraceMap Traced = Machine.run();
			Score Cost = score(M, Machine.functions(), Traced, ScoreOptions());
			Ran Out;
			for (auto [Line, Ns] : Cost.lines)
				if (Line >= First && Line <= Last)
					Out.ns += Ns / 256;
			double Calls = 256;
			Out.state = Machine.state(kStateLimit);
			if (auto It = Out.state.find("_count"); It != Out.state.end())
				Calls += It->second[0].number;
			for (auto [Line, Ns] : Cost.lines)
				if (Line >= BodyFirst && Line <= BodyLast)
					Out.ns += Ns / Calls;
			return Out;
		};

		double Empty = Measure("nil").ns;
		std::vector<OptionAnswer> Out;
		std::optional<Ran> Reference;
		auto Arguments = [&](const State &From, const std::string &Path, const char *Prefix) {
			std::string Index = Path.substr(Path.find('['), Path.find(']') - Path.find('[') + 1), Text;
			for (const auto &[Name, What] : Q.inputs) {
				std::string Key = Prefix + Name, Value;
				auto It = From.find(Key);
				if (It == From.end())
					continue;
				for (const Leaf &L : It->second)
					if (L.path.compare(0, Key.size() + Index.size(), Key + Index) == 0)
						Value += (Value.empty() ? "" : ", ") + shortened(L.value);
				Text += (Text.empty() ? "" : ", ") + Name + " = " + Value;
			}
			return Text;
		};
		for (const std::string &Option : Q.options) {
			OptionAnswer A;
			A.option = Option;
			try {
				Ran Result = Measure(Option);
				A.ns = std::max(Result.ns - Empty, 0.0);
				if (!Reference) {
					Reference = std::move(Result);
				} else {
					for (bool IsEdge : {false, true}) {
						const char *Key = IsEdge ? "_atEdges" : "_results";
						const std::vector<Leaf> &Old = Reference->state[Key], &New = Result.state[Key];
						std::set<std::string> Shown;
						for (size_t I = 0; I < std::min(Old.size(), New.size()); ++I) {
							if (sameLeaf(Old[I], New[I], Level::Safe))
								continue;
							(IsEdge ? A.isSameOnEdges : A.isSameOnOrdinary) = false;
							std::string Where = Arguments(Reference->state, Old[I].path, IsEdge ? "_edge_" : "_");
							if (Shown.size() < 3 && Shown.insert(Where).second)
								A.differences.push_back((Where.empty() ? "" : Where + ": ") + shortened(New[I].value) + ", not " + shortened(Old[I].value));
						}
						if (Old.size() != New.size())
							(IsEdge ? A.isSameOnEdges : A.isSameOnOrdinary) = false;
					}
				}
			} catch (const std::runtime_error &Error) {
				A.error = Error.what();
				A.isSameOnOrdinary = A.isSameOnEdges = false;
			}
			Out.push_back(std::move(A));
		}
		return Out;
	}

	//===--------------------------------------------------------------------===//
	// Diff
	//===--------------------------------------------------------------------===//

	std::string unifiedDiff(const std::string &Before, const std::string &After) {
		std::vector<std::string> A = splitLines(Before), B = splitLines(After);
		size_t Head = 0, Tail = 0;
		while (Head < A.size() && Head < B.size() && A[Head] == B[Head])
			++Head;
		while (Tail < A.size() - Head && Tail < B.size() - Head && A[A.size() - 1 - Tail] == B[B.size() - 1 - Tail])
			++Tail;
		size_t Rows = A.size() - Head - Tail, Columns = B.size() - Head - Tail;
		if (Rows == 0 && Columns == 0) return {};
		std::vector<std::vector<int>> Common(Rows + 1, std::vector<int>(Columns + 1, 0));
		for (size_t I = Rows; I-- > 0;)
			for (size_t J = Columns; J-- > 0;)
				Common[I][J] = A[Head + I] == B[Head + J] ? Common[I + 1][J + 1] + 1 : std::max(Common[I + 1][J], Common[I][J + 1]);
		struct Row {
			char mark;
			size_t a, b;
			const std::string *text;
		};
		std::vector<Row> All;
		for (size_t I = 0; I < Head; ++I)
			All.push_back({' ', I, I, &A[I]});
		size_t I = 0, J = 0;
		while (I < Rows || J < Columns) {
			if (I < Rows && J < Columns && A[Head + I] == B[Head + J]) {
				All.push_back({' ', Head + I, Head + J, &A[Head + I]});
				++I;
				++J;
			} else if (J >= Columns || (I < Rows && Common[I + 1][J] >= Common[I][J + 1])) {
				All.push_back({'-', Head + I, Head + J, &A[Head + I]});
				++I;
			} else {
				All.push_back({'+', Head + I, Head + J, &B[Head + J]});
				++J;
			}
		}
		for (size_t T = 0; T < Tail; ++T)
			All.push_back({' ', Head + Rows + T, Head + Columns + T, &A[Head + Rows + T]});
		std::string Out;
		constexpr size_t kAround = 2;
		for (size_t R = 0; R < All.size();) {
			if (All[R].mark == ' ') {
				++R;
				continue;
			}
			size_t First = R > kAround ? R - kAround : 0, Last = R;
			for (size_t K = R; K < All.size() && K <= Last + 2 * kAround; ++K)
				if (All[K].mark != ' ')
					Last = K;
			Last = std::min(Last + kAround + 1, All.size());
			size_t Old = 0, New = 0;
			std::string Text;
			for (size_t K = First; K < Last; ++K) {
				Old += All[K].mark != '+';
				New += All[K].mark != '-';
				Text += All[K].mark + *All[K].text + "\n";
			}
			Out += "@@ -" + std::to_string(All[First].a + 1) + "," + std::to_string(Old) + " +" + std::to_string(All[First].b + 1) + "," + std::to_string(New) + " @@\n" + Text;
			R = Last;
		}
		return Out;
	}
} // namespace lms