#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	struct FlagsMeta {
		std::string luauTag;
		std::string studioVersion;
		std::string studioRead;
		std::string endpointRead;
	};
	void applyStudioFlags();
	const FlagsMeta &studioFlagsMeta();
	int runFlags(int Argc, char **Argv);
}