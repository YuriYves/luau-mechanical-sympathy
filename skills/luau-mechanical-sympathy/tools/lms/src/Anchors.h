#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	struct Model;
	int runAnchors(int Argc, char **Argv);
	int runBuild(int Argc, char **Argv);
	void applyLocalProfile(Model &M);
} // namespace lms