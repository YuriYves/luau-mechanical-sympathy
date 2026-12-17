//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Embedded.h"
#include "Flags.h"
#include "Json.h"
#include "Mcp.h"
#include "Model.h"
#include "Provenance.h"
#include "Report.h"
#include "Runtime.h"
#include "Score.h"
#include "Solutions.h"
#include "StaticCommand.h"
#include "StockfishCommand.h"
#include "Update.h"
#include "Anchors.h"
#include "Verdict.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

using namespace lms;

namespace {
	constexpr const char *kUsage = R"(lms - Luau mechanical sympathy: cost of Roblox Luau code in VM cycles

  usage: lms <command> [options] FILE...

  commands:
    score FILE...    cost in VM cycles (1 = LOADNIL), hottest lines, flags; several files are ranked
    compare A B      score both and say whether one is significantly faster
    trace FILE       per-instruction execution facts (JSON)
    bytecode FILE    bytecode per source line with execution counts
    remarks FILE     source with the compiler's remarks: what was inlined, unrolled, made a builtin
    static PATH      find slow patterns and leaks in a file or folder, without running it (lms static help)
    stockfish FILE   search for a faster version of the file (lms stockfish help)
    try              compare alternatives in one go, expressions or parts of a file (lms stockfish help)
    solutions        the skill's catalog of solutions: list, get ID, check (lms solutions help)
    mcp              serve these tools to an agent over the Model Context Protocol (stdin and stdout)
    flags            the Luau flags, set as Roblox Studio sets them (lms flags help)
    build            time a few benchmarks here and make lms predict Roblox on this computer (lms anchors help)
    anchors          the benchmarks that rescale the model, in Studio or here (lms anchors help)
    update           bring this copy of the skill up to the latest on GitHub and rebuild (lms update help)
    --version        lms, the Luau it runs and the Luau the model was calibrated on

  options:
    -O0 | -O1 | -O2  optimization level (default -O2, as Roblox)
    --static         do not run the file: every loop runs --trip times (default 100)
    --trip N
    --nogc           price allocation without amortized GC (what a min-of-trials benchmark sees)
    --per N          the file performs N calls of the code being judged: report per-call cost
    --hz H           frame rate for the frame-budget line (default 60)
    --top K          hottest lines and flags to show (default 8)
    --json           machine-readable output
    --plain          plain Luau: no Roblox vector library, no Roblox API mock
    --model FILE     use another model.json
    --reference      ignore the local profile from lms build: predict the calibration machine

