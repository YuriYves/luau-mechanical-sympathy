#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Json.h"
#include "Model.h"
#include "Project.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <set>
#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	enum class Severity { Error, Warning, Info };

	struct StaticRule {
		const char *Id;
		const char *Category;
		const char *Why;
		const char *Fix;
		const char *Next;
	};

	struct Finding {
		const StaticRule *Rule = nullptr;
		Severity Level = Severity::Warning;
		int File = 0;
		int Line = 0;
		int Column = 0;
		std::string Message;
		Heat Place;
		double Nanoseconds = 0.0;

		double PerRun() const { return Nanoseconds * Place.Turns; }
		double PerSecond() const { return Nanoseconds * Place.PerSecond(); }
	};

	struct HotFunction {
		std::string Name;
		int File = 0;
		int Line = 0;
		Heat Place;
	};

	struct StaticOptions {
		double Items = 100.0;
		Severity Least = Severity::Warning;
		std::set<std::string> Only;
		std::set<std::string> Skip;
		size_t Top = 30;
	};

	struct StaticReport {
		std::vector<std::string> Files;
		std::vector<std::string> Unread;
		std::vector<Finding> Findings;
		std::vector<HotFunction> Hot;
		size_t Functions = 0;
		size_t Lines = 0;
		size_t Below = 0;
		size_t Ignored = 0;
	};

	const std::vector<StaticRule> &StaticRules();
	const StaticRule *FindStaticRule(const std::string &Id);
	std::vector<Finding> Inspect(const Project &P, const Model &M, int File, double Items);

	std::vector<SourceText> ReadSources(const std::string &Path);
	StaticReport CheckStatic(const Model &M, const std::vector<SourceText> &Files, const StaticOptions &Options);
	std::string StaticText(const StaticReport &Report, const StaticOptions &Options);
	json::Value StaticJson(const StaticReport &Report, const StaticOptions &Options);

	const char *SeverityName(Severity Level);
	Severity SeverityNamed(const std::string &Name);
} // namespace lms
