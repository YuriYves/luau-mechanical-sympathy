//===--- Report.h - Text and JSON output ------------------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include "Json.h"
#include "Model.h"
#include "Runtime.h"
#include "Score.h"
#include "Verdict.h"

#include <string>
#include <vector>

namespace lms {
	struct ScoredFile {
		std::string path;
		std::vector<std::string> sourceLines;
		Score score;
		/// Modules the file required; their lines are offset by kModuleLineStride.
		std::vector<LoadedModule> modules;
	};

	struct ReportOptions {
		int top = 8;
		/// The file performs this many calls of the code being judged.
		double callsPerRun = 1.0;
		double frameHz = 60.0;
	};

	json::Value scoreToJson(const Model &M, const Score &S, const ReportOptions &Options);
	json::Value verdictToJson(const Verdict &V, const std::string &PathA, const std::string &PathB);
	json::Value traceToJson(const std::vector<Function> &Functions, const TraceMap &Traced, int OptLevel);

	void printScores(const Model &M, const std::vector<ScoredFile> &Files, const ReportOptions &Options);
	std::string verdictText(const Verdict &V, const std::string &NameA, const std::string &NameB);
	/// The bytecode per source line, with execution counts. With a range, only the instructions of lines [\p FirstLine, \p LastLine].
	std::string bytecodeText(const std::vector<Function> &Functions, const TraceMap &Traced,
		const std::vector<std::string> &SourceLines, int FirstLine = 0, int LastLine = 1 << 30);

	/// "1.23 us".
	std::string formatTime(double Ns);
	/// printf into a string.
	std::string format(const char *Format, ...);
} // namespace lms