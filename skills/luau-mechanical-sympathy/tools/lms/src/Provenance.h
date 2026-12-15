//===--- Provenance.h - Versions lms was built and calibrated with -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// A prediction depends on three versions: lms itself, the Luau it was compiled with, and the Luau the model was calibrated on in Roblox Studio.
// They drift apart as Luau ships new releases, so lms reports all three and warns when the model no longer matches the VM it runs.
//===----------------------------------------------------------------------===//

#pragma once

#include "Json.h"

#include <string>
#include <string_view>
#include <vector>

#ifndef LMS_VERSION
#define LMS_VERSION "unknown"
#endif
#ifndef LMS_LUAU_TAG
#define LMS_LUAU_TAG "unknown"
#endif

namespace lms {
  struct Model;

  inline constexpr const char *kLmsVersion = LMS_VERSION;
  inline constexpr const char *kLuauTag = LMS_LUAU_TAG;
  /// The newest model.json layout this build reads.
  inline constexpr int kModelSchemaVersion = 2;

  /// Compares dotted versions ("0.750", "1.0.0") part by part: negative, zero or positive.
  int compareVersions(std::string_view A, std::string_view B);

  /// Luau releases between the model's tag and the compiled one, positive when the compiled Luau is newer. 0 when either is unknown.
  int tagsBehind(const Model &M);

  /// Reasons to trust the model's absolute times less: version mismatches and a status other than "calibrated".
  std::vector<std::string> provenanceWarnings(const Model &M);

  /// The three versions, tags_behind and the warnings, for --json output.
  json::Value provenanceToJson(const Model &M);

  /// Prints the warnings to stderr, one line each.
  void printProvenanceWarnings(const Model &M);

  /// Prints what `lms --version` shows.
  void printVersion(const Model &M);
} // namespace lms
