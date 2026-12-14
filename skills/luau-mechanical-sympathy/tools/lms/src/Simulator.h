//===--- Simulator.h - Dispatch/latency simulator for VM code ---*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// The uiCA/llvm-mca idea one level up: every executed VM instruction has an  issue cost I (serial dispatch), a latency L (until dependents can read its result) and an occupancy O of the non-pipelined divider.
// At most W instructions are in flight. Reading a whole TValue soon after it was written piecewise stalls dispatch (failed store forwarding).
//   issue_i  = max(issue_{i-1} + I_{i-1}, finish_{i-W}, store-forward stalls)
//   start_i  = max(issue_i, ready[sources], divider free)
//   finish_i = start_i + L_i
//===----------------------------------------------------------------------===//

#pragma once

#include "Bytecode.h"
#include "Model.h"

#include <string>
#include <vector>

namespace lms {
  struct Step {
    const Instr *instr = nullptr;
    std::string key;
    std::string base;
    const OpCost *cost = nullptr;
    std::vector<int> sources;
    std::vector<bool> wholeRead;
    std::vector<int> destinations;
    bool usesDivider = false;
    bool splitWrite = false;
  };

  /// Fast-path execution order of the straight-line code [Begin, End): a builtin FASTCALL skips its fallback and writes the skipped CALL's result.
  std::vector<Step> linearize(const Proto *P, const std::vector<Instr> &Code, size_t Begin, size_t End);

  /// Steady-state ns per execution of \p Steps repeated back to back (a hot loop body).
  double simulateSteady(const std::vector<Step> &Steps, const Model &M);

  /// ns of a single cold execution of \p Steps.
  double simulateOnce(const std::vector<Step> &Steps, const Model &M);
} // namespace lms