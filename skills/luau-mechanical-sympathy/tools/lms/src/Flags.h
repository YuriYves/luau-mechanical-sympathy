//===--- Flags.h - Luau flags as Roblox Studio sets them --------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Luau ships new compiler and VM behaviour behind flags that are off by default in the open-source build.
// Roblox turns some of them on, and they change the bytecode (table.create and table.clear become builtins, required functions are not inlined, @noinline exists).
// lms sets every Luau flag it is built with to the value in data/flags.json, so it compiles and runs code the way Studio does.
// `lms flags --update` regenerates that file from Roblox's public client settings and, when given one, a dump read inside Studio; the Studio dump wins.
//===----------------------------------------------------------------------===//

#pragma once

#include <string>

namespace lms {
  /// The "meta" block of flags.json: where the values were read.
  struct FlagsMeta {
    std::string luauTag;
    std::string studioVersion;
    std::string studioRead;
    std::string endpointRead;
  };

  /// Sets the Luau flags lms is built with to the values in the embedded flags.json. Call before compiling anything.
  void applyStudioFlags();

  /// The meta block of the flags applied by applyStudioFlags().
  const FlagsMeta &studioFlagsMeta();

  /// `lms flags`: list the flags, print the Studio script, or regenerate flags.json.
  int runFlags(int Argc, char **Argv);
} // namespace lms
