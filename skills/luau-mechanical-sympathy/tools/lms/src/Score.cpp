//===--- Score.cpp - Cost of an executed Luau program -----------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Cost = sum over basic blocks of (executions x steady-state block cost from the simulator) + per-instruction extras the bytecode does not show: allocation, mispredictions, data-dependent slow paths, metatable and Roblox API access paths, C functions.
//===----------------------------------------------------------------------===//

#include "Score.h"

#include "Simulator.h"

#include "lobject.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <unordered_set>

namespace lms {
	namespace {
		//===----------------------------------------------------------------------===//
		// Control flow
		//===----------------------------------------------------------------------===//

		using Range = std::pair<size_t, size_t>;

		std::vector<Range> basicBlocks(const std::vector<Instr> &Code) {
			std::unordered_set<int> Targets;
			for (const Instr &I : Code)
				if (I.target >= 0 && !isBuiltinFastCall(I.op))
					Targets.insert(I.target);
			std::set<size_t> Leaders = {0};
			for (size_t K = 0; K < Code.size(); ++K) {
				if (Targets.count(Code[K].pc))
					Leaders.insert(K);
				if (isControl(Code[K].op))
					Leaders.insert(K + 1);
			}
			std::vector<size_t> Cuts;
			for (size_t L : Leaders)
				if (L < Code.size())
					Cuts.push_back(L);
			Cuts.push_back(Code.size());
			std::vector<Range> Blocks;
			for (size_t K = 0; K + 1 < Cuts.size(); ++K)
				Blocks.emplace_back(Cuts[K], Cuts[K + 1]);
			return Blocks;
		}

		std::vector<bool> fastCallFallbacks(const std::vector<Instr> &Code) {
			std::vector<bool> Fallback(Code.size(), false);
			for (size_t K = 0; K < Code.size(); ++K) {
				if (!isBuiltinFastCall(Code[K].op))
					continue;
				for (size_t J = K + 1; J < Code.size() && Code[J].pc != Code[K].target; ++J)
					Fallback[J] = true;
			}
			return Fallback;
		}

		size_t indexOfPc(const std::vector<Instr> &Code, int Pc) {
			for (size_t K = 0; K < Code.size(); ++K)
				if (Code[K].pc == Pc)
					return K;
			return Code.size();
		}

		std::string variantKey(const Proto *P, const Instr &I) {
			if (I.op == LOP_POWK) {
				const double *K = numberConstant(P, I.c);
				if (K && *K == 2.0)
					return "POWK_2";
				if (K && *K == 0.5)
					return "POWK_0.5";
				if (K && *K == 3.0)
					return "POWK_3";
				return "POWK_GENERIC";
			}
			if (I.op == LOP_FORGLOOP && (I.aux & 0x80000000u))
				return "FORGLOOP_IPAIRS";
			return {};
		}

		std::string formatCount(double N) {
			char Buf[32];
			std::snprintf(Buf, sizeof(Buf), "%g", N);
			return Buf;
		}

		//===----------------------------------------------------------------------===//
		// Scorer
		//===----------------------------------------------------------------------===//

		class FunctionScorer {
		public:
			FunctionScorer(const Model &M, const Function &F, const SiteTable &Sites, const std::vector<size_t> &SiteOf,
				bool IsStatic, Score &Out)
				: M(M), F(F), Sites(Sites), SiteOf(SiteOf), IsStatic(IsStatic), Out(Out) {}

			void run() {
				Fallback = fastCallFallbacks(F.code);
				scoreBlocks();
				scoreInstructions();
			}

		private:
			const Model &M;
			const Function &F;
			const SiteTable &Sites;
			const std::vector<size_t> &SiteOf;
			bool IsStatic;
			Score &Out;
			std::vector<bool> Fallback;

			const Site &site(size_t K) const { return Sites[SiteOf[K]]; }

			void add(int Line, double Ns, Category C) {
				Out.lines[Line] += Ns;
				Out.categories[size_t(C)] += Ns;
				Out.ns += Ns;
			}

			void charge(const Instr &I, double Ns, Category C, const char *Kind = nullptr, std::string Detail = {}) {
				if (Ns == 0.0)
					return;
				Ns *= M.scale[size_t(C)];
				add(I.line, Ns, C);
				if (Kind)
					Out.flags.push_back(Flag{Kind, I.line, opName(modelOp(I.op)), std::move(Detail), Ns});
			}

