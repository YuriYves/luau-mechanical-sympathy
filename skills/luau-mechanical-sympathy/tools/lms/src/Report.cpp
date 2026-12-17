//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Report.h"
#include "lobject.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <utility>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	namespace {
		using json::Value;

		std::vector<std::pair<int, double>> hottestLines(const Score &S) {
			std::vector<std::pair<int, double>> Lines;
			for (const auto &[Line, Ns] : S.lines)
				if (Ns > 0) Lines.emplace_back(Line, Ns);
			std::stable_sort(Lines.begin(), Lines.end(), [](const auto &A, const auto &B) { return A.second > B.second; });
			return Lines;
		}

		std::string trim(const std::string &S) {
			size_t B = S.find_first_not_of(" \t\r");
			if (B == std::string::npos) return {};
			size_t E = S.find_last_not_of(" \t\r");
			return S.substr(B, E - B + 1);
		}

		std::string lineLabel(const ScoredFile &F, int Line, std::string &Code) {
			const std::vector<std::string> *Lines = &F.sourceLines;
			std::string Label = "line " + std::to_string(Line);
			if (Line >= kModuleLineStride) {
				size_t Index = size_t(Line / kModuleLineStride) - 1;
				Line %= kModuleLineStride;
				if (Index < F.modules.size()) {
					Lines = &F.modules[Index].lines;
					Label = F.modules[Index].name + ":" + std::to_string(Line);
				}
			}
			Code = Line > 0 && size_t(Line) <= Lines->size() ? trim((*Lines)[size_t(Line) - 1]) : std::string();
			return Label;
		}

		double frameShare(double Ns, double Hz) { return 100.0 * Ns / (1e9 / Hz); }
	} // namespace
	
	std::string format(const char *Format, ...) {
		va_list Args, Again;
		va_start(Args, Format);
		va_copy(Again, Args);
		std::string Out(size_t(std::max(std::vsnprintf(nullptr, 0, Format, Args), 0)), '\0');
		std::vsnprintf(Out.data(), Out.size() + 1, Format, Again);
		va_end(Again);
		va_end(Args);
		return Out;
	}
	
	std::string formatTime(double Ns) { return Ns >= 1e6 ? format("%.2f ms", Ns / 1e6) : Ns >= 1e3 ? format("%.2f us", Ns / 1e3) : format("%.1f ns", Ns); }

	//===----------------------------------------------------------------------===//
	// JSON
	//===----------------------------------------------------------------------===//

	Value scoreToJson(const Model &M, const Score &S, const ReportOptions &Options) {
		double Unit = M.unitNs;
		Value Out = Value::makeObject();
		
		Out.set("cycles", Value::makeNumber(S.ns / Unit));
		Out.set("ns", Value::makeNumber(S.ns));
		Out.set("per_call_ns", Value::makeNumber(S.ns / Options.callsPerRun));
		Out.set("frame_pct", Value::makeNumber(frameShare(S.ns / Options.callsPerRun, Options.frameHz)));

		Value &Breakdown = Out.set("breakdown", Value::makeObject());
		for (size_t C = 0; C < kCategoryCount; ++C)
			if (S.categories[C] != 0.0) Breakdown.set(categoryName(Category(C)), Value::makeNumber(S.categories[C] / Unit));

		Value &Lines = Out.set("lines", Value::makeArray());
		for (auto [Line, Ns] : hottestLines(S)) {
			Value Row = Value::makeArray();
			Row.push(Value::makeNumber(Line));
			Row.push(Value::makeNumber(Ns / Unit));
			Lines.push(std::move(Row));
		}
		
		Value &Flags = Out.set("flags", Value::makeArray());
		for (const Flag &F : S.flags) {
			Value Row = Value::makeObject();
			Row.set("kind", Value::makeString(F.kind));
			Row.set("line", Value::makeNumber(F.line));
			Row.set("op", Value::makeString(F.op));
			Row.set("detail", Value::makeString(F.detail));
			Row.set("cycles", Value::makeNumber(F.ns / Unit));
			Flags.push(std::move(Row));
		}

		Value &Alloc = Out.set("allocation", Value::makeObject());
		Alloc.set("bytes", Value::makeNumber(S.allocation.bytes));
		Alloc.set("blocks", Value::makeNumber(S.allocation.blocks));
		Alloc.set("repeated_sites", Value::makeNumber(S.allocation.repeatedSites));
		return Out;
	}

	Value verdictToJson(const Verdict &V, const std::string &PathA, const std::string &PathB) {
		Value Out = Value::makeObject();
		Out.set("verdict", Value::makeString(V.label()));
		if (V.faster >= 0) {
			Out.set("faster", Value::makeString(V.faster == 0 ? "A" : "B"));
			Out.set("faster_file", Value::makeString(V.faster == 0 ? PathA : PathB));
		}
		Out.set("confidence", Value::makeNumber(V.confidence));
		Out.set("diff_pct", Value::makeNumber(V.differencePct));
		Out.set("error_pct", Value::makeNumber(V.errorPct));
		return Out;
	}

	Value traceToJson(const std::vector<Function> &Functions, const TraceMap &Traced, int OptLevel) {
		Value Out = Value::makeObject();
		Out.set("opt", Value::makeNumber(OptLevel));
		Value &Protos = Out.set("protos", Value::makeArray());
		
		for (const Function &F : Functions) {
			auto It = Traced.find(F.proto);
			
			if (It == Traced.end()) continue;
			
			Value P = Value::makeObject();
			P.set("id", Value::makeNumber(F.proto->bytecodeid));
			P.set("name", Value::makeString(F.name));
			P.set("line", Value::makeNumber(F.lineDefined));
			Value &Rows = P.set("ins", Value::makeArray());
			for (const Instr &I : F.code) {
				const Site &S = It->second[size_t(I.pc)];
				Value Row = Value::makeArray();
				Row.push(Value::makeNumber(I.pc));
				Row.push(Value::makeString(opName(I.op)));
				for (double N : {S.count, S.taken, S.mispredicted, S.subnormal, S.slowPath, S.allocBytes, S.allocBlocks, S.cCalls})
					Row.push(Value::makeNumber(N));
				Row.push(Value::makeString(S.callee));
				Row.push(Value::makeNumber(S.hashNumericKeys));
				Value Events = Value::makeObject();
				for (size_t E = 0; E < kEventCount; ++E)
					if (S.events[E] != 0.0) Events.set(eventName(Event(E)), Value::makeNumber(S.events[E]));
				for (size_t W = 0; W < kStringWorkCount; ++W)
					if (S.strings[W] != 0.0) Events.set(stringWorkName(StringWork(W)), Value::makeNumber(S.strings[W]));
				Row.push(std::move(Events));
				Rows.push(std::move(Row));
			}
			Protos.push(std::move(P));
		}
		return Out;
	}

	//===----------------------------------------------------------------------===//
	// Text
	//===----------------------------------------------------------------------===//

	void printScores(const Model &M, const std::vector<ScoredFile> &Files, const ReportOptions &Options) {
		double Unit = M.unitNs;
		std::vector<const ScoredFile *> Order;
		
		for (const ScoredFile &F : Files)
			Order.push_back(&F);
		
		std::stable_sort(Order.begin(), Order.end(),[](const ScoredFile *A, const ScoredFile *B) { return A->score.ns < B->score.ns; });
		
		double Best = Order.empty() ? 0.0 : Order.front()->score.ns;

		for (const ScoredFile *F : Order) {
			const Score &S = F->score;
			double Relative = Best > 0 ? S.ns / Best : 1.0;
			
			std::printf("%14.0f VM cycles  x%5.2f  %s\n", S.ns / Unit, Relative, F->path.c_str());

			double PerCall = S.ns / Options.callsPerRun;
			std::printf("    time      %s", formatTime(S.ns).c_str());
			
			if (Options.callsPerRun != 1.0)
				std::printf("  (%s per call over %g calls)", formatTime(PerCall).c_str(), Options.callsPerRun);
			std::printf("  = %.3f%% of a %g Hz frame%s\n", frameShare(PerCall, Options.frameHz), Options.frameHz,
				Options.callsPerRun != 1.0 ? " per call" : "");

			auto Lines = hottestLines(S);
			
			for (size_t K = 0; K < Lines.size() && int(K) < Options.top; ++K) {
				std::string Code;
				std::string Label = lineLabel(*F, Lines[K].first, Code);
				std::printf("    %-16s %12.0f  %.70s\n", Label.c_str(), Lines[K].second / Unit, Code.c_str());
			}

			std::vector<const Flag *> Flags;
			
			for (const Flag &Fl : S.flags)
				Flags.push_back(&Fl);
			
			std::stable_sort(Flags.begin(), Flags.end(), [](const Flag *A, const Flag *B) { return A->ns > B->ns; });
			
			for (size_t K = 0; K < Flags.size() && int(K) < Options.top; ++K)
			{
				std::string Code;
				std::string Label = lineLabel(*F, Flags[K]->line, Code);
				std::printf("    ! %-13s %s: %s %s (+%.0f)\n", Flags[K]->kind.c_str(), Label.c_str(), Flags[K]->op.c_str(),
					Flags[K]->detail.c_str(), Flags[K]->ns / Unit);
			}

			std::vector<std::pair<double, size_t>> Parts;
			
			for (size_t C = 0; C < kCategoryCount; ++C)
				if (S.categories[C] > 0.005 * S.ns) Parts.emplace_back(S.categories[C], C);
			
			std::sort(Parts.rbegin(), Parts.rend());
			
			if (!Parts.empty()) {
				std::printf("    breakdown:");
				
				for (size_t K = 0; K < Parts.size(); ++K)
					std::printf("%s %s %.0f%%", K ? "," : "", categoryName(Category(Parts[K].second)), 100 * Parts[K].first / S.ns);
				
				std::printf("\n");
			}
			
			if (S.allocation.bytes > 0)
				std::printf("    GC: %.1f KB in %.0f blocks (%.0f%% of the time); %d site(s) allocate on every execution\n", S.allocation.bytes / 1024, S.allocation.blocks, 100 * S.categories[size_t(Category::Alloc)] / S.ns, S.allocation.repeatedSites);
		}
	}

	std::string verdictText(const Verdict &V, const std::string &NameA, const std::string &NameB) {
		std::string Out = std::string("VERDICT: ") + V.label();
		if (V.faster >= 0)
			Out += " (" + (V.faster == 0 ? NameA : NameB) + ")";
		if (V.kind == Verdict::Kind::Tie)
			return Out + format(": difference %.1f%% is within model error (+-%.0f%%)\n", V.differencePct, V.errorPct);
		return Out + format(": faster by %.1f%% (confidence %.0f%%, model error +-%.0f%%)\n", V.differencePct, 100 * V.confidence, V.errorPct);
	}

	std::string bytecodeText(const std::vector<Function> &Functions, const TraceMap &Traced,
		const std::vector<std::string> &SourceLines, int FirstLine, int LastLine) {
		std::string Out;
		
		for (const Function &F : Functions) {
			auto It = Traced.find(F.proto);
			
			std::string Header = format("function %s (line %d)\n", F.name.empty() ? "<main>" : F.name.c_str(), F.lineDefined);
			
			int Line = -1;
			
			for (const Instr &I : F.code) {
				if (I.line < FirstLine || I.line > LastLine) continue;
				
				Out += std::exchange(Header, "");
				
				if (I.line != Line) {
					Line = I.line;
					std::string Code = I.line > 0 && size_t(I.line) <= SourceLines.size() ? trim(SourceLines[size_t(I.line) - 1]) : std::string();
					Out += format("  %4d: ", I.line) + Code + "\n";
				}
				
				Out += format("      %4d  %-14s A=%-3d B=%-3d C=%-3d D=%-6d", I.pc, opName(I.op), I.a, I.b, I.c, I.d);
				
				if (I.target >= 0)
					Out += format(" -> %d", I.target);
				if (It != Traced.end())
					Out += format("   x%.0f", It->second[size_t(I.pc)].count);
				
				Out += "\n";
			}
		}
		return Out;
	}
} // namespace lms