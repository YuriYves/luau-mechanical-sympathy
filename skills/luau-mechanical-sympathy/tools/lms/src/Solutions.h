#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
		int runSolutions(int Argc, char **Argv);
		struct SolutionEntry {
			std::string id;
			std::string title;
			std::string summary;
			std::vector<std::string> tags;
		};
		std::vector<SolutionEntry> findSolutions(const std::vector<std::string> &Words);
		std::string solutionText(const std::string &Id, const std::string &Part);
}