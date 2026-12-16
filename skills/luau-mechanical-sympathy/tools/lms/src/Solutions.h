//===--- Solutions.h - The skill's catalog of solutions ---------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Lists, prints and checks the solutions folder of the skill: one folder per solution, with a SOLUTION.md (front matter + explanation), a module and a test. The catalog is read from the folders themselves, so there is no index to fall out of date; INDEX.md is generated from them for people browsing the repository. --sync reads the latest catalog from the GitHub repository.
//===----------------------------------------------------------------------===//

#pragma once

#include <string>
#include <vector>

namespace lms {
		/// Runs `lms solutions ...`; Argv[1] is "solutions".
		int runSolutions(int Argc, char **Argv);

		struct SolutionEntry {
			std::string id;
			std::string title;
			std::string summary;
			std::vector<std::string> tags;
		};

		/// The solutions that match any of \p Words (all of them without words), best matches first.
		std::vector<SolutionEntry> findSolutions(const std::vector<std::string> &Words);

		/// One solution: \p Part is "doc", "code", or "" for both.
		std::string solutionText(const std::string &Id, const std::string &Part);
} // namespace lms