//===--- StockfishCommand.cpp - lms stockfish and lms try -------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "StockfishCommand.h"

#include "Json.h"
#include "McpTools.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace lms {
	namespace {
		using json::Value;

		constexpr const char *kUsage = R"(lms stockfish - search for a faster version of a file

  usage: lms stockfish FILE [options]
         lms try FILE --swap 'OLD => NEW | NEW' [--swap ...] [options]
         lms try 'math.floor(x)' 'x // 1' 'x - x % 1' --with x=number [--setup CODE]

  stockfish plays small rewrites, keeps the ones that cost less and leave the same
  results, and stops when nothing in reach helps. try runs your own alternatives,
  every combination of them, or compares ways to write one expression.

  options:
    --run FILE       the workload: code that exercises FILE and prints or keeps results
    --level L        safe, balanced (default) or aggressive
    --budget N       programs to run at most (default 300)
    --time S         seconds to search at most (default 30)
    --per N          the workload makes N calls of the code: costs per call
    --swap S         an alternative of yours: text of FILE => option | option
    --with NAME=KIND what a variable holds: number, positive, integer, index, unit,
                     string, vector, boolean, or Luau code for an array of values
    --setup CODE     code in front of the expressions
    --write          write the result to FILE (stockfish only)
    --json           the answer as JSON
)";

		std::string readFile(const std::string &Path) {
			std::ifstream In(Path, std::ios::binary);
			if (!In)
				throw std::runtime_error("cannot read " + Path);
			std::stringstream Buf;
			Buf << In.rdbuf();
			return Buf.str();
		}

		std::string trimmed(const std::string &S) {
			size_t Begin = S.find_first_not_of(" \t"), End = S.find_last_not_of(" \t");
			return Begin == std::string::npos ? "" : S.substr(Begin, End + 1 - Begin);
		}

		Value alternative(const std::string &Text) {
			size_t Arrow = Text.find("=>");
			if (Arrow == std::string::npos)
				throw std::runtime_error("--swap needs 'old => new': " + Text);
			Value Out = Value::makeObject();
			Out.set("find", Value::makeString(trimmed(Text.substr(0, Arrow))));
			Value &Options = Out.set("options", Value::makeArray());
			std::string Rest = Text.substr(Arrow + 2);
			for (size_t At = 0; At != std::string::npos;) {
				size_t Bar = Rest.find(" | ", At);
				Options.push(Value::makeString(trimmed(Rest.substr(At, Bar == std::string::npos ? Bar : Bar - At))));
				At = Bar == std::string::npos ? Bar : Bar + 3;
			}
			return Out;
		}
	} // namespace

	int runStockfish(int Argc, char **Argv) {
		bool IsTry = std::string(Argv[1]) == "try", Json = false, Write = false;
		std::vector<std::string> Given;
		Value Args = Value::makeObject(), Swaps = Value::makeArray(), Inputs = Value::makeObject();
		std::string Setup;
		for (int I = 2; I < Argc; ++I) {
			std::string A = Argv[I];
			auto Next = [&]() -> std::string {
				if (I + 1 >= Argc)
					throw std::runtime_error("missing value for " + A);
				return Argv[++I];
			};
			if (A == "help" || A == "--help") {
				std::fputs(kUsage, stdout);
				return 0;
			}
			if (A == "--run") {
				Args.set("run", Value::makeString(readFile(Next())));
			} else if (A == "--level") {
				Args.set("level", Value::makeString(Next()));
			} else if (A == "--budget" || A == "--time") {
				Args.set(A.substr(2), Value::makeNumber(std::atof(Next().c_str())));
			} else if (A == "--per") {
				Args.set("calls", Value::makeNumber(std::atof(Next().c_str())));
			} else if (A == "--swap") {
				Swaps.push(alternative(Next()));
			} else if (A == "--with") {
				std::string Input = Next();
				size_t Equals = Input.find('=');
				if (Equals == std::string::npos)
					throw std::runtime_error("--with needs name=kind: " + Input);
				Inputs.set(Input.substr(0, Equals), Value::makeString(Input.substr(Equals + 1)));
			} else if (A == "--setup") {
				Setup = Next();
			} else if (A == "--json") {
				Json = true;
			} else if (A == "--write" && !IsTry) {
				Write = true;
			} else if (A.rfind("--", 0) == 0 && Given.empty()) {
				throw std::runtime_error("unknown option " + A);
			} else {
				Given.push_back(A);
			}
		}
		if (Given.empty()) {
			std::fputs(kUsage, stdout);
			return 2;
		}
		bool IsQuestion = IsTry && Swaps.array.empty();
		if (IsQuestion) {
			Value Question = Value::makeObject();
			Value &Options = Question.set("options", Value::makeArray());
			for (const std::string &Option : Given)
				Options.push(Value::makeString(Option));
			Question.set("inputs", Inputs);
			Question.set("setup", Value::makeString(Setup));
			Args.set("questions", Value::makeArray()).push(Question);
		} else {
			if (Given.size() != 1)
				throw std::runtime_error("give one file");
			Args.set("path", Value::makeString(Given[0]));
			if (!Swaps.array.empty())
				Args.set("alternatives", Swaps);
		}
		if (Write)
			Args.set("full", Value::makeBool(true));
		ToolResult Result = callTool(IsTry ? "lms_try" : "lms_stockfish", Args);
		if (Write && Result.data.find("changed")->boolean) {
			std::ofstream(Given[0], std::ios::binary) << Result.data.find("code")->string;
			if (!Json)
				std::printf("written to %s\n", Given[0].c_str());
		}
		std::fputs((Json ? json::dump(Result.data, 1) + "\n" : Result.text).c_str(), stdout);
		return 0;
	}
} // namespace lms