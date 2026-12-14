//===--- Verdict.h - Is one version significantly faster? -------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include "Model.h"
#include "Score.h"

#include <string>

namespace lms {
  struct Verdict {
    enum class Kind { Tie, Probably, Significantly };

    Kind kind = Kind::Tie;
    /// 0 when A is faster, 1 when B is faster, -1 for a tie.
    int faster = -1;
    /// Probability that the predicted order is the real one.
    double confidence = 0.5;
    /// |B/A - 1| in percent.
    double differencePct = 0.0;
    /// 90% model error band of ln(B/A), as a percentage.
    double errorPct = 0.0;

    const char *label() const;
  };

  /// 1-sigma uncertainty of ln(B/A): cost both versions share mostly cancels, the part that differs carries its category's full relative error.
  double pairSigma(const Model &M, const Score &A, const Score &B);

  Verdict compare(const Model &M, const Score &A, const Score &B);
} // namespace lms