//===--- Provenance.cpp - Versions lms was built and calibrated with -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Provenance.h"
#include "Flags.h"
#include "Model.h"

#include <cstdio>
#include <cstdlib>

namespace lms {
  namespace {
    std::vector<long> versionParts(std::string_view V) {
      std::vector<long> Parts;
      size_t Start = 0;
      while (Start <= V.size()) {
        size_t Dot = V.find('.', Start);
        std::string Part(V.substr(Start, Dot == std::string_view::npos ? std::string_view::npos : Dot - Start));
        char *End = nullptr;
        long N = std::strtol(Part.c_str(), &End, 10);
        if (Part.empty() || *End != '\0')
          return {};
        Parts.push_back(N);
        if (Dot == std::string_view::npos)
          break;
        Start = Dot + 1;
      }
      return Parts;
    }

    std::string orUnknown(const std::string &S) { return S.empty() ? "unknown" : S; }
  } // namespace

  int compareVersions(std::string_view A, std::string_view B) {
    std::vector<long> X = versionParts(A), Y = versionParts(B);
    for (size_t I = 0; I < X.size() || I < Y.size(); ++I) {
      long L = I < X.size() ? X[I] : 0, R = I < Y.size() ? Y[I] : 0;
      if (L != R)
        return L < R ? -1 : 1;
    }
    return 0;
  }

  int tagsBehind(const Model &M) {
    // Luau tags are 0.NNN with one release per NNN, so the distance is the difference of the last part.
    std::vector<long> Calibrated = versionParts(M.meta.luauTag), Built = versionParts(kLuauTag);
    if (Calibrated.size() != 2 || Built.size() != 2 || Calibrated[0] != Built[0])
      return 0;
    return int(Built[1] - Calibrated[1]);
  }

  std::vector<std::string> provenanceWarnings(const Model &M) {
    std::vector<std::string> Out;
    if (M.meta.schemaVersion == 0) {
      Out.push_back("the model has no provenance (no \"meta\" block): its Luau version is unknown");
      return Out;
    }
    if (M.meta.schemaVersion < kModelSchemaVersion)
      Out.push_back("the model has an older layout (schema " + std::to_string(M.meta.schemaVersion) +
                    "): builtins it prices by number fall back to a generic cost");
    if (M.meta.luauTag != kLuauTag) {
      int Behind = tagsBehind(M);
      std::string Distance = Behind > 0   ? " (" + std::to_string(Behind) + " releases behind)"
                             : Behind < 0 ? " (" + std::to_string(-Behind) + " releases ahead)"
                                          : "";
      Out.push_back("the model was calibrated on Luau " + orUnknown(M.meta.luauTag) + " and lms runs Luau " +
                    kLuauTag + Distance + ": compare files with it, but treat absolute times as approximate");
    }
    if (studioFlagsMeta().luauTag != kLuauTag)
      Out.push_back(std::string("the Roblox Studio flag list was read for Luau ") + studioFlagsMeta().luauTag.c_str() +
                    " and lms runs Luau " + kLuauTag + ": bytecode may differ from what Studio compiles");
    if (M.meta.status != "calibrated" && M.meta.status != "anchored")
      Out.push_back("the model is marked \"" + orUnknown(M.meta.status) +
                    "\", not \"calibrated\": absolute times are approximate");
    return Out;
  }

  json::Value provenanceToJson(const Model &M) {
    json::Value Out = json::Value::makeObject();
    Out.set("lms", json::Value::makeString(kLmsVersion));
    Out.set("luau", json::Value::makeString(kLuauTag));
    Out.set("studio_flags_luau", json::Value::makeString(studioFlagsMeta().luauTag.c_str()));
    json::Value &Meta = Out.set("model", json::Value::makeObject());
    Meta.set("schema_version", json::Value::makeNumber(M.meta.schemaVersion));
    Meta.set("luau_tag", json::Value::makeString(M.meta.luauTag));
    Meta.set("studio_version", json::Value::makeString(M.meta.studioVersion));
    Meta.set("calibrated", json::Value::makeString(M.meta.calibrated));
    Meta.set("machine", json::Value::makeString(M.meta.machine));
    Meta.set("status", json::Value::makeString(M.meta.status));
    if (!M.localProfile.empty())
      Out.set("local_profile", json::Value::makeString(M.localProfile));
    Out.set("tags_behind", json::Value::makeNumber(tagsBehind(M)));
    json::Value &Warnings = Out.set("warnings", json::Value::makeArray());
    for (const std::string &W : provenanceWarnings(M))
      Warnings.push(json::Value::makeString(W));
    return Out;
  }

  void printProvenanceWarnings(const Model &M) {
    std::vector<std::string> Warnings = provenanceWarnings(M);
    for (const std::string &W : Warnings)
      std::fprintf(stderr, "lms: warning: %s\n", W.c_str());
    if (!Warnings.empty())
      std::fprintf(stderr, "lms: `lms update --check` shows whether GitHub has a newer model\n");
  }

  void printVersion(const Model &M) {
    std::printf("lms %s\n", kLmsVersion);
    std::printf("Luau %s, with the flags Roblox Studio turns on (list read for Luau %s)\n", kLuauTag,
                studioFlagsMeta().luauTag.c_str());
    if (M.meta.schemaVersion == 0)
      std::printf("model: no provenance\n");
    else
      std::printf("model: calibrated on Luau %s in Roblox Studio %s, %s, %s (%s)\n", orUnknown(M.meta.luauTag).c_str(),
                  orUnknown(M.meta.studioVersion).c_str(), orUnknown(M.meta.calibrated).c_str(),
                  orUnknown(M.meta.machine).c_str(), orUnknown(M.meta.status).c_str());
    if (!M.meta.anchored.empty())
      std::printf("rescaled from Studio anchors: %s\n", M.meta.anchored.c_str());
    if (!M.localProfile.empty())
      std::printf("%s\n", M.localProfile.c_str());
    for (const std::string &W : provenanceWarnings(M))
      std::printf("warning: %s\n", W.c_str());
  }
} // namespace lms
