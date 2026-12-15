//===--- Embedded.h - Files compiled into the executable --------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once
#include <string_view>

namespace lms {
    /// data/model.json: the calibrated cost model.
    std::string_view embeddedModel();

    /// data/flags.json: the Luau flags as Roblox Studio sets them.
    std::string_view embeddedFlags();

    /// data/anchors.json: the benchmarks that rescale the model, with their reference times.
    std::string_view embeddedAnchors();

    /// mock/roblox_mock.luau: the Roblox API mock.
    std::string_view embeddedMock();
} // namespace lms