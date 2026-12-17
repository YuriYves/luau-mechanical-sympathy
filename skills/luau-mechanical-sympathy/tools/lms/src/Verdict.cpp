//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Verdict.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cmath>

namespace lms {
	namespace {
		constexpr double kSignificantZ = 1.645;
		constexpr double kProbableZ = 0.674;
		constexpr double kMinimumDifferencePct = 3.0;

		double positiveTotal(const Score &S) {
			double Total = 0.0;
			for (double V : S.categories)
				Total += std::max(V, 0.0);
			return Total;
		}
	} // namespace
	
	const char *Verdict::label() const {
		switch (kind) {
		case Kind::Significantly: return "SIGNIFICANTLY_FASTER";
		case Kind::Probably: return "PROBABLY_FASTER";
		case Kind::Tie: return "TIE";
		}
		return "TIE";
	}
	
	double pairSigma(const Model &M, const Score &A, const Score &B) {
		double Ta = positiveTotal(A), Tb = positiveTotal(B);
		if (Ta == 0.0 || Tb == 0.0)
			return 0.05;
		double Variance = 0.0;
		for (size_t C = 0; C < kCategoryCount; ++C) {
			double Sigma = M.verdict.relSigma[C];
			double Xa = std::max(A.categories[C], 0.0), Xb = std::max(B.categories[C], 0.0);
			double Common = std::min(Xa, Xb);
			double OnlyA = Sigma * (Xa - Common) / Ta;
			double OnlyB = Sigma * (Xb - Common) / Tb;
			double Shared = Sigma * M.verdict.nonCancel[C] * Common;
			Variance += OnlyA * OnlyA + OnlyB * OnlyB + Shared * Shared * (1 / (Ta * Ta) + 1 / (Tb * Tb));
		}
		return M.verdict.k * std::sqrt(Variance + M.verdict.noise * M.verdict.noise);
	}
	
	Verdict compare(const Model &M, const Score &A, const Score &B) {
		Verdict V;
		double LogRatio = A.ns > 0 && B.ns > 0 ? std::log(B.ns / A.ns) : 0.0;
		double Sigma = pairSigma(M, A, B);
		double Z = Sigma > 0 ? std::fabs(LogRatio) / Sigma : INFINITY;
		V.confidence = 0.5 * (1 + std::erf(Z / std::sqrt(2.0)));
		V.differencePct = 100 * (std::exp(std::fabs(LogRatio)) - 1);
		V.errorPct = 100 * kSignificantZ * Sigma;
		if (Z >= kSignificantZ && V.differencePct >= kMinimumDifferencePct)
			V.kind = Verdict::Kind::Significantly;
		else if (Z >= kProbableZ)
			V.kind = Verdict::Kind::Probably;
		else
			return V;
		V.faster = LogRatio > 0 ? 0 : 1;
		return V;
	}
} // namespace lms