			void scoreBlocks() {
				for (auto [Begin, End] : basicBlocks(F.code)) {
					size_t First = Begin;
					while (First < End && Fallback[First])
						++First;
					if (First == End)
						continue;
					double Count = site(First).count;
					if (Count == 0.0)
						continue;
					std::vector<Step> Steps = linearize(F.proto, F.code, Begin, End);
					double Issue = 0.0;
					for (Step &S : Steps) {
						if (std::string V = variantKey(F.proto, *S.instr); !V.empty())
							S.key = V;
						S.cost = &M.op(S.key, S.base);
						Issue += S.cost->issue;
					}
					double Cost = Count > 1 ? simulateSteady(Steps, M) : simulateOnce(Steps, M);
					double Weight = Issue != 0.0 ? Issue : 1.0;
					// CONCAT's share of the block (by issue cost) is string building: memory-bound, it does not speed up with the core like the rest, so it is its own category.
					double StringShare = 0.0;
					for (const Step &S : Steps)
						if (S.base == "CONCAT")
							StringShare += S.cost->issue / Weight;
					StringShare = std::min(StringShare, 1.0);
					double IssuePart = std::min(Issue, Cost) * (1 - StringShare) * M.scale[size_t(Category::VmIssue)];
					double StallPart = std::max(Cost - Issue, 0.0) * (1 - StringShare) * M.scale[size_t(Category::VmStall)];
					double StringPart = Cost * StringShare * M.scale[size_t(Category::Strings)];
					double VmFactor = StringShare < 1.0 ? (IssuePart + StallPart) / (Cost * (1 - StringShare)) : 1.0;
					for (const Step &S : Steps) {
						double Factor = S.base == "CONCAT" ? M.scale[size_t(Category::Strings)] : VmFactor;
						Out.lines[S.instr->line] += Count * Cost * Factor * S.cost->issue / Weight;
					}
					Out.categories[size_t(Category::VmIssue)] += Count * IssuePart;
					Out.categories[size_t(Category::VmStall)] += Count * StallPart;
					Out.categories[size_t(Category::Strings)] += Count * StringPart;
					Out.ns += Count * (IssuePart + StallPart + StringPart);
				}
			}

			void scoreInstructions() {
				int PendingNamecall = -1;
				for (size_t K = 0; K < F.code.size(); ++K) {
					const Instr &I = F.code[K];
					const Site &S = site(K);
					LuauOpcode Op = modelOp(I.op);
					if (S.count == 0.0) {
						if (Op == LOP_NAMECALL)
							PendingNamecall = -1;
						continue;
					}
					scoreExtras(K, I, S, PendingNamecall < 0);
					if (Op == LOP_NAMECALL)
						PendingNamecall = int(K);
					else if (!(Op == LOP_MOVE || Op == LOP_LOADK || Op == LOP_LOADN || Op == LOP_LOADB || Op == LOP_LOADNIL ||
							Op == LOP_GETIMPORT || Op == LOP_GETUPVAL))
						PendingNamecall = -1;
				}
			}

			void scoreExtras(size_t K, const Instr &I, const Site &S, bool StandaloneCall) {
				LuauOpcode Op = modelOp(I.op);
				std::string OpName = opName(Op);
				double Count = S.count;
				std::string Name = memberName(F.proto, I);

				if (Fallback[K])
					charge(I, Count * M.op(OpName, OpName).issue, Category::Calls);
				// string.format and table.concat are priced by what they build.
				bool Builds = Op == LOP_CONCAT || S.work(StringWork::Format) != 0.0 || S.work(StringWork::Join) != 0.0;
				if (Builds)
					scoreStrings(I, S);
				if (S.cCalls != 0.0 && !Builds) {
					double Each = M.cfunctions.get(S.callee);
					charge(I, S.cCalls * Each, Category::Calls, Each > 50 ? "ccall" : nullptr,
						"C function " + S.callee + " x" + formatCount(S.cCalls));
				}
				if ((Op == LOP_JUMPIF || Op == LOP_JUMPIFNOT || Op == LOP_JUMPIFNOTLT || Op == LOP_JUMPIFNOTEQ) &&
						S.taken != 0.0) {
					std::string Key = OpName + "_TAKEN";
					if (M.variants.contains(Key))
						charge(I, S.taken * (M.variants.get(Key) - M.op(OpName, OpName).issue), Category::Branch);
				}
				scoreAllocation(I, S);
				if (S.mispredicted != 0.0)
					charge(I, S.mispredicted * M.mispredictNs, Category::Branch,
						S.mispredicted / Count > 0.05 ? "mispredict" : nullptr,
						formatCount(std::round(100 * S.mispredicted / Count)) + "% of " + formatCount(Count));
				if (S.subnormal != 0.0)
					charge(I, S.subnormal * M.subnormalNs, Category::Data, "subnormal",
						formatCount(S.subnormal) + " subnormal operands");
				if (S.slowPath != 0.0)
					charge(I, S.slowPath * M.slowPathNs, Category::Data, "slowpath",
						formatCount(S.slowPath) + " non-fast-path executions");
				if (S.hashNumericKeys != 0.0)
					charge(I, S.hashNumericKeys * M.hashNumericKeyNs, Category::Index, "hashkey",
						formatCount(S.hashNumericKeys) + " numeric keys outside the array part");
				scoreAccessPaths(I, S, Name);
				scoreRobloxApi(I, S, Name, StandaloneCall);
				if (Op == LOP_GETGLOBAL || Op == LOP_SETGLOBAL)
					Out.flags.push_back(Flag{"global", I.line, OpName, "global access (use a local / GETIMPORT)", 0.0});
			}

