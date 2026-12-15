//===--- Flags.h - Luau flags as Roblox Studio sets them --------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Luau ships new compiler and VM behaviour behind flags that are off by default in the open-source build.
// Roblox turns some of them on, and they change the bytecode (table.create and table.clear become builtins, required functions are not inlined, @noinline exists).
// lms turns on the same set so it compiles and runs code the way Studio does.
// The list was read in Roblox Studio 0.750 with settings():GetFFlag(Name) for every Luau flag in the 0.750 sources. Update it with the Luau version.
//===----------------------------------------------------------------------===//

#pragma once

#include "Luau/Common.h"

#include <cstring>

namespace lms {
  /// The Luau release whose Studio flag values the list below was read for.
  inline constexpr const char *kStudioFlagsLuauTag = "0.750";

  inline constexpr const char *kStudioFlags[] = {
      "LuauBufferCage",
      "LuauCompileConstantModelIife",
      "LuauCompileConstantRecordFix",
      "LuauCompileRequireNoInline",
      "LuauCompileTableBuiltinsCreateClear",
      "LuauCompileTableFoldConditionLocals",
      "LuauCoroWrapFinalizeClear",
      "LuauExperimentalIfLocalSyntax",
      "LuauExperimentalWhileLocalSyntax",
      "LuauExportValueSyntax",
      "LuauGcHeapShrinkFix",
      "LuauInlinerNamecallSelfFromMove",
      "LuauIsYieldableSimplify",
      "LuauNoInline",
      "LuauOptimizeExportTable",
      "LuauOptimizeStringGsub",
      "LuauOptimizeStringSplit",
      "LuauRuntimeFeedback",
      "LuauSaltedInterningTable",
      "LuauSkipDebugLocked",
  };

  /// Turns on the Luau flags Roblox Studio turns on. Call before compiling anything.
  inline void applyStudioFlags() {
    for (Luau::FValue<bool> *Flag = Luau::FValue<bool>::list; Flag; Flag = Flag->next)
      for (const char *Name : kStudioFlags)
        if (std::strcmp(Flag->name, Name) == 0)
          Flag->value = true;
  }
} // namespace lms