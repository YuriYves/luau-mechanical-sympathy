#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string_view>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
		std::string_view embeddedModel();
		std::string_view embeddedFlags();
		std::string_view embeddedAnchors();
		std::string_view embeddedMock();
		std::string_view embeddedApi();
} // namespace lms