			void scoreStrings(const Instr &I, const Site &S) {
				std::array<double, kStringWorkCount> Work = S.strings;
				auto At = [&](StringWork W) -> double & { return Work[size_t(W)]; };
				if (IsStatic) {
					// Nothing ran: the pieces are in the instruction, and the result is taken as a 16-byte string without numbers.
					At(StringWork::Piece) = S.count * (I.c - I.b + 1);
					At(StringWork::Byte) = S.count * 16;
				}
				double Ns = 0.0;
				for (size_t W = 0; W < kStringWorkCount; ++W)
					if (Work[W] != 0.0)
						Ns += Work[W] * M.strings.get(stringWorkName(StringWork(W)));
				double Numbers = At(StringWork::Number) + At(StringWork::FormatNumber) + At(StringWork::FormatInteger) +
					At(StringWork::FormatFloat) + At(StringWork::JoinNumber);
				char Buf[128];
				std::snprintf(Buf, sizeof(Buf), "%s: %.0f bytes hashed, %.3g numbers converted, on average", modelOp(I.op) == LOP_CONCAT ? ".." : S.callee.c_str(),
					(At(StringWork::Byte) + 12 * At(StringWork::Block)) / S.count, Numbers / S.count);
				charge(I, Ns, Category::Strings, Ns > 50 * S.count ? "string" : nullptr, Buf);
			}

			void scoreAllocation(const Instr &I, const Site &S) {
				double Bytes = S.allocBytes, Blocks = S.allocBlocks, Count = S.count;
				if (IsStatic && (I.op == LOP_NEWTABLE || I.op == LOP_DUPTABLE)) {
					Bytes = 64 * Count;
					Blocks = (I.op == LOP_NEWTABLE && I.aux != 0 ? 2 : 1) * Count;
				}
				if (Bytes == 0.0)
					return;
				Out.allocation.bytes += Bytes;
				Out.allocation.blocks += Blocks;
				char Buf[64];
				std::snprintf(Buf, sizeof(Buf), "%.0f B x %s", Bytes / Count, formatCount(Count).c_str());
				std::string Detail = Buf;
				if (Count >= 8 && Blocks >= Count) {
					Out.allocation.repeatedSites += 1;
					Detail += " (allocates on every execution: reuse, hoist or table.clear)";
				} else if (Count >= 8 && Blocks >= 2 && modelOp(I.op) != LOP_NEWTABLE && modelOp(I.op) != LOP_DUPTABLE) {
					Detail += " (" + formatCount(Blocks) + " regrowths: presize with table.create or reuse the table)";
				}
				charge(I, M.allocPerByteNs * Bytes + M.allocPerBlockNs * std::max(0.0, Blocks - Count), Category::Alloc,
					"alloc", Detail);
			}

