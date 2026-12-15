//===--- Update.cpp - Bringing this copy of the skill up to date -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Update.h"

#include "Json.h"
#include "Remote.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
namespace lms {
  namespace {
    constexpr const char *kUsage = R"(usage: lms update [options]

    Replaces this copy of the skill with the latest one on GitHub and rebuilds lms. The model, the Roblox Studio
    flags, the Luau version, the references and the solutions move together, as the repository tested them.
    Files the repository ignores (lms's build, the Luau checkout) are kept.

    options:
      --check      only show what would change
      --no-build   update the files but leave the rebuild to you (tools/lms/build.sh)
      --repo URL   repository to update from (default the skill's own)
    )";

    constexpr size_t kListed = 25;

    struct Arguments {
      bool check = false;
      bool build = true;
      std::string repo = kDefaultRepo;
    };

    /// What a copy of the skill was built and calibrated with, read from its files.
    struct Versions {
      std::string lms;
      std::string luau;
      std::string model;
      std::string flags;
    };

    struct Changes {
      std::vector<std::string> changed;
      std::vector<std::string> added;
      std::vector<std::string> removed;

      size_t size() const { return changed.size() + added.size() + removed.size(); }
    };

    //===----------------------------------------------------------------------===//
    // Reading a copy of the skill
    //===----------------------------------------------------------------------===//

    std::string readText(const fs::path &Path) {
      std::ifstream In(Path, std::ios::binary);
      std::stringstream Buf;
      Buf << In.rdbuf();
      return Buf.str();
    }

    /// Text without carriage returns: a checkout on Windows may differ from GitHub only in line endings.
    std::string normalized(const fs::path &Path) {
      std::string Text = readText(Path);
      Text.erase(std::remove(Text.begin(), Text.end(), '\r'), Text.end());
      return Text;
    }

    std::string firstMatch(const fs::path &File, const char *Pattern) {
      std::smatch M;
      std::string Text = readText(File);
      return std::regex_search(Text, M, std::regex(Pattern)) ? M[1].str() : "?";
    }

    std::string member(const json::Value *Object, const char *Key) {
      const json::Value *V = Object ? Object->find(Key) : nullptr;
      return V && V->kind == json::Value::Kind::String ? V->string : "?";
    }

    Versions readVersions(const fs::path &Skill) {
      fs::path Lms = Skill / "tools" / "lms";
      Versions V;
      V.lms = firstMatch(Lms / "CMakeLists.txt", R"(project\(lms VERSION ([0-9.]+))");
      V.luau = firstMatch(Lms / "build.sh", R"(LUAU_TAG="([^"]+)\")");
      try {
        json::Value Model = json::parse(readText(Lms / "data" / "model.json"));
        const json::Value *Meta = Model.find("meta");
        V.model = "Luau " + member(Meta, "luau_tag") + ", " + member(Meta, "status") + " " + member(Meta, "calibrated");
      } catch (const std::exception &) {
        V.model = "?";
      }
      try {
        const json::Value *Meta = json::parse(readText(Lms / "data" / "flags.json")).find("meta");
        V.flags = "Studio " + member(Meta, "studio_version") + ", read " + member(Meta, "studio_read");
      } catch (const std::exception &) {
        V.flags = "?";
      }
      return V;
    }

    /// Whether the repository ignores \p Path (relative to its root): build output, the Luau checkout, caches.
    bool ignored(const fs::path &Clone, const std::string &Path) {
    #if defined(_WIN32)
      const char *Quiet = " >nul 2>&1";
    #else
      const char *Quiet = " >/dev/null 2>&1";
    #endif
      return shell("git -C " + quoted(Clone) + " check-ignore --no-index -q \"" + Path + "\"" + Quiet) == 0;
    }

    /// Files to copy from \p Remote, and files of \p Local the repository no longer has and does not ignore.
    Changes compare(const fs::path &Clone, const fs::path &Remote, const fs::path &Local) {
      Changes C;
      for (const fs::directory_entry &E : fs::recursive_directory_iterator(Remote)) {
        if (!E.is_regular_file())
          continue;
        std::string Rel = fs::relative(E.path(), Remote).generic_string();
        fs::path Mine = Local / Rel;
        if (!fs::is_regular_file(Mine))
          C.added.push_back(Rel);
        else if (normalized(Mine) != normalized(E.path()))
          C.changed.push_back(Rel);
      }
      fs::recursive_directory_iterator It(Local), End;
      for (; It != End; ++It) {
        std::string Rel = fs::relative(It->path(), Local).generic_string();
        if (fs::exists(Remote / Rel))
          continue;
        bool Directory = It->is_directory();
        if (ignored(Clone, std::string(kRepoSkill) + "/" + Rel + (Directory ? "/" : ""))) {
          if (Directory)
            It.disable_recursion_pending();
          continue;
        }
        if (!Directory)
          C.removed.push_back(Rel);
      }
      for (std::vector<std::string> *List : {&C.changed, &C.added, &C.removed})
        std::sort(List->begin(), List->end());
      return C;
    }

    //===----------------------------------------------------------------------===//
    // Report
    //===----------------------------------------------------------------------===//

    void printVersions(const Versions &Mine, const Versions &Theirs) {
      auto Row = [](const char *Name, const std::string &A, const std::string &B) {
        std::printf("  %-7s %-42s %s%s\n", Name, A.c_str(), B.c_str(), A == B ? "" : "   (changes)");
      };
      std::printf("  %-7s %-42s %s\n", "", "this copy", "GitHub");
      Row("lms", Mine.lms, Theirs.lms);
      Row("Luau", Mine.luau, Theirs.luau);
      Row("model", Mine.model, Theirs.model);
      Row("flags", Mine.flags, Theirs.flags);
    }

    void printChanges(const Changes &C) {
      std::printf("\n%zu file(s) differ: %zu changed, %zu new, %zu removed\n", C.size(), C.changed.size(),
                  C.added.size(), C.removed.size());
      size_t Shown = 0;
      for (auto [Label, List] : {std::pair{"changed", &C.changed}, {"new", &C.added}, {"removed", &C.removed}})
        for (const std::string &F : *List)
          if (Shown++ < kListed)
            std::printf("  %-8s %s\n", Label, F.c_str());
      if (Shown > kListed)
        std::printf("  ... and %zu more\n", Shown - kListed);
    }

    //===----------------------------------------------------------------------===//
    // Applying
    //===----------------------------------------------------------------------===//

    void apply(const Changes &C, const fs::path &Remote, const fs::path &Local) {
      for (const std::vector<std::string> *List : {&C.changed, &C.added})
        for (const std::string &Rel : *List) {
          fs::create_directories((Local / Rel).parent_path());
          fs::copy_file(Remote / Rel, Local / Rel, fs::copy_options::overwrite_existing);
        }
      for (const std::string &Rel : C.removed) {
        fs::remove(Local / Rel);
        std::error_code Ec;
        for (fs::path Dir = (Local / Rel).parent_path(); Dir != Local && fs::is_empty(Dir, Ec); Dir = Dir.parent_path())
          fs::remove(Dir, Ec);
      }
    }

    /// The bash that runs build.sh. On Windows a bare `bash` may be WSL's, which cannot run it.
    std::string bashPath() {
      if (const char *Env = std::getenv("LMS_BASH"))
        return Env;
    #if defined(_WIN32)
      for (const char *Candidate : {"C:/Program Files/Git/bin/bash.exe", "C:/msys64/usr/bin/bash.exe"})
        if (fs::is_regular_file(Candidate))
          return Candidate;
    #endif
      return "bash";
    }

    /// Runs build.sh. The running executable is moved aside first: Windows cannot overwrite it, and the link then
    /// always produces a fresh one. It comes back if the build fails.
    void rebuild(const fs::path &Local, bool NewLuau) {
      fs::path Exe = executablePath();
      fs::path Old = Exe;
      Old.replace_filename("lms.old" + Exe.extension().string());
      std::error_code Ec;
      fs::remove(Old, Ec);
      fs::rename(Exe, Old, Ec);
      std::printf("\nrebuilding lms%s\n", NewLuau ? " (a new Luau version compiles from scratch: a few minutes)" : "");
      fs::path Script = Local / "tools" / "lms" / "build.sh";
      int Rc = shell(commandLine({bashPath(), Script.generic_string()}));
      if (Rc != 0 || !fs::is_regular_file(Exe)) {
        if (!fs::is_regular_file(Exe))
          fs::rename(Old, Exe, Ec);
        throw std::runtime_error("the files are updated but the build failed; fix the error above and run "
                                 "tools/lms/build.sh (set LMS_BASH if the wrong bash ran it)");
      }
      std::printf("\n");
      shell(commandLine({Exe.string(), "--version"}));
    }

    Arguments parseArguments(int Argc, char **Argv) {
      Arguments A;
      for (int I = 2; I < Argc; ++I) {
        std::string S = Argv[I];
        if (S == "--check")
          A.check = true;
        else if (S == "--no-build")
          A.build = false;
        else if (S == "--repo" && I + 1 < Argc)
          A.repo = Argv[++I];
        else if (S == "help" || S == "--help" || S == "-h") {
          std::fputs(kUsage, stdout);
          std::exit(0);
        } else
          throw std::runtime_error("unknown update option " + S + " (lms update help)");
      }
      return A;
    }
  } // namespace

  int runUpdate(int Argc, char **Argv) {
    Arguments A = parseArguments(Argc, Argv);
    fs::path Local = skillRoot();
  #if defined(_WIN32)
    const char *Quiet = " >nul 2>&1";
  #else
    const char *Quiet = " >/dev/null 2>&1";
  #endif
    bool GitCheckout = shell("git -C " + quoted(Local) + " rev-parse --is-inside-work-tree" + Quiet) == 0;

    std::printf("reading %s\n", A.repo.c_str());
    fs::path Clone = syncRepoFolder(A.repo, kRepoSkill, "update-remote");
    fs::path Remote = (Clone / kRepoSkill).make_preferred();
    Versions Mine = readVersions(Local), Theirs = readVersions(Remote);
    Changes C = compare(Clone, Remote, Local);

    std::printf("\n");
    printVersions(Mine, Theirs);
    if (C.size() == 0) {
      std::printf("\nthis copy is up to date\n");
      return 0;
    }
    printChanges(C);
    if (A.check)
      return 0;
    std::fflush(stdout);
    if (GitCheckout)
      throw std::runtime_error("this skill is a git checkout: update it with git pull, then run tools/lms/build.sh");

    apply(C, Remote, Local);
    std::printf("\nupdated %s\n", Local.string().c_str());
    if (A.build)
      rebuild(Local, Mine.luau != Theirs.luau);
    else
      std::printf("rebuild lms with tools/lms/build.sh\n");
    return 0;
  }
} // namespace lms
