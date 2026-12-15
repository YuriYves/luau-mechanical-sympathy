//===--- Model.cpp - Measured cost model of the Roblox Luau VM --*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Model.h"
#include "Json.h"
#include "Provenance.h"

#include <stdexcept>

namespace lms {
  namespace {
    constexpr const char *kCategoryNames[kCategoryCount] = {"vm_issue", "vm_stall", "alloc", "calls",
                                                          "roblox_api", "branch", "data", "index"};

    const json::Value &require(const json::Value &Object, std::string_view Key) {
      const json::Value *V = Object.find(Key);
      if (!V)
        throw std::runtime_error("model.json: missing '" + std::string(Key) + "'");
      return *V;
    }

    CostTable readTable(const json::Value &Object) {
      CostTable Table;
      for (const auto &[Name, V] : Object.object)
        if (V.isNumber())
          Table.set(Name, V.number);
      return Table;
    }

    std::string stringOr(const json::Value &Object, std::string_view Key) {
      const json::Value *V = Object.find(Key);
      return V && V->kind == json::Value::Kind::String ? V->string : std::string();
    }

    PerCategory<double> readPerCategory(const json::Value &Object) {
      PerCategory<double> Out{};
      for (size_t I = 0; I < kCategoryCount; ++I)
        Out[I] = Object.numberOr(kCategoryNames[I], 0.0);
      return Out;
    }
  } // namespace

  const char *categoryName(Category C) { return kCategoryNames[size_t(C)]; }

  //===----------------------------------------------------------------------===//
  // CostTable
  //===----------------------------------------------------------------------===//

  double CostTable::get(std::string_view Name) const {
    auto It = Costs.find(std::string(Name));
    if (It != Costs.end())
      return It->second;
    auto Default = Costs.find("_default");
    return Default != Costs.end() ? Default->second : 0.0;
  }

  bool CostTable::contains(std::string_view Name) const { return Costs.count(std::string(Name)) != 0; }

  //===----------------------------------------------------------------------===//
  // Model
  //===----------------------------------------------------------------------===//

  const OpCost &Model::op(const std::string &Key, const std::string &Base) const {
    if (auto It = ops.find(Key); It != ops.end())
      return It->second;
    if (auto It = ops.find(Base); It != ops.end())
      return It->second;
    if (auto It = ops.find("_default"); It != ops.end())
      return It->second;
    return Fallback;
  }

  Model Model::load(std::string_view Text, AllocMode Mode) {
    json::Value Doc = json::parse(Text);
    Model M;
    // A model without "meta" predates provenance: it loads, and provenanceWarnings says so.
    if (const json::Value *Meta = Doc.find("meta")) {
      M.meta.schemaVersion = int(Meta->numberOr("schema_version", 0));
      M.meta.minLmsVersion = stringOr(*Meta, "min_lms_version");
      M.meta.luauTag = stringOr(*Meta, "luau_tag");
      M.meta.studioVersion = stringOr(*Meta, "studio_version");
      M.meta.calibrated = stringOr(*Meta, "calibrated");
      M.meta.machine = stringOr(*Meta, "machine");
      M.meta.status = stringOr(*Meta, "status");
      M.meta.anchored = stringOr(*Meta, "anchored");
    }
    if (M.meta.schemaVersion > kModelSchemaVersion)
      throw std::runtime_error("model.json has schema " + std::to_string(M.meta.schemaVersion) +
                               " and this lms reads up to schema " + std::to_string(kModelSchemaVersion) +
                               ": update lms");
    if (!M.meta.minLmsVersion.empty() && compareVersions(kLmsVersion, M.meta.minLmsVersion) < 0)
      throw std::runtime_error("model.json needs lms " + M.meta.minLmsVersion + " or newer, this is lms " +
                               kLmsVersion + ": update lms");
    M.unitNs = require(Doc, "unit_ns").number;
    M.window = int(require(Doc, "window").number);
    M.storeForwardNs = Doc.numberOr("store_forward_ns", 0.0);
    M.slowPathNs = Doc.numberOr("slow_path_ns", 25.0);
    M.mispredictNs = require(Doc, "mispredict_ns").number;
    M.subnormalNs = require(Doc, "subnormal_ns").number;
    M.hashNumericKeyNs = require(Doc, "hash_numeric_key_ns").number;

    const json::Value &Alloc = require(Doc, Mode == AllocMode::Gc ? "alloc_gc" : "alloc_nogc");
    M.allocPerByteNs = require(Alloc, "per_byte").number;
    M.allocPerBlockNs = require(Alloc, "per_extra_block").number;

    for (const auto &[Key, V] : require(Doc, "ops").object)
      if (V.isArray() && V.array.size() == 3)
        M.ops[Key] = OpCost{V.array[0].number, V.array[1].number, V.array[2].number};

    M.cfunctions = readTable(require(Doc, "cfunctions"));
    M.events = readTable(require(Doc, "events"));
    M.variants = readTable(require(Doc, "variants"));

    const json::Value &Api = require(Doc, "api");
    M.api.get = readTable(require(Api, "get"));
    M.api.set = readTable(require(Api, "set"));
    M.api.call = readTable(require(Api, "call"));
    M.api.ctor = readTable(require(Api, "ctor"));
    M.api.cframeCall = readTable(require(Api, "cframe_call"));
    M.api.cframeGet = require(Api, "cframe_get").number;
    M.api.arith = require(Api, "arith").number;
    M.api.arithVector = require(Api, "arith_v").number;
    for (const json::Value &S : require(Doc, "signals").array)
      M.api.signals.insert(S.string);

    if (const json::Value *Scale = Doc.find("category_scale"))
      for (size_t I = 0; I < kCategoryCount; ++I)
        M.scale[I] = Scale->numberOr(kCategoryNames[I], 1.0);

    const json::Value &Verdict = require(Doc, "verdict");
    M.verdict.k = require(Verdict, "k").number;
    M.verdict.noise = Verdict.numberOr("noise", 0.02);
    M.verdict.relSigma = readPerCategory(require(Verdict, "rel_sigma"));
    M.verdict.nonCancel = readPerCategory(require(Verdict, "noncancel"));
    return M;
  }
} // namespace lms