//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "StaticCommand.h"

#include "Json.h"
#include "McpTools.h"
#include "Static.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	namespace {
		using json::Value;

		constexpr const char *Usage = R"(lms static - find slow patterns and leaks without running the code

  usage: lms static PATH [options]
         lms static rules [RULE]

  PATH is a file or a folder. In a folder, calls are followed from one file to another.

  options:
    --items N        items assumed in a loop whose length is not written (default 100)
    --level L        the least to report: error, warning (default) or info
    --only A,B       only these rules or categories
    --skip A,B       leave these rules or categories out
    --top N          findings to show (default 30)
    --fail-on L      exit with 1 when there is a finding of this level or worse
    --json           the answer as JSON

  In the code, `-- lms-ignore: rule` silences its own line, or the next one when it
  is alone on a line. `-- lms-ignore-file: rule` silences the file.
)";

		int ShowRules(const std::string &Id) {
			if (!Id.empty() && !FindStaticRule(Id)) throw std::runtime_error("no rule '" + Id + "'");
			std::string Category;
			for (const StaticRule &R : StaticRules()) {
				if (!Id.empty() && Id != R.Id) continue;
				if (Category != R.Category) std::printf("%s%s\n", Category.empty() ? "" : "\n", (Category = R.Category).c_str());
				std::printf("  %s\n      %s\n      %s\n", R.Id, R.Why, R.Fix);
				if (*R.Next) std::printf("      See %s.\n", R.Next);
			}
			return 0;
		}

		Value Split(const std::string &Text) {
			Value Out = Value::makeArray();
			for (size_t At = 0; At <= Text.size();) {
				size_t Comma = std::min(Text.find(',', At), Text.size());
				if (Comma > At) Out.push(Value::makeString(Text.substr(At, Comma - At)));
				At = Comma + 1;
			}
			return Out;
		}
	} // namespace

	int RunStatic(int Argc, char **Argv) {
		Value Arguments = Value::makeObject();
		std::string Path, Failing;
		bool IsJson = false;
		for (int I = 2; I < Argc; ++I) {
			std::string Option = Argv[I];
			auto Next = [&]() -> std::string {
				if (I + 1 >= Argc) throw std::runtime_error("missing value for " + Option);
				return Argv[++I];
			};
			if (Option == "help" || Option == "--help") {
				std::fputs(Usage, stdout);
				return 0;
			}
			if (Option == "rules" && Path.empty()) return ShowRules(I + 1 < Argc ? Argv[I + 1] : "");
			if (Option == "--items" || Option == "--top") Arguments.set(Option.substr(2), Value::makeNumber(std::atof(Next().c_str())));
			else if (Option == "--level") Arguments.set("level", Value::makeString(Next()));
			else if (Option == "--only" || Option == "--skip") Arguments.set(Option.substr(2), Split(Next()));
			else if (Option == "--fail-on") Failing = Next();
			else if (Option == "--json") IsJson = true;
			else if (Option.rfind("--", 0) == 0) throw std::runtime_error("unknown option " + Option);
			else if (Path.empty()) Path = Option;
			else throw std::runtime_error("give one file or folder");
		}
		if (Path.empty()) {
			std::fputs(Usage, stdout);
			return 2;
		}
		Arguments.set("path", Value::makeString(Path));
		ToolResult Result = callTool("lms_static", Arguments);
		std::fputs((IsJson ? json::dump(Result.data, 1) + "\n" : Result.text).c_str(), stdout);
		if (Failing.empty()) return 0;

		Severity Worst = SeverityNamed(Failing);
		for (const Value &Row : Result.data.find("findings")->array)
			if (SeverityNamed(Row.find("severity")->string) <= Worst) return 1;
		return 0;
	}
} // namespace lms
