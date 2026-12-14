//===--- Embedded.h - Files compiled into the executable --------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once
#include <string_view>

namespace lms {
    /// data/model.json: the calibrated cost model.
    std::string_view embeddedModel();

    /// mock/roblox_mock.luau: the Roblox API mock.
    std::string_view embeddedMock();
} // namespace lms