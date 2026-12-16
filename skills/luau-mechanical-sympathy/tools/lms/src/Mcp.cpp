//===--- Mcp.cpp - lms as an MCP server -------------------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Mcp.h"

#include "Anchors.h"
#include "Embedded.h"
#include "Json.h"
#include "Model.h"
#include "Provenance.h"
#include "Remote.h"
#include "Report.h"
#include "Runtime.h"
#include "Score.h"
#include "Solutions.h"
#include "Verdict.h"

#include "Luau/Parser.h"
#include "lobject.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace fs = std::filesystem;

namespace lms {
	namespace {
		using json::Value;

		/// The revision without a handshake: every request names its version in _meta.
		constexpr const char *kModernVersion = "2026-07-28";
		/// Revisions that open with `initialize`, newest first. The tools are the same in all of them.
		constexpr const char *kLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
		constexpr const char *kVersionKey = "io.modelcontextprotocol/protocolVersion";
		constexpr const char *kServerInfoKey = "io.modelcontextprotocol/serverInfo";

		/// What code sent by an agent may use.
		constexpr double kMaxSeconds = 10.0;
		constexpr size_t kMaxBytes = size_t(1) << 30;

		/// Longer sources are listed only where they cost something.
		constexpr size_t kFullListing = 250;

		constexpr const char *kInstructions =
			"Measured costs of Luau code in Roblox, for code that runs every frame or over large data. "
			"Use `cost` to see what each line of a function costs and how often it runs, `compare` before claiming that one version is faster, "
			"`compiler` to see what Luau inlined, unrolled or turned into a builtin, `solutions` for tested modules (spatial grid, springs, priority queue, "
			"sparse set, network snapshots, grass), and `reference` for measured facts about the VM, the engine API, data layout and frame budgets.\n\n"
			"How to work: find out how often the code runs and on how much data (a 60 Hz frame is 16.7 ms); question the design and the amount of work before the instructions; "
			"look for a solution; write the candidates and `compare` them with the same `run`. A TIE means: keep the more readable version. "
			"Costs are predicted for the interpreter, from measurements in Roblox Studio; engine calls run against a mock with measured prices. "
			"Confirm close calls in Studio.";

