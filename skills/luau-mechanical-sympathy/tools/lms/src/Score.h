//===--- Score.h - Cost of an executed Luau program -------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include "Bytecode.h"
#include "Model.h"
#include "Runtime.h"

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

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
    /// Sites executed many times that allocate on every execution.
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
    /// No execution: every loop runs \c trip times, branches are 50/50.
    bool isStatic = false;
    double trip = 100.0;
  };

  using TraceMap = std::unordered_map<const Proto *, SiteTable>;

  /// Sites assumed by the static mode for \p F.
  SiteTable staticSites(const Function &F, double Trip);

  Score score(const Model &M, const std::vector<Function> &Functions, const TraceMap &Traced,
              const ScoreOptions &Options);
} // namespace lms