			void scoreAccessPaths(const Instr &I, const Site &S, const std::string &Name) {
				bool Namecall = modelOp(I.op) == LOP_NAMECALL;
				if (double N = S.event(Event::IndexTable); N != 0.0) {
					double Each = Namecall && N <= S.count ? M.events.get("index_table_namecall") : M.events.get("index_table");
					charge(I, N * Each, Category::Index, "__index",
						formatCount(N) + " lookups through __index tables (" + Name + ")");
				}
				if (double N = S.event(Event::IndexFunction); N != 0.0)
					charge(I, N * M.events.get("index_fn"), Category::Index, "__index_fn",
						formatCount(N) + " __index/__newindex function calls");
				if (double N = S.event(Event::KeyMiss); N != 0.0)
					charge(I, N * M.events.get("key_miss"), Category::Index);
				if (double N = S.event(Event::VectorMember); N != 0.0)
					charge(I, N * M.events.get(Namecall ? "vector_namecall" : "vector_prop"), Category::Index, "vector_member",
						"vector ." + Name + " via metatable (use vector.* / X,Y,Z)");
				if (double N = S.event(Event::LengthString); N != 0.0)
					charge(I, N * M.events.get("len_string"), Category::VmIssue);
			}

			void scoreRobloxApi(const Instr &I, const Site &S, const std::string &Name, bool StandaloneCall) {
				const ApiCosts &Api = M.api;
				if (double N = S.event(Event::ApiGet); N != 0.0) {
					std::string Key = Api.get.contains(Name) ? Name : Api.signals.count(Name) ? "_event" : "_default";
					charge(I, N * Api.get.get(Key), Category::RobloxApi, "api", "read ." + Name + " x" + formatCount(N));
				}
				if (double N = S.event(Event::ApiSet); N != 0.0)
					charge(I, N * Api.set.get(Name), Category::RobloxApi, "api", "write ." + Name + " x" + formatCount(N));
				if (double N = S.event(Event::ApiCall); N != 0.0)
					charge(I, N * Api.call.get(Name), Category::RobloxApi, "api", ":" + Name + "() x" + formatCount(N));
				if (double N = S.event(Event::CFrameGet); N != 0.0) {
					if (modelOp(I.op) == LOP_NAMECALL)
						charge(I, N * Api.cframeCall.get(Name), Category::RobloxApi, "api",
							"CFrame:" + Name + "() x" + formatCount(N));
					else
						charge(I, N * Api.cframeGet, Category::RobloxApi);
				}
				if (double N = S.event(Event::ApiArith); N != 0.0)
					charge(I, N * Api.arith, Category::RobloxApi, "api", "CFrame*CFrame arithmetic x" + formatCount(N));
				if (double N = S.event(Event::ApiArithVector); N != 0.0)
					charge(I, N * Api.arithVector, Category::RobloxApi, "api", "CFrame*Vector3 arithmetic x" + formatCount(N));
				if (double N = S.event(Event::MockCall); N != 0.0 && StandaloneCall) {
					double Each = Api.call.contains(S.callee) ? Api.call.get(S.callee) : Api.ctor.get(S.callee);
					charge(I, N * Each, Category::RobloxApi, "api", S.callee + " x" + formatCount(N));
				}
			}
		};
	} // namespace

	SiteTable staticSites(const Function &F, double Trip) {
		std::vector<int> Depth(F.code.size(), 0);
		for (size_t K = 0; K < F.code.size(); ++K) {
			const Instr &I = F.code[K];
			if (!isLoopBack(I.op))
				continue;
			size_t Target = indexOfPc(F.code, I.target);
			if (Target <= K)
				for (size_t J = Target; J <= K; ++J)
					Depth[J] += 1;
		}
		SiteTable Sites(F.code.empty() ? 0 : size_t(F.code.back().pc) + 2);
		for (size_t K = 0; K < F.code.size(); ++K) {
			Site &S = Sites[size_t(F.code[K].pc)];
			S.count = std::pow(Trip, Depth[K]);
			S.taken = isConditional(F.code[K].op) ? S.count / 2 : 0.0;
		}
		return Sites;
	}

	Score score(const Model &M, const std::vector<Function> &Functions, const TraceMap &Traced,
		const ScoreOptions &Options) {
		Score Out;
		const SiteTable Empty;
		for (const Function &F : Functions) {
			SiteTable Static;
			const SiteTable *Sites = &Empty;
			if (Options.isStatic) {
				Static = staticSites(F, Options.trip);
				Sites = &Static;
			} else if (auto It = Traced.find(F.proto); It != Traced.end()) {
				Sites = &It->second;
			} else {
				continue;
			}
			std::vector<size_t> SiteOf;
			for (const Instr &I : F.code)
				SiteOf.push_back(size_t(I.pc));
			FunctionScorer(M, F, *Sites, SiteOf, Options.isStatic, Out).run();
		}
		return Out;
	}
} // namespace lms