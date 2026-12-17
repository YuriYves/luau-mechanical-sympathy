#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Json.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>
#include <string_view>
#include <vector>

#ifndef LMS_VERSION
#define LMS_VERSION "unknown"
#endif
#ifndef LMS_LUAU_TAG
#define LMS_LUAU_TAG "unknown"
#endif

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	struct Model;
	
	inline constexpr const char *kLmsVersion = LMS_VERSION;
	inline constexpr const char *kLuauTag = LMS_LUAU_TAG;
	inline constexpr int kModelSchemaVersion = 2;

	int compareVersions(std::string_view A, std::string_view B);
	int tagsBehind(const Model &M);

	std::vector<std::string> provenanceWarnings(const Model &M);
	json::Value provenanceToJson(const Model &M);

	void printProvenanceWarnings(const Model &M);
	void printVersion(const Model &M);
}