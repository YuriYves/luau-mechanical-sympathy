#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Model.h"
#include "Score.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>

//===----------------------------------------------------------------------===//
// Namespace
//===----------------------------------------------------------------------===//

namespace lms {
	struct Verdict {
		enum class Kind { Tie, Probably, Significantly };
		Kind kind = Kind::Tie;
		int faster = -1;
		double confidence = 0.5;
		double differencePct = 0.0;
		double errorPct = 0.0;

		const char *label() const;
	};
	double pairSigma(const Model &M, const Score &A, const Score &B);
	Verdict compare(const Model &M, const Score &A, const Score &B);
} // namespace lms