  The file must run its workload (call the code with representative data). Roblox
  globals (game, workspace, Instance, CFrame, Vector3, task...) are mocked; the
  mock's own work is not counted, the API calls are priced from Studio measurements.
  )";

	struct Options {
		std::string command;
		std::vector<std::string> files;
		RuntimeOptions runtime;
		ScoreOptions score;
		ReportOptions report;
		AllocMode alloc = AllocMode::Gc;
		bool json = false;
		bool reference = false;
		std::string modelPath;
	};

	std::string readFile(const std::string &Path) {
		std::ifstream In(Path, std::ios::binary);
		if (!In) throw std::runtime_error("cannot read " + Path);
		std::stringstream Buf;
		Buf << In.rdbuf();
		return Buf.str();
	}

	std::vector<std::string> splitLines(const std::string &Text) {
		std::vector<std::string> Lines;
		std::stringstream In(Text);
		for (std::string Line; std::getline(In, Line);) Lines.push_back(Line);
		return Lines;
	}

	double numberArgument(int &I, int Argc, char **Argv) {
		if (I + 1 >= Argc) throw std::runtime_error(std::string("missing value for ") + Argv[I]);
		return std::atof(Argv[++I]);
	}

	Options parseArguments(int Argc, char **Argv) {
		Options O;
		
		if (Argc < 2) return O;
		
		O.command = Argv[1];
		for (int I = 2; I < Argc; ++I) {
			std::string A = Argv[I];
			if (A == "-O0" || A == "-O1" || A == "-O2")
				O.runtime.optimizationLevel = A[2] - '0';
			else if (A == "--static")
				O.score.isStatic = true;
			else if (A == "--trip")
				O.score.trip = numberArgument(I, Argc, Argv);
			else if (A == "--nogc")
				O.alloc = AllocMode::NoGc;
			else if (A == "--per")
				O.report.callsPerRun = numberArgument(I, Argc, Argv);
			else if (A == "--hz")
				O.report.frameHz = numberArgument(I, Argc, Argv);
			else if (A == "--top")
				O.report.top = int(numberArgument(I, Argc, Argv));
			else if (A == "--json")
				O.json = true;
			else if (A == "--reference")
				O.reference = true;
			else if (A == "--plain")
				O.runtime.roblox = false;
			else if (A == "--model" && I + 1 < Argc)
				O.modelPath = Argv[++I];
			else if (!A.empty() && A[0] == '-')
				throw std::runtime_error("unknown option " + A);
			else
				O.files.push_back(A);
		}
		if (O.report.callsPerRun <= 0)
			O.report.callsPerRun = 1;
		return O;
	}

	struct Analysis {
		std::unique_ptr<Runtime> runtime;
		TraceMap traced;
		std::vector<std::string> sourceLines;
	};

	Analysis analyze(const Options &O, const std::string &Path, bool Execute) {
		Analysis A;
		
		std::string Source = readFile(Path);
		A.sourceLines = splitLines(Source);
		A.runtime = std::make_unique<Runtime>(O.runtime, embeddedMock());
		A.runtime->load(Source, Path);
		
		if (Execute) A.traced = A.runtime->run();
		
		return A;
	}

	int runScore(const Options &O, const Model &M) {
		bool IsCompare = O.command == "compare";
		if (O.files.empty() || (IsCompare && O.files.size() != 2))
			throw std::runtime_error(IsCompare ? "compare needs exactly two files" : "score needs at least one file");

		std::vector<ScoredFile> Files;
		for (const std::string &Path : O.files) {
			Analysis A = analyze(O, Path, !O.score.isStatic);
			Files.push_back(ScoredFile{Path, A.sourceLines, score(M, A.runtime->functions(), A.traced, O.score),
				A.runtime->modules()});
		}

		bool WithVerdict = Files.size() == 2;
		Verdict V;
		if (WithVerdict)
			V = compare(M, Files[0].score, Files[1].score);

		if (O.json) {
			json::Value Out = json::Value::makeObject();
			
			Out.set("unit", json::Value::makeString("VM cycle = LOADNIL"));
			Out.set("unit_ns", json::Value::makeNumber(M.unitNs));
			Out.set("provenance", provenanceToJson(M));
			
			json::Value &Results = Out.set("files", json::Value::makeObject());
			
			for (const ScoredFile &F : Files)
				Results.set(F.path, scoreToJson(M, F.score, O.report));
			if (WithVerdict) Out.set("compare", verdictToJson(V, Files[0].path, Files[1].path));
			
			std::printf("%s\n", json::dump(Out, 1).c_str());
			return 0;
		}
		printProvenanceWarnings(M);
		printScores(M, Files, O.report);
		if (WithVerdict) std::printf("\n%s", verdictText(V, Files[0].path, Files[1].path).c_str());
		return 0;
	}

	int runTrace(const Options &O) {
		if (O.files.size() != 1) throw std::runtime_error("trace needs one file");
		Analysis A = analyze(O, O.files[0], true);
		std::printf("%s\n", json::dump(traceToJson(A.runtime->functions(), A.traced, O.runtime.optimizationLevel)).c_str());
		return 0;
	}

	int runRemarks(const Options &O) {
		if (O.files.size() != 1) throw std::runtime_error("remarks needs one file");
		std::printf("%s\n", compilerRemarks(readFile(O.files[0]), O.runtime).c_str());
		return 0;
	}

	int runBytecode(const Options &O) {
		if (O.files.size() != 1) throw std::runtime_error("bytecode needs one file");
		Analysis A = analyze(O, O.files[0], !O.score.isStatic);
		std::fputs(bytecodeText(A.runtime->functions(), A.traced, A.sourceLines).c_str(), stdout);
		return 0;
	}
} // namespace

int main(int Argc, char **Argv) {
	try {
		lms::applyStudioFlags();
		if (Argc >= 2 && std::strcmp(Argv[1], "mcp") == 0) return runMcp();
		if (Argc >= 2 && std::strcmp(Argv[1], "flags") == 0) return runFlags(Argc, Argv);
		if (Argc >= 2 && (std::strcmp(Argv[1], "stockfish") == 0 || std::strcmp(Argv[1], "try") == 0)) return runStockfish(Argc, Argv);
		if (Argc >= 2 && std::strcmp(Argv[1], "static") == 0) return RunStatic(Argc, Argv);
		if (Argc >= 2 && std::strcmp(Argv[1], "solutions") == 0) return runSolutions(Argc, Argv);
		if (Argc >= 2 && std::strcmp(Argv[1], "anchors") == 0) return runAnchors(Argc, Argv);
		if (Argc >= 2 && std::strcmp(Argv[1], "build") == 0) return runBuild(Argc, Argv);
		if (Argc >= 2 && (std::strcmp(Argv[1], "update") == 0 || std::strcmp(Argv[1], "--update") == 0)) return runUpdate(Argc, Argv);
		Options O = parseArguments(Argc, Argv);
		if (O.command.empty() || O.command == "help" || O.command == "--help" || O.command == "-h") {
			std::fputs(kUsage, stdout);
			return O.command.empty() ? 2 : 0;
		}
		if (O.command == "trace") return runTrace(O);
		if (O.command == "bytecode") return runBytecode(O);
		if (O.command == "remarks") return runRemarks(O);
		bool IsVersion = O.command == "--version" || O.command == "version";
		if (!IsVersion && O.command != "score" && O.command != "compare") throw std::runtime_error("unknown command " + O.command);
		std::string ModelText = O.modelPath.empty() ? std::string(embeddedModel()) : readFile(O.modelPath);
		Model M = Model::load(ModelText, O.alloc);
		if (O.modelPath.empty() && !O.reference)
			applyLocalProfile(M);
		if (IsVersion) {
			if (O.json)
				std::printf("%s\n", json::dump(provenanceToJson(M), 1).c_str());
			else printVersion(M);
			return 0;
		}
		return runScore(O, M);
	} catch (const std::exception &E) {
		std::fprintf(stderr, "lms: %s\n", E.what());
		return 1;
	}
}