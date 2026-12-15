//===--- Update.h - Bringing this copy of the skill up to date --*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// `lms update` replaces this copy of the skill with the one on GitHub and rebuilds lms. The model, the Studio flags, the Luau
// version lms is built with, the references and the solutions only make sense together, and the repository tests them
// together, so they move as one: there is no separate download of the model.
//===----------------------------------------------------------------------===//

#pragma once

namespace lms {
  /// Runs `lms update ...`; Argv[1] is "update" or "--update".
  int runUpdate(int Argc, char **Argv);
} // namespace lms
