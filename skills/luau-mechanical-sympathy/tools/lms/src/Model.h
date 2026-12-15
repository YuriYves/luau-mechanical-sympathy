//===--- Model.h - Measured cost model of the Roblox Luau VM ----*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// All costs are nanoseconds on the calibration machine. Scores are reported in VM cycles: 1 VM cycle = the cost of LOADNIL, the cheapest bytecode.
//===----------------------------------------------------------------------===//

#pragma once

#include <array>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace lms {
  enum class Category { VmIssue, VmStall, Alloc, Calls, RobloxApi, Branch, Data, Index, Count };

  constexpr size_t kCategoryCount = size_t(Category::Count);

  const char *categoryName(Category C);

  template <typename T> using PerCategory = std::array<T, kCategoryCount>;

  /// Issue cost, result latency and divider-unit occupancy of one executed bytecode.
  struct OpCost {
    double issue = 2.0;
    double latency = 3.0;
    double occupancy = 0.0;
  };

  /// A name->cost table with a "_default" entry.
  class CostTable {
  public:
    double get(std::string_view Name) const;
    bool contains(std::string_view Name) const;
    void set(std::string Name, double Cost) { Costs[std::move(Name)] = Cost; }

  private:
    std::unordered_map<std::string, double> Costs;
  };

  struct ApiCosts {
    CostTable get, set, call, ctor, cframeCall;
    double cframeGet = 0.0;
    double arith = 0.0;
    double arithVector = 0.0;
    std::unordered_set<std::string> signals;
  };

  struct VerdictParams {
    double k = 1.0;
    double noise = 0.02;
    PerCategory<double> relSigma{};
    PerCategory<double> nonCancel{};
  };

  enum class AllocMode { Gc, NoGc };

  /// The "meta" block of model.json: what the model was calibrated on.
  struct ModelMeta {
    int schemaVersion = 0;
    std::string minLmsVersion;
    std::string luauTag;
    std::string studioVersion;
    std::string calibrated;
    std::string machine;
    std::string status;
    /// For an "anchored" model: when and from what the costs were rescaled.
    std::string anchored;
  };

  /// One factor per category, all 1.
  inline PerCategory<double> unitScale() {
    PerCategory<double> Out;
    Out.fill(1.0);
    return Out;
  }

  struct Model {
    ModelMeta meta;
    /// Multiplies every charge of a category: rescaling from Studio anchors ("category_scale" in model.json), times the
    /// local profile from `lms build`.
    PerCategory<double> scale = unitScale();
    /// One line on the local profile in use, empty without one.
    std::string localProfile;
    double unitNs = 1.0;
    int window = 6;
    double storeForwardNs = 0.0;
    double slowPathNs = 25.0;
    double mispredictNs = 0.0;
    double subnormalNs = 0.0;
    double hashNumericKeyNs = 0.0;
    double allocPerByteNs = 0.0;
    double allocPerBlockNs = 0.0;

    std::unordered_map<std::string, OpCost> ops;
    CostTable cfunctions;
    CostTable events;
    CostTable variants;
    ApiCosts api;
    VerdictParams verdict;

    /// Cost of \p Key, falling back to \p Base and then to a generic cost.
    const OpCost &op(const std::string &Key, const std::string &Base) const;

    /// Loads a model.json document.
    static Model load(std::string_view Json, AllocMode Mode);

  private:
    OpCost Fallback;
  };
} // namespace lms