//===--- Remote.cpp - The skill's folder and its GitHub repository -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Remote.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;
namespace lms {
  fs::path executablePath() {
  #if defined(_WIN32)
    wchar_t Buffer[4096];
    DWORD N = GetModuleFileNameW(nullptr, Buffer, DWORD(std::size(Buffer)));
    return N ? fs::path(std::wstring(Buffer, N)) : fs::path();
  #elif defined(__APPLE__)
    char Buffer[4096];
    uint32_t Size = sizeof(Buffer);
    return _NSGetExecutablePath(Buffer, &Size) == 0 ? fs::path(Buffer) : fs::path();
  #else
    std::error_code Ec;
    return fs::read_symlink("/proc/self/exe", Ec);
  #endif
  }

  fs::path skillRoot() {
    for (fs::path Start : {executablePath().parent_path(), fs::current_path()})
      for (fs::path P = Start; !P.empty(); P = P.parent_path()) {
        if (fs::is_regular_file(P / "SKILL.md") && fs::is_directory(P / "solutions"))
          return P;
        if (P == P.parent_path())
          break;
      }
    throw std::runtime_error("cannot find the skill folder (the one with SKILL.md) above the lms executable");
  }

  int shell(const std::string &Command) {
    std::fflush(stdout);
  #if defined(_WIN32)
    // cmd /c drops the first and last quote of a line that starts with one: wrap it so the inner quotes survive.
    return std::system(("\"" + Command + "\"").c_str());
  #else
    return std::system(Command.c_str());
  #endif
  }

  std::string quoted(const fs::path &P) { return "\"" + P.string() + "\""; }

  std::string commandLine(const std::vector<std::string> &Parts) {
    std::string Out;
    for (const std::string &P : Parts)
      Out += (Out.empty() ? "" : " ") + ("\"" + P + "\"");
    return Out;
  }

  fs::path syncRepoFolder(const std::string &Repo, const std::string &Folder, const std::string &CacheName) {
    fs::path Cache = executablePath().parent_path() / CacheName;
    std::string Git = "git -c core.autocrlf=false -C " + quoted(Cache);
    if (fs::is_directory(Cache / ".git")) {
      if (shell(Git + " remote set-url origin \"" + Repo + "\"") != 0 ||
          shell(Git + " sparse-checkout set " + Folder) != 0 ||
          shell(Git + " fetch --depth 1 --quiet origin HEAD") != 0 ||
          shell(Git + " reset --hard --quiet FETCH_HEAD") != 0)
        throw std::runtime_error("git could not update " + Cache.string() + " (is git installed and online?)");
    } else {
      std::error_code Ec;
      fs::remove_all(Cache, Ec);
      std::string Clone = "git -c core.autocrlf=false clone --depth 1 --quiet \"" + Repo + "\" " + quoted(Cache);
      bool Cloned = shell(Clone + " --filter=blob:none --sparse") == 0 && shell(Git + " sparse-checkout set " + Folder) == 0;
      if (!Cloned) {
        fs::remove_all(Cache, Ec);
        if (shell(Clone) != 0)
          throw std::runtime_error("git could not clone " + Repo + " (is git installed and online?)");
      }
      shell(Git + " config core.autocrlf false");
    }
    if (!fs::is_directory(Cache / Folder))
      throw std::runtime_error("the repository has no " + Folder + " folder yet");
    return Cache;
  }
} // namespace lms
