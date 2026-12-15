//===--- Remote.h - The skill's folder and its GitHub repository -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Finds the skill folder lms was built in, and keeps sparse clones of the repository's folders next to the executable.
// Shared by `lms solutions --sync` and `lms update`. Downloads go through git, which checks every file against its hash.
//===----------------------------------------------------------------------===//

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace lms {
  inline constexpr const char *kDefaultRepo = "https://github.com/YuriYves/luau-mechanical-sympathy.git";
  /// The skill's folder inside the repository.
  inline constexpr const char *kRepoSkill = "skills/luau-mechanical-sympathy";

  /// The running executable.
  std::filesystem::path executablePath();

  /// The skill folder: the nearest ancestor of the executable (or of the working directory) that holds SKILL.md and a solutions folder.
  std::filesystem::path skillRoot();

  /// Runs a shell command after flushing stdout; returns its exit code.
  int shell(const std::string &Command);

  /// A command line from a program and its arguments, quoted for the platform's shell.
  std::string commandLine(const std::vector<std::string> &Parts);

  /// Quotes \p P for the shell.
  std::string quoted(const std::filesystem::path &P);

  /// Brings a sparse, shallow clone of \p Folder of \p Repo up to date in build/\p CacheName and returns the clone's root.
  std::filesystem::path syncRepoFolder(const std::string &Repo, const std::string &Folder, const std::string &CacheName);
} // namespace lms