		constexpr const char *kTools = R"json([
	{
		"name": "cost",
		"title": "Cost of each line",
		"description": "Runs Luau code in an instrumented VM and prices it as Roblox would run it: every source line with its cost per run in nanoseconds, how many times it ran and its share of the total, plus allocations, mispredicted branches and engine calls. Also lists each function's compiler cost and what happened to it (inlined, or never run). Use it on any function that runs per frame or over many items, before and after changing it.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code": {"type": "string", "description": "Luau source. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file. It can require its neighbours with require(\"./Name\")."},
				"run": {"type": "string", "description": "Luau code that exercises the source with realistic data, placed after it in the same scope, so it sees the source's locals. When the source ends in `return` (a ModuleScript), its result is the local `module` here. Without a workload, functions that nobody calls get only a rough static estimate. Read varying values from a table: a literal argument lets the compiler fold it."},
				"calls": {"type": "number", "description": "How many calls of the code being judged the workload makes. The report then gives the cost per call. Default 1."}
			}
		},
		"annotations": {"readOnlyHint": true, "openWorldHint": false}
	},
	{
		"name": "compare",
		"title": "Compare two versions",
		"description": "Predicts whether version A or B of some Luau code is faster in Roblox: SIGNIFICANTLY_FASTER, PROBABLY_FASTER or TIE, with a confidence, and where the difference comes from. Both versions must do the same work; pass that work once in `run`.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code_a": {"type": "string", "description": "Source of version A. Give this or `path_a`."},
				"code_b": {"type": "string", "description": "Source of version B. Give this or `path_b`."},
				"path_a": {"type": "string", "description": "Absolute path of version A."},
				"path_b": {"type": "string", "description": "Absolute path of version B."},
				"run": {"type": "string", "description": "The workload, appended to both versions (see `run` of `cost`)."},
				"calls": {"type": "number", "description": "Calls of the code being judged that the workload makes. Default 1."}
			}
		},
		"annotations": {"readOnlyHint": true, "openWorldHint": false}
	},
	{
		"name": "compiler",
		"title": "What the Luau compiler did",
		"description": "Compiles Luau code as Roblox does (optimization level 2) and shows the compiler's own cost model at work: the cost it gives each function and how much a constant argument takes off, which calls were inlined, which loops were unrolled, which calls became builtins, and why not. With `bytecode`, also the instructions of each line.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code": {"type": "string", "description": "Luau source. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file."},
				"bytecode": {"type": "boolean", "description": "Include the bytecode. Default false."},
				"first_line": {"type": "integer", "description": "First line of the bytecode to show."},
				"last_line": {"type": "integer", "description": "Last line of the bytecode to show."}
			}
		},
		"annotations": {"readOnlyHint": true, "openWorldHint": false}
	},
	{
		"name": "solutions",
		"title": "Tested solutions",
		"description": "Tested Luau modules for common performance problems: spatial queries, activity lists, springs, signed distances, time slicing, priority queues, network snapshots, EditableMesh batching, jointed parts, interactive grass. Search with `query`, then read one with `id`: when to use it, when not to, what it costs, and the source.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"query": {"type": "string", "description": "Words to look for. Empty lists every solution."},
				"id": {"type": "string", "description": "Return this solution instead of searching."},
				"part": {"type": "string", "enum": ["all", "doc", "code"], "description": "With `id`: the explanation, the source or both. Default all."}
			}
		},
		"annotations": {"readOnlyHint": true, "openWorldHint": false}
	},
	{
		"name": "reference",
		"title": "Measured facts",
		"description": "The skill's reference files, with numbers measured in Roblox Studio: costs (opcodes, engine API, strings, runtime penalties), vm, cpu, data (layout, allocation), roblox (engine API), time (frame budgets), spatial, simulation, numeric, encoding, optimizing. Without arguments, lists the topics. With `find`, returns only the lines that match, for example find=\"Position\" for the price of reading it.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"topic": {"type": "string", "description": "A topic from the list, such as \"vm\"."},
				"find": {"type": "string", "description": "Text to look for, ignoring case, in `topic` or in every topic."}
			}
		},
		"annotations": {"readOnlyHint": true, "openWorldHint": false}
	}
])json";

		//===----------------------------------------------------------------------===//
		// Arguments
		//===----------------------------------------------------------------------===//

		std::string textOf(const Value &Args, std::string_view Key) {
			const Value *V = Args.find(Key);
			if (!V || V->kind == Value::Kind::Null)
				return {};
			if (V->kind != Value::Kind::String)
				throw std::runtime_error("`" + std::string(Key) + "` must be a string");
			return V->string;
		}

		double numberOf(const Value &Args, std::string_view Key, double Fallback) {
			const Value *V = Args.find(Key);
			if (!V || V->kind == Value::Kind::Null)
				return Fallback;
			if (!V->isNumber())
				throw std::runtime_error("`" + std::string(Key) + "` must be a number");
			return V->number;
		}

		std::string readFile(const fs::path &Path) {
			std::ifstream In(Path, std::ios::binary);
			if (!In)
				throw std::runtime_error("cannot read " + Path.string());
			std::stringstream Buf;
			Buf << In.rdbuf();
			return Buf.str();
		}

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

		struct Program {
			/// The chunk's name: the path for a file, so that its requires resolve.
			std::string name;
			/// The source with the workload after it.
			std::string text;
			std::vector<std::string> lines;
			/// Lines of the source alone, and the line before the workload's first.
			int sourceLines = 0;
			int runOffset = 0;
			bool hasRun = false;
		};

		bool endsInReturn(const std::string &Source) {
			Luau::Allocator Allocator;
			Luau::AstNameTable Names(Allocator);
			Luau::ParseResult Parsed = Luau::Parser::parse(Source.c_str(), Source.size(), Names, Allocator);
			return Parsed.errors.empty() && Parsed.root && Parsed.root->body.size > 0 &&
				Parsed.root->body.data[Parsed.root->body.size - 1]->is<Luau::AstStatReturn>();
		}

		Program readProgram(const Value &Args, const std::string &Suffix) {
			std::string Code = textOf(Args, "code" + Suffix), Path = textOf(Args, "path" + Suffix);
			if (Code.empty() == Path.empty())
				throw std::runtime_error("give either `code" + Suffix + "` or `path" + Suffix + "`");
			Program P;
			P.name = Path.empty() ? "code" + Suffix : Path;
			if (!Path.empty())
				Code = readFile(fs::u8path(Path));
			if (Code.empty() || Code.back() != '\n')
				Code += '\n';
			P.text = Code;
			P.lines = splitLines(Code);
			P.sourceLines = P.runOffset = int(P.lines.size());
			std::string Run = textOf(Args, "run");
			P.hasRun = !Run.empty();
			if (P.hasRun) {
				// A module's locals are out of reach after its return, so the source becomes a function called in place. It opens on the source's first line, which keeps the line numbers.
				bool IsModule = endsInReturn(Code);
				P.text = IsModule ? "local module = (function() " + Code + "end)()\n" + Run : Code + Run;
				if (IsModule) {
					P.lines.push_back("");
					P.runOffset += 1;
				}
				for (std::string &Line : splitLines(Run))
					P.lines.push_back(std::move(Line));
			}
			return P;
		}

		//===----------------------------------------------------------------------===//
		// Running and pricing
		//===----------------------------------------------------------------------===//

		struct Priced {
			Program program;
			std::unique_ptr<Runtime> runtime;
			TraceMap traced;
			Score score;
			/// How many times each line ran: its most executed instruction in each function, added over the functions, since a call the compiler inlined runs the line inside the caller.
			std::map<int, double> runs;
		};

		Priced price(const Model &M, Program P) {
			Priced Out;
			Out.program = std::move(P);
			RuntimeOptions Options;
			Options.maxSeconds = kMaxSeconds;
			Options.maxBytes = kMaxBytes;
			Out.runtime = std::make_unique<Runtime>(Options, embeddedMock());
			Out.runtime->load(Out.program.text, Out.program.name);
			Out.traced = Out.runtime->run();
			Out.score = score(M, Out.runtime->functions(), Out.traced, ScoreOptions());
			for (const Function &F : Out.runtime->functions()) {
				auto It = Out.traced.find(F.proto);
				if (It == Out.traced.end())
					continue;
				std::map<int, double> Most;
				for (const Instr &I : F.code)
					Most[I.line] = std::max(Most[I.line], It->second[size_t(I.pc)].count);
				for (auto [Line, Count] : Most)
					if (Count > 0)
						Out.runs[Line] += Count;
			}
			return Out;
		}

		double runsOf(const Priced &P, int Line) {
			auto It = P.runs.find(Line);
			return It == P.runs.end() ? 0.0 : It->second;
		}

		/// The place of a line: "12", "run:3" in the workload, "Module.luau:12" in a required module.
		std::string lineName(const Priced &P, int Line) {
			if (Line >= kModuleLineStride) {
				size_t Index = size_t(Line / kModuleLineStride) - 1;
				if (Index < P.runtime->modules().size())
					return P.runtime->modules()[Index].name + ":" + std::to_string(Line % kModuleLineStride);
			}
			if (P.program.hasRun && Line > P.program.runOffset)
				return "run:" + std::to_string(Line - P.program.runOffset);
			return std::to_string(Line);
		}

		std::string sourceOf(const Priced &P, int Line) {
			const std::vector<std::string> *Lines = &P.program.lines;
			if (Line >= kModuleLineStride) {
				size_t Index = size_t(Line / kModuleLineStride) - 1;
				if (Index >= P.runtime->modules().size())
					return {};
				Lines = &P.runtime->modules()[Index].lines;
				Line %= kModuleLineStride;
			}
			return Line > 0 && size_t(Line) <= Lines->size() ? (*Lines)[size_t(Line) - 1] : std::string();
		}

		std::string header(const Priced &P, double Calls) {
			double Each = P.score.ns / Calls;
			std::string Out = "total " + formatTime(P.score.ns);
			if (Calls != 1.0)
				Out += format(", %s per call over %g calls", formatTime(Each).c_str(), Calls);
			return Out + format(" = %.3g%% of a 60 Hz frame%s\n", 100 * Each / (1e9 / 60), Calls != 1.0 ? " per call" : "");
		}

		/// Category names for a reader who does not know the model.
		const char *plainName(Category C) {
			switch (C) {
			case Category::VmIssue: return "instructions";
			case Category::VmStall: return "waiting for earlier results";
			case Category::Alloc: return "allocation and GC";
			case Category::Calls: return "calls";
			case Category::RobloxApi: return "engine API";
			case Category::Branch: return "mispredicted branches";
			case Category::Index: return "slow table lookups";
			case Category::Strings: return "building strings";
			default: return categoryName(C);
			}
		}

		std::string breakdown(const Score &S) {
			std::vector<std::pair<double, size_t>> Parts;
			for (size_t C = 0; C < kCategoryCount; ++C)
				if (S.categories[C] > 0.005 * S.ns)
					Parts.emplace_back(S.categories[C], C);
			std::sort(Parts.rbegin(), Parts.rend());
			std::string Out;
			for (auto [Ns, C] : Parts)
				Out += format("%s%s %.0f%%", Out.empty() ? "where it goes: " : ", ", plainName(Category(C)), 100 * Ns / S.ns);
			return Out.empty() ? Out : Out + "\n";
		}

		std::string listing(const Priced &P) {
			bool Full = P.program.lines.size() <= kFullListing;
			std::string Out = "    ns/run       runs  share  line\n";
			auto Cost = [&](int Line) {
				auto It = P.score.lines.find(Line);
				return It == P.score.lines.end() ? 0.0 : std::max(It->second, 0.0);
			};
			auto Row = [&](int Line) {
				double Count = runsOf(P, Line);
				Out += Count > 0 ? format("%10.1f %10.0f %5.1f%%", Cost(Line) / Count, Count, 100 * Cost(Line) / P.score.ns) : std::string(28, ' ');
				Out += "  " + lineName(P, Line) + " | " + sourceOf(P, Line) + "\n";
			};
			int Last = 0;
			for (int Line = 1; size_t(Line) <= P.program.lines.size(); ++Line) {
				// The line that closes a module, which the caller did not write.
				if (Line > P.program.sourceLines && Line <= P.program.runOffset)
					continue;
				if (!Full && Cost(Line) < 0.002 * P.score.ns)
					continue;
				if (!Full && Line != Last + 1)
					Out += "  ...\n";
				Row(Last = Line);
			}
			std::vector<std::pair<double, int>> Outside;
			for (auto [Line, Ns] : P.score.lines)
				if (Line >= kModuleLineStride && Ns >= 0.005 * P.score.ns)
					Outside.emplace_back(Ns, Line);
			std::sort(Outside.rbegin(), Outside.rend());
			if (Outside.size() > 20)
				Outside.resize(20);
			if (!Outside.empty())
				Out += "\nin required modules, most expensive first:\n";
			for (auto [Ns, Line] : Outside)
				Row(Line);
			return Out;
		}

		std::string flagList(const Priced &P, size_t Most) {
			// One entry for the sites of a line that say the same.
			std::vector<Flag> Flags;
			for (const Flag &F : P.score.flags) {
				auto Same = std::find_if(Flags.begin(), Flags.end(), [&](const Flag &O) { return O.line == F.line && O.kind == F.kind && O.op == F.op && O.detail == F.detail; });
				if (Same == Flags.end())
					Flags.push_back(F);
				else
					Same->ns += F.ns;
			}
			std::stable_sort(Flags.begin(), Flags.end(), [](const Flag &A, const Flag &B) { return A.ns > B.ns; });
			std::string Out;
			for (const Flag &F : Flags) {
				if (Most == 0 || F.ns < 0.005 * P.score.ns)
					break;
				--Most;
				Out += "  line " + lineName(P, F.line) + ", " + F.kind + ": " + F.op + " " + F.detail + " (" + formatTime(F.ns) + " in total)\n";
			}
			return Out.empty() ? Out : "worth a look:\n" + Out;
		}

		//===----------------------------------------------------------------------===//
		// The compiler's cost model
		//===----------------------------------------------------------------------===//

		/// The cost Luau stores with a function it could inline, about one unit per instruction: the first byte is the cost, the next seven what it saves when each argument is a constant. Nothing is stored for a function that captures variables or whose number of results varies.
		std::string compilerCost(const Proto *P) {
			if (P->cost == 0)
				return "";
			int Cost = int(P->cost & 0x7f);
			std::string Savings;
			for (int Argument = 1; Argument <= std::min(int(P->numparams), 7); ++Argument)
				if (int Saved = int((P->cost >> (8 * Argument)) & 0x7f))
					Savings += format("%s-%d if argument %d is constant", Savings.empty() ? " (" : ", ", Saved, Argument);
			return (Cost == 0x7f ? "127 or more" : std::to_string(Cost)) + (Savings.empty() ? "" : Savings + ")");
		}

		std::string functionName(const Function &F) {
			return (F.name.empty() ? "anonymous function" : F.name) + " (line " + std::to_string(F.lineDefined) + ")";
		}

		/// The functions of the source (not of the workload): what the compiler thinks of them, and the ones that never ran.
		std::string functionList(const Model &M, const Priced &P) {
			std::string Out, Idle;
			bool IsMain = true;
			for (const Function &F : P.runtime->functions()) {
				if (std::exchange(IsMain, false) || F.lineDefined > P.program.sourceLines)
					continue;
				// The function that wraps a module.
				if (P.program.runOffset > P.program.sourceLines && F.lineDefined == 1 && F.name.empty())
					continue;
				bool Ran = P.traced.count(F.proto) > 0;
				// The line of the definition runs when the closure is made, so it says nothing.
				bool Inlined = !Ran && std::any_of(F.code.begin(), F.code.end(), [&](const Instr &I) { return I.line != F.lineDefined && runsOf(P, I.line) > 0; });
				if (!Ran && !Inlined) {
					TraceMap Guess;
					Guess[F.proto] = staticSites(F, ScoreOptions().trip);
					Idle += "  " + functionName(F) + ": about " + formatTime(score(M, {F}, Guess, ScoreOptions()).ns) + " per call if every loop runs 100 times\n";
					continue;
				}
				std::string Cost = compilerCost(F.proto);
				if (!Cost.empty() || Inlined)
					Out += "  " + functionName(F) + ":" + (Inlined ? " inlined in its callers" : "") + (Inlined && !Cost.empty() ? "," : "") + (Cost.empty() ? "" : " compiler cost " + Cost) + "\n";
			}
			if (!Out.empty())
				Out = "functions (the compiler inlines a local function up to a cost of about 27, more when constant arguments make it cheaper):\n" + Out;
			if (!Idle.empty())
				Out += "never ran, so these are static estimates; pass a workload in `run` that calls them:\n" + Idle;
			return Out;
		}

		std::string provenance(const Model &M) {
			std::string Out;
			for (const std::string &W : provenanceWarnings(M))
				Out += "warning: " + W + "\n";
			return Out;
		}

		Model loadModel() {
			Model M = Model::load(embeddedModel(), AllocMode::Gc);
			applyLocalProfile(M);
			return M;
		}

		//===----------------------------------------------------------------------===//
		// Tools
		//===----------------------------------------------------------------------===//

		double callsOf(const Value &Args) {
			double Calls = numberOf(Args, "calls", 1.0);
			if (!(Calls > 0))
				throw std::runtime_error("`calls` must be positive");
			return Calls;
		}

		std::string costTool(const Value &Args) {
			double Calls = callsOf(Args);
			Model M = loadModel();
			Priced P = price(M, readProgram(Args, ""));
			std::string Out = header(P, Calls) + breakdown(P.score) + "\n" + listing(P);
			for (const std::string &Part : {flagList(P, 12), functionList(M, P), provenance(M)})
				if (!Part.empty())
					Out += "\n" + Part;
			return Out;
		}

		std::string versionText(const char *Name, const Priced &P, double Calls) {
			std::string Out = std::string(Name) + ": " + header(P, Calls) + breakdown(P.score);
			std::vector<std::pair<double, int>> Lines;
			for (auto [Line, Ns] : P.score.lines)
				if (Ns >= 0.02 * P.score.ns)
					Lines.emplace_back(Ns, Line);
			std::sort(Lines.rbegin(), Lines.rend());
			if (Lines.size() > 8)
				Lines.resize(8);
			for (auto [Ns, Line] : Lines) {
				double Count = std::max(runsOf(P, Line), 1.0);
				std::string Source = sourceOf(P, Line);
				Source.erase(0, std::min(Source.find_first_not_of(" \t"), Source.size()));
				Out += format("  %5.1f%%  %.1f ns x %.0f  line ", 100 * Ns / P.score.ns, Ns / Count, Count) + lineName(P, Line) + ": " + Source + "\n";
			}
			return Out + flagList(P, 5) + "\n";
		}

		std::string compareTool(const Value &Args) {
			double Calls = callsOf(Args);
			Model M = loadModel();
			Priced A = price(M, readProgram(Args, "_a")), B = price(M, readProgram(Args, "_b"));
			std::string Out = verdictText(compare(M, A.score, B.score), "A", "B") + "\n" + versionText("A", A, Calls) + versionText("B", B, Calls);
			if (!A.program.hasRun)
				Out += "No `run` was given, so this compares only what the two sources execute by themselves.\n";
			return Out + provenance(M);
		}

		std::string compilerTool(const Value &Args) {
			Program Source = readProgram(Args, "");
			RuntimeOptions Options;
			Runtime R(Options, embeddedMock());
			R.load(Source.text, Source.name);
			std::string Costs;
			bool IsMain = true;
			for (const Function &F : R.functions()) {
				if (std::exchange(IsMain, false))
					continue;
				std::string Cost = compilerCost(F.proto);
				Costs += "  " + functionName(F) + ": " +
					(Cost.empty() ? "not stored (it captures variables or returns a varying number of values); see the remarks where it is called" : Cost) + "\n";
			}
			std::string Out;
			if (!Costs.empty())
				Out = "compiler cost of each function, about one unit per instruction (a local function is inlined up to about 27, more when constant arguments make it cheaper):\n" + Costs + "\n";
			Out += "source, with each remark of the compiler above its line:\n" + compilerRemarks(Source.text, Options);
			const Value *Bytecode = Args.find("bytecode");
			if (Bytecode && Bytecode->boolean)
				Out += "\nbytecode:\n" + bytecodeText(R.functions(), TraceMap(), Source.lines, int(numberOf(Args, "first_line", 0)), int(numberOf(Args, "last_line", 1 << 30)));
			return Out;
		}

		std::string solutionsTool(const Value &Args) {
			std::string Id = textOf(Args, "id"), Part = textOf(Args, "part");
			if (!Id.empty())
				return solutionText(Id, Part == "all" ? "" : Part);
			std::stringstream Query(textOf(Args, "query"));
			std::vector<std::string> Words;
			for (std::string Word; Query >> Word;)
				Words.push_back(Word);
			std::string Found = solutionsText(Words);
			return Found.empty() ? "No solution matches. Every solution:\n" + solutionsText({}) : Found;
		}

		std::string lower(std::string S) {
			std::transform(S.begin(), S.end(), S.begin(), [](unsigned char C) { return char(std::tolower(C)); });
			return S;
		}

		std::string referenceTool(const Value &Args) {
			std::string Topic = textOf(Args, "topic"), Find = lower(textOf(Args, "find"));
			std::map<std::string, fs::path> Topics;
			for (const fs::directory_entry &E : fs::directory_iterator(skillRoot() / "references"))
				if (E.path().extension() == ".md" && E.path().stem() != "tools")
					Topics[E.path().stem().string()] = E.path();
			std::string Out;
			if (!Topic.empty() && !Topics.count(Topic)) {
				for (const auto &[Name, Path] : Topics)
					Out += " " + Name;
				throw std::runtime_error("no topic '" + Topic + "'; there are:" + Out);
			}
			if (Find.empty()) {
				if (!Topic.empty())
					return readFile(Topics[Topic]);
				for (const auto &[Name, Path] : Topics) {
					std::string Sections;
					for (const std::string &Line : splitLines(readFile(Path)))
						if (Line.rfind("## ", 0) == 0)
							Sections += (Sections.empty() ? "" : "; ") + Line.substr(3);
					Out += Name + ": " + Sections + "\n";
				}
				return Out;
			}
			size_t Left = 60;
			for (const auto &[Name, Path] : Topics) {
				if (!Topic.empty() && Name != Topic)
					continue;
				std::string Section, Shown;
				for (const std::string &Line : splitLines(readFile(Path))) {
					if (Line.rfind("#", 0) == 0)
						Section = Line.substr(std::min(Line.find(' ') + 1, Line.size()));
					if (lower(Line).find(Find) == std::string::npos)
						continue;
					if (Left-- == 0)
						return Out + "... more lines match; narrow `find` or give a `topic`\n";
					if (Section != Shown)
						Out += "[" + Name + ", " + (Shown = Section) + "]\n";
					Out += Line + "\n";
				}
			}
			return Out.empty() ? "nothing matches \"" + textOf(Args, "find") + "\"\n" : Out;
		}

		//===----------------------------------------------------------------------===//
		// Protocol
		//===----------------------------------------------------------------------===//

		struct RpcError {
			int code;
			std::string message;
			Value data;
		};

		/// JSON text must be UTF-8 and a source file may not be: every byte outside a valid sequence becomes '?'.
		std::string validUtf8(std::string S) {
			for (size_t I = 0; I < S.size();) {
				unsigned char C = static_cast<unsigned char>(S[I]);
				size_t Length = C < 0x80 ? 1 : C >= 0xC2 && C < 0xE0 ? 2 : C >= 0xE0 && C < 0xF0 ? 3 : C >= 0xF0 && C < 0xF5 ? 4 : 0;
				bool Valid = Length > 0 && I + Length <= S.size();
				for (size_t K = 1; Valid && K < Length; ++K)
					Valid = (static_cast<unsigned char>(S[I + K]) & 0xC0) == 0x80;
				if (!Valid)
					S[I] = '?';
				I += Valid ? Length : 1;
			}
			return S;
		}

		Value object(std::initializer_list<std::pair<const char *, Value>> Members) {
			Value Out = Value::makeObject();
			for (const auto &[Key, Member] : Members)
				Out.set(Key, Member);
			return Out;
		}

		Value text(const std::string &S) { return Value::makeString(validUtf8(S)); }

		Value serverInfo() {
			return object({{"name", text("luau-mechanical-sympathy")}, {"title", text("Luau mechanical sympathy")}, {"version", text(kLmsVersion)}});
		}

		Value supportedVersions() {
			Value Out = Value::makeArray();
			Out.push(text(kModernVersion));
			return Out;
		}

		Value callTool(const Value &Params) {
			static const std::map<std::string, std::string (*)(const Value &)> Tools = {{"cost", costTool}, {"compare", compareTool},
				{"compiler", compilerTool}, {"solutions", solutionsTool}, {"reference", referenceTool}};
			const Value *Name = Params.find("name"), *Args = Params.find("arguments");
			auto Tool = Name ? Tools.find(Name->string) : Tools.end();
			if (Tool == Tools.end())
				throw RpcError{-32602, "unknown tool " + (Name ? Name->string : std::string()), Value()};
			std::string Reply;
			bool IsError = false;
			try {
				Reply = Tool->second(Args && Args->isObject() ? *Args : Value::makeObject());
			} catch (const std::exception &E) {
				Reply = E.what();
				IsError = true;
			}
			Value Content = Value::makeArray();
			Content.push(object({{"type", text("text")}, {"text", text(Reply)}}));
			return object({{"content", Content}, {"isError", Value::makeBool(IsError)}});
		}

		Value handle(const std::string &Method, const Value &Params) {
			const Value *Meta = Params.find("_meta");
			const Value *Version = Meta ? Meta->find(kVersionKey) : nullptr;
			if (Version && Version->string != kModernVersion)
				throw RpcError{-32022, "Unsupported protocol version", object({{"supported", supportedVersions()}, {"requested", *Version}})};
			Value Capabilities = object({{"tools", Value::makeObject()}});

			if (Method == "initialize") {
				const Value *Wanted = Params.find("protocolVersion");
				std::string Chosen = kLegacyVersions[0];
				for (const char *V : kLegacyVersions)
					if (Wanted && Wanted->string == V)
						Chosen = V;
				return object({{"protocolVersion", text(Chosen)}, {"capabilities", Capabilities}, {"serverInfo", serverInfo()}, {"instructions", text(kInstructions)}});
			}
			if (Method == "ping")
				return Value::makeObject();

			Value Result;
			if (Method == "server/discover")
				Result = object({{"supportedVersions", supportedVersions()}, {"capabilities", Capabilities}, {"instructions", text(kInstructions)}});
			else if (Method == "tools/list")
				Result = object({{"tools", json::parse(kTools)}});
			else if (Method == "tools/call")
				Result = callTool(Params);
			else
				throw RpcError{-32601, "method not found: " + Method, Value()};
			if (Version || Method == "server/discover") {
				Result.set("resultType", text("complete"));
				Result.set("_meta", object({{kServerInfoKey, serverInfo()}}));
				if (Method != "tools/call") {
					Result.set("ttlMs", Value::makeNumber(3600000));
					Result.set("cacheScope", text("public"));
				}
			}
			return Result;
		}

		/// The answer to one line of input, or "" when it needs none (a notification).
		std::string answer(const std::string &Line) {
			Value Id, Outcome;
			const char *Key = "result";
			try {
				Value Message;
				try {
					Message = json::parse(Line);
				} catch (const std::exception &E) {
					throw RpcError{-32700, std::string("parse error: ") + E.what(), Value()};
				}
				const Value *Method = Message.find("method"), *Sender = Message.find("id"), *Params = Message.find("params");
				if (!Message.isObject() || !Method || Method->kind != Value::Kind::String)
					throw RpcError{-32600, "invalid request", Value()};
				if (!Sender)
					return "";
				Id = *Sender;
				Outcome = handle(Method->string, Params && Params->isObject() ? *Params : Value::makeObject());
			} catch (const RpcError &E) {
				Key = "error";
				Outcome = object({{"code", Value::makeNumber(E.code)}, {"message", text(E.message)}});
				if (E.data.kind != Value::Kind::Null)
					Outcome.set("data", E.data);
			} catch (const std::exception &E) {
				Key = "error";
				Outcome = object({{"code", Value::makeNumber(-32603)}, {"message", text(E.what())}});
			}
			return json::dump(object({{"jsonrpc", text("2.0")}, {"id", Id}, {Key, Outcome}}));
		}
	} // namespace

	int runMcp() {
#ifdef _WIN32
		_setmode(_fileno(stdin), _O_BINARY);
		_setmode(_fileno(stdout), _O_BINARY);
#endif
		for (std::string Line; std::getline(std::cin, Line);) {
			if (!Line.empty() && Line.back() == '\r')
				Line.pop_back();
			std::string Reply = Line.empty() ? "" : answer(Line);
			if (Reply.empty())
				continue;
			Reply += '\n';
			std::fwrite(Reply.data(), 1, Reply.size(), stdout);
			std::fflush(stdout);
		}
		return 0;
	}
} // namespace lms
