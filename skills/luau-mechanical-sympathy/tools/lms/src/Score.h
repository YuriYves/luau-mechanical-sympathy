#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Bytecode.h"
#include "Model.h"
#include "Runtime.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	struct Flag {
		std::string kind;
		int line = 0;
		std::string op;
		std::string detail;
		double ns = 0.0;
	};
	
	struct AllocationSummary {
		double bytes = 0.0;
		double blocks = 0.0;
		int repeatedSites = 0;
	};
	
	struct Score {
		double ns = 0.0;
		PerCategory<double> categories{};
		std::map<int, double> lines;
		std::vector<Flag> flags;
		AllocationSummary allocation;
	};

	struct ScoreOptions {
		bool isStatic = false;
		double trip = 100.0;
	};

	using TraceMap = std::unordered_map<const Proto *, SiteTable>;
	SiteTable staticSites(const Function &F, double Trip);

	Score score(const Model &M, const std::vector<Function> &Functions, const TraceMap &Traced, const ScoreOptions &Options);
}