//===--- Anchors.h - Rescaling the model from a few real benchmarks -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// The anchors are a dozen benchmarks built like real code (data/anchors.json), with their times in Roblox Studio and
// in lms on the calibration machine. Timed again somewhere else, they give one factor per kind of work (VM dispatch
// and arithmetic, table indexing, calls, allocation), pulled toward a common factor so that a kind few anchors exercise
// cannot run away. Two uses:
//   lms anchors fit   Studio times after a Luau release -> category_scale in model.json, without a full recalibration
//   lms build         native times on this computer -> a local profile lms applies to every prediction
//===----------------------------------------------------------------------===//

#pragma once

#include <string>

namespace lms {
  struct Model;

  /// Runs `lms anchors ...`; Argv[1] is "anchors".
  int runAnchors(int Argc, char **Argv);

  /// Runs `lms build ...`; Argv[1] is "build".
  int runBuild(int Argc, char **Argv);

  /// Applies the local profile written by `lms build`, when there is one for this Luau version.
  void applyLocalProfile(Model &M);
} // namespace lms
