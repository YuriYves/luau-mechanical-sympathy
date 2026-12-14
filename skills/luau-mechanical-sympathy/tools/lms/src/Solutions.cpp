//===--- Solutions.cpp - The skill's catalog of solutions -------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Solutions.h"

#include "Embedded.h"
#include "Json.h"
#include "Runtime.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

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
  namespace {
    constexpr const char *kUsage = R"(usage: lms solutions [command] [options]

    commands:
      list [WORDS...]   every solution, one line each (the default); WORDS filter by id, title, summary, tags
      get ID            the explanation and the source of one solution
      check             validate every solution and run its test and benchmark
      index             rewrite solutions/INDEX.md from the solutions' front matter

    options:
      --code            get: only the module source
      --doc             get: only the explanation
      --tag TAG         list: only solutions with this tag
      --json            machine-readable output
      --sync            read the latest catalog from the GitHub repository instead of this copy
      --repo URL        repository for --sync (default the skill's own)
      --dir PATH        solutions folder (default: found next to the lms executable)
    )";

    constexpr const char *kDefaultRepo = "https://github.com/YuriYves/luau-mechanical-sympathy.git";
    constexpr const char *kRepoSolutions = "skills/luau-mechanical-sympathy/solutions";
    const std::vector<std::string> kRequiredKeys = {"id", "title", "summary", "tags", "module", "test"};
    const std::vector<std::string> kRequiredSections = {"## When to use", "## When not to use", "## How it works",
                                                        "## Cost", "## Usage"};

    struct Arguments {
      std::string command = "list";
      std::vector<std::string> words;
      std::string tag;
      std::string repo = kDefaultRepo;
      fs::path dir;
      bool code = false;
      bool doc = false;
      bool json = false;
      bool sync = false;
    };

    struct Solution {
      fs::path dir;
      std::map<std::string, std::string> fields;
      std::vector<std::string> tags;
      std::vector<std::string> see;
      std::vector<std::string> dependencies;
      std::string body;
      std::vector<std::string> problems;

      std::string get(const std::string &Key) const {
        auto It = fields.find(Key);
        return It == fields.end() ? std::string() : It->second;
      }
      std::string id() const { return get("id").empty() ? dir.filename().string() : get("id"); }
    };

    //===----------------------------------------------------------------------===//
    // Files and text
    //===----------------------------------------------------------------------===//

    std::string readText(const fs::path &Path) {
      std::ifstream In(Path, std::ios::binary);
      if (!In)
        throw std::runtime_error("cannot read " + Path.string());
      std::stringstream Buf;
      Buf << In.rdbuf();
      std::string Text = Buf.str();
      Text.erase(std::remove(Text.begin(), Text.end(), '\r'), Text.end());
      return Text;
    }

    void writeText(const fs::path &Path, const std::string &Text) {
      std::ofstream Out(Path, std::ios::binary);
      if (!Out)
        throw std::runtime_error("cannot write " + Path.string());
      Out << Text;
    }

    std::string trim(const std::string &S) {
      size_t B = S.find_first_not_of(" \t");
      size_t E = S.find_last_not_of(" \t");
      return B == std::string::npos ? std::string() : S.substr(B, E - B + 1);
    }

    std::string unquote(const std::string &S) {
      if (S.size() >= 2 && (S.front() == '"' || S.front() == '\'') && S.back() == S.front())
        return S.substr(1, S.size() - 2);
      return S;
    }

    std::string lower(std::string S) {
      for (char &C : S)
        C = char(std::tolower(static_cast<unsigned char>(C)));
      return S;
    }

    /// "[a, b, c]" or "a, b, c" -> {a, b, c}.
    std::vector<std::string> parseList(std::string S) {
      S = trim(S);
      if (!S.empty() && S.front() == '[' && S.back() == ']')
        S = S.substr(1, S.size() - 2);
      std::vector<std::string> Out;
      std::stringstream In(S);
      for (std::string Item; std::getline(In, Item, ',');)
        if (!trim(Item).empty())
          Out.push_back(unquote(trim(Item)));
      return Out;
    }

    std::string join(const std::vector<std::string> &Items, const char *Sep) {
      std::string Out;
      for (size_t I = 0; I < Items.size(); ++I)
        Out += (I ? Sep : "") + Items[I];
      return Out;
    }

    //===----------------------------------------------------------------------===//
    // Loading
    //===----------------------------------------------------------------------===//

    Solution loadSolution(const fs::path &Dir) {
      Solution S;
      S.dir = Dir;
      fs::path Doc = Dir / "SOLUTION.md";
      if (!fs::is_regular_file(Doc)) {
        S.problems.push_back("no SOLUTION.md");
        return S;
      }
      std::string Text = readText(Doc);
      if (Text.rfind("---\n", 0) != 0) {
        S.problems.push_back("SOLUTION.md does not start with a --- front matter block");
        S.body = Text;
        return S;
      }
      size_t End = Text.find("\n---\n", 3);
      if (End == std::string::npos) {
        S.problems.push_back("front matter is not closed with ---");
        return S;
      }
      std::stringstream Front(Text.substr(4, End - 3));
      for (std::string Line; std::getline(Front, Line);) {
        if (trim(Line).empty() || trim(Line)[0] == '#')
          continue;
        size_t Colon = Line.find(':');
        if (Colon == std::string::npos) {
          S.problems.push_back("front matter line without a key: " + Line);
          continue;
        }
        std::string Key = trim(Line.substr(0, Colon));
        std::string Value = trim(Line.substr(Colon + 1));
        if (Key == "tags")
          S.tags = parseList(Value);
        else if (Key == "see")
          S.see = parseList(Value);
        else if (Key == "requires")
          S.dependencies = parseList(Value);
        S.fields[Key] = unquote(Value);
      }
      S.body = Text.substr(End + 5);
      while (!S.body.empty() && S.body.front() == '\n')
        S.body.erase(S.body.begin());
      return S;
    }

    std::vector<Solution> loadAll(const fs::path &Root) {
      if (!fs::is_directory(Root))
        throw std::runtime_error("no solutions folder at " + Root.string());
      std::vector<Solution> All;
      for (const fs::directory_entry &E : fs::directory_iterator(Root))
        if (E.is_directory() && E.path().filename().string()[0] != '.')
          All.push_back(loadSolution(E.path()));
      std::sort(All.begin(), All.end(), [](const Solution &A, const Solution &B) { return A.id() < B.id(); });
      return All;
    }

    const Solution *findSolution(const std::vector<Solution> &All, const std::string &Id) {
      for (const Solution &S : All)
        if (S.id() == Id)
          return &S;
      return nullptr;
    }

    //===----------------------------------------------------------------------===//
    // Locating the catalog
    //===----------------------------------------------------------------------===//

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

    /// The skill folder: the nearest ancestor of the executable (or of the working
    /// directory) that holds SKILL.md and a solutions folder.
    fs::path localSolutions() {
      for (fs::path Start : {executablePath().parent_path(), fs::current_path()})
        for (fs::path P = Start; !P.empty(); P = P.parent_path()) {
          if (fs::is_regular_file(P / "SKILL.md") && fs::is_directory(P / "solutions"))
            return P / "solutions";
          if (P == P.parent_path())
            break;
        }
      throw std::runtime_error("cannot find the skill's solutions folder; pass --dir PATH");
    }

    int shell(const std::string &Command) {
      std::fflush(stdout);
      return std::system(Command.c_str());
    }

    std::string quoted(const fs::path &P) { return "\"" + P.string() + "\""; }

    /// Brings a sparse clone of the repository's solutions folder up to date and returns that folder.
    fs::path syncSolutions(const std::string &Repo) {
      fs::path Cache = executablePath().parent_path() / "solutions-remote";
      if (fs::is_directory(Cache / ".git")) {
        if (shell("git -C " + quoted(Cache) + " remote set-url origin \"" + Repo + "\"") != 0 ||
            shell("git -C " + quoted(Cache) + " fetch --depth 1 --quiet origin HEAD") != 0 ||
            shell("git -C " + quoted(Cache) + " reset --hard --quiet FETCH_HEAD") != 0)
          throw std::runtime_error("git could not update " + Cache.string() + " (is git installed and online?)");
      } else {
        std::error_code Ec;
        fs::remove_all(Cache, Ec);
        std::string Url = "\"" + Repo + "\"";
        bool Cloned = shell("git clone --depth 1 --filter=blob:none --sparse --quiet " + Url + " " + quoted(Cache)) == 0 &&
                      shell("git -C " + quoted(Cache) + " sparse-checkout set " + kRepoSolutions) == 0;
        if (!Cloned) {
          fs::remove_all(Cache, Ec);
          if (shell("git clone --depth 1 --quiet " + Url + " " + quoted(Cache)) != 0)
            throw std::runtime_error("git could not clone " + Repo + " (is git installed and online?)");
        }
      }
      fs::path Remote = (Cache / kRepoSolutions).make_preferred();
      if (!fs::is_directory(Remote))
        throw std::runtime_error("the repository has no " + std::string(kRepoSolutions) + " folder yet");
      return Remote;
    }

    /// Text of every file of a solution, to tell whether two copies differ.
    std::string fingerprint(const Solution &S) {
      std::string Out;
      std::vector<fs::path> Files;
      for (const fs::directory_entry &E : fs::recursive_directory_iterator(S.dir))
        if (E.is_regular_file())
          Files.push_back(E.path());
      std::sort(Files.begin(), Files.end());
      for (const fs::path &F : Files)
        Out += fs::relative(F, S.dir).generic_string() + "\n" + readText(F) + "\n";
      return Out;
    }

    //===----------------------------------------------------------------------===//
    // Commands
    //===----------------------------------------------------------------------===//

    bool matches(const Solution &S, const Arguments &A) {
      if (!A.tag.empty() && std::find(S.tags.begin(), S.tags.end(), A.tag) == S.tags.end())
        return false;
      std::string Haystack = lower(S.id() + " " + S.get("title") + " " + S.get("summary") + " " + join(S.tags, " "));
      for (const std::string &W : A.words)
        if (Haystack.find(lower(W)) == std::string::npos)
          return false;
      return true;
    }

    json::Value toJson(const Solution &S) {
      json::Value V = json::Value::makeObject();
      V.set("id", json::Value::makeString(S.id()));
      V.set("title", json::Value::makeString(S.get("title")));
      V.set("summary", json::Value::makeString(S.get("summary")));
      json::Value &Tags = V.set("tags", json::Value::makeArray());
      for (const std::string &T : S.tags)
        Tags.push(json::Value::makeString(T));
      json::Value &See = V.set("see", json::Value::makeArray());
      for (const std::string &T : S.see)
        See.push(json::Value::makeString(T));
      json::Value &Requires = V.set("requires", json::Value::makeArray());
      for (const std::string &T : S.dependencies)
        Requires.push(json::Value::makeString(T));
      V.set("module", json::Value::makeString((S.dir / S.get("module")).string()));
      return V;
    }

    int runList(const Arguments &A, const fs::path &Root, const std::vector<Solution> *Local) {
      std::vector<Solution> All = loadAll(Root);
      std::map<std::string, std::string> Status;
      std::vector<std::string> OnlyLocal;
      if (Local) {
        for (const Solution &S : All) {
          const Solution *Mine = findSolution(*Local, S.id());
          Status[S.id()] = !Mine ? "new" : fingerprint(*Mine) != fingerprint(S) ? "changed" : "";
        }
        for (const Solution &S : *Local)
          if (!findSolution(All, S.id()))
            OnlyLocal.push_back(S.id());
      }

      std::vector<const Solution *> Shown;
      for (const Solution &S : All)
        if (matches(S, A))
          Shown.push_back(&S);

      if (A.json) {
        json::Value Out = json::Value::makeObject();
        Out.set("folder", json::Value::makeString(Root.string()));
        json::Value &List = Out.set("solutions", json::Value::makeArray());
        for (const Solution *S : Shown) {
          json::Value V = toJson(*S);
          if (Local)
            V.set("status", json::Value::makeString(Status[S->id()].empty() ? "same" : Status[S->id()]));
          List.push(std::move(V));
        }
        if (Local) {
          json::Value &Only = Out.set("only_in_this_copy", json::Value::makeArray());
          for (const std::string &Id : OnlyLocal)
            Only.push(json::Value::makeString(Id));
        }
        std::printf("%s\n", json::dump(Out, 1).c_str());
        return 0;
      }

      size_t Width = 4;
      for (const Solution *S : Shown)
        Width = std::max(Width, S->id().size());
      std::printf("%zu solution(s)%s in %s\n\n", Shown.size(), Local ? " from the repository" : "",
                  Root.string().c_str());
      for (const Solution *S : Shown) {
        std::string Mark = Local && !Status[S->id()].empty() ? " [" + Status[S->id()] + "]" : "";
        std::printf("  %-*s  %s%s\n", int(Width), S->id().c_str(), S->get("summary").c_str(), Mark.c_str());
        std::printf("  %-*s  tags: %s\n", int(Width), "", join(S->tags, ", ").c_str());
      }
      if (!OnlyLocal.empty())
        std::printf("\nonly in this copy: %s\n", join(OnlyLocal, ", ").c_str());
      if (Local && std::any_of(Status.begin(), Status.end(), [](const auto &P) { return !P.second.empty(); }))
        std::printf("\n[new]: only in the repository. [changed]: the repository's version differs from this copy.\n");
      std::printf("\nlms solutions get ID [--code | --doc]%s\n", Local ? " --sync" : "");
      return 0;
    }

    int runGet(const Arguments &A, const fs::path &Root) {
      if (A.words.size() != 1)
        throw std::runtime_error("get needs one solution id (see lms solutions list)");
      std::vector<Solution> All = loadAll(Root);
      const Solution *S = findSolution(All, A.words[0]);
      if (!S) {
        std::string Near;
        for (const Solution &O : All)
          if (O.id().find(A.words[0]) != std::string::npos || A.words[0].find(O.id()) != std::string::npos)
            Near += " " + O.id();
        throw std::runtime_error("no solution '" + A.words[0] + "'" + (Near.empty() ? "" : "; did you mean:" + Near));
      }
      fs::path Module = S->dir / S->get("module");
      std::string Code = readText(Module);

      if (A.json) {
        json::Value V = toJson(*S);
        if (!A.code)
          V.set("doc", json::Value::makeString(S->body));
        if (!A.doc)
          V.set("code", json::Value::makeString(Code));
        std::printf("%s\n", json::dump(V, 1).c_str());
        return 0;
      }
      if (A.code) {
        std::fputs(Code.c_str(), stdout);
        return 0;
      }
      std::fputs(S->body.c_str(), stdout);
      if (!S->dependencies.empty())
        std::printf("\nRequires the solutions %s, as sibling modules (lms solutions get ID --code for each).\n",
                    join(S->dependencies, ", ").c_str());
      if (A.doc)
        return 0;
      std::printf("\n## Source: %s\n\n%s\n\n```luau\n%s```\n", S->get("module").c_str(), Module.string().c_str(),
                  Code.c_str());
      return 0;
    }

    std::string indexText(const std::vector<Solution> &All) {
      std::string Out = "# Solutions\n\n"
                        "Generated by `lms solutions index` from each solution's front matter. Do not edit by hand.\n\n"
                        "| Solution | What it does | Tags |\n| :-- | :-- | :-- |\n";
      for (const Solution &S : All)
        Out += "| [" + S.id() + "](" + S.dir.filename().generic_string() + "/SOLUTION.md) | " + S.get("summary") +
              " | " + join(S.tags, ", ") + " |\n";
      return Out;
    }

    /// Problems with one solution, without running anything.
    std::vector<std::string> validate(const Solution &S, const std::set<std::string> &References,
                                      const std::vector<Solution> &All) {
      std::vector<std::string> P = S.problems;
      if (!P.empty())
        return P;
      for (const std::string &K : kRequiredKeys)
        if (S.get(K).empty())
          P.push_back("front matter has no '" + K + "'");
      if (S.get("id") != S.dir.filename().string())
        P.push_back("id '" + S.get("id") + "' differs from its folder name");
      for (const char *Key : {"module", "test", "bench"})
        if (!S.get(Key).empty() && !fs::is_regular_file(S.dir / S.get(Key)))
          P.push_back(std::string(Key) + " file " + S.get(Key) + " is missing");
      for (const std::string &Section : kRequiredSections)
        if (S.body.find("\n" + Section + "\n") == std::string::npos && S.body.rfind(Section + "\n", 0) != 0)
          P.push_back("SOLUTION.md has no '" + Section + "' section");
      if (S.body.rfind("# ", 0) != 0)
        P.push_back("SOLUTION.md body does not start with a '# ' title");
      for (const std::string &Ref : S.see)
        if (!References.count(Ref))
          P.push_back("see: no reference named " + Ref);
      for (const std::string &Id : S.dependencies)
        if (!findSolution(All, Id))
          P.push_back("requires: no solution named " + Id);
      // Relative links in the explanation must point at files that exist.
      for (size_t At = S.body.find("]("); At != std::string::npos; At = S.body.find("](", At + 2)) {
        size_t End = S.body.find(')', At + 2);
        if (End == std::string::npos)
          break;
        std::string Target = S.body.substr(At + 2, End - At - 2);
        Target = Target.substr(0, Target.find('#'));
        if (Target.empty() || Target.find("://") != std::string::npos)
          continue;
        if (!fs::exists(S.dir / fs::path(Target)))
          P.push_back("SOLUTION.md links to a missing file: " + Target);
      }
      return P;
    }

    /// Runs a Luau file (the test or the bench) with the Roblox mock; returns an error or "".
    std::string runLuau(const fs::path &File) {
      try {
        RuntimeOptions Options;
        Runtime R(Options, embeddedMock());
        R.load(readText(File), File.string());
        R.execute();
        return "";
      } catch (const std::exception &E) {
        return E.what();
      }
    }

    int runCheck(const Arguments &A, const fs::path &Root) {
      std::vector<Solution> All = loadAll(Root);
      std::set<std::string> References;
      fs::path RefDir = Root.parent_path() / "references";
      if (fs::is_directory(RefDir))
        for (const fs::directory_entry &E : fs::directory_iterator(RefDir))
          References.insert(E.path().filename().string());

      int Failed = 0;
      std::set<std::string> Seen;
      json::Value Results = json::Value::makeArray();
      for (const Solution &S : All) {
        std::vector<std::string> P = validate(S, References, All);
        if (!Seen.insert(S.id()).second)
          P.push_back("duplicate id");
        double Ms = 0;
        if (P.empty()) {
          auto Start = std::chrono::steady_clock::now();
          for (const char *Key : {"test", "bench"}) {
            if (S.get(Key).empty())
              continue;
            std::string Error = runLuau(S.dir / S.get(Key));
            if (!Error.empty())
              P.push_back(S.get(Key) + ": " + Error);
          }
          Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Start).count();
        }
        Failed += !P.empty();
        if (A.json) {
          json::Value V = json::Value::makeObject();
          V.set("id", json::Value::makeString(S.id()));
          V.set("ok", json::Value::makeBool(P.empty()));
          json::Value &Problems = V.set("problems", json::Value::makeArray());
          for (const std::string &Text : P)
            Problems.push(json::Value::makeString(Text));
          Results.push(std::move(V));
        } else if (P.empty()) {
          std::printf("ok    %-24s %.0f ms\n", S.id().c_str(), Ms);
        } else {
          for (size_t I = 0; I < P.size(); ++I)
            std::printf("%-5s %-24s %s\n", I ? "" : "FAIL", I ? "" : S.id().c_str(), P[I].c_str());
        }
      }

      fs::path Index = Root / "INDEX.md";
      bool IndexOk = fs::is_regular_file(Index) && readText(Index) == indexText(All);
      if (A.json) {
        json::Value Out = json::Value::makeObject();
        Out.set("solutions", std::move(Results));
        Out.set("index_up_to_date", json::Value::makeBool(IndexOk));
        std::printf("%s\n", json::dump(Out, 1).c_str());
      } else {
        std::printf("\n%zu solution(s), %d failed; INDEX.md %s\n", All.size(), Failed,
                    IndexOk ? "is up to date" : "is out of date (run lms solutions index)");
      }
      return Failed || !IndexOk ? 1 : 0;
    }

    int runIndex(const fs::path &Root) {
      std::vector<Solution> All = loadAll(Root);
      writeText(Root / "INDEX.md", indexText(All));
      std::printf("wrote %s (%zu solutions)\n", (Root / "INDEX.md").string().c_str(), All.size());
      return 0;
    }

    Arguments parse(int Argc, char **Argv) {
      Arguments A;
      int I = 2;
      if (I < Argc && Argv[I][0] != '-')
        A.command = Argv[I++];
      for (; I < Argc; ++I) {
        std::string S = Argv[I];
        auto Value = [&]() -> std::string {
          if (I + 1 >= Argc)
            throw std::runtime_error("missing value for " + S);
          return Argv[++I];
        };
        if (S == "--code")
          A.code = true;
        else if (S == "--doc")
          A.doc = true;
        else if (S == "--json")
          A.json = true;
        else if (S == "--sync")
          A.sync = true;
        else if (S == "--tag")
          A.tag = Value();
        else if (S == "--repo")
          A.repo = Value();
        else if (S == "--dir")
          A.dir = Value();
        else if (!S.empty() && S[0] == '-')
          throw std::runtime_error("unknown option " + S);
        else
          A.words.push_back(S);
      }
      if (A.code && A.doc)
        throw std::runtime_error("--code and --doc exclude each other; leave both out for the whole solution");
      return A;
    }
  } // namespace

  int runSolutions(int Argc, char **Argv) {
    Arguments A = parse(Argc, Argv);
    if (A.command == "help" || A.command == "--help") {
      std::fputs(kUsage, stdout);
      return 0;
    }
    fs::path Local = A.dir.empty() ? fs::path() : A.dir;
    auto LocalRoot = [&]() { return Local.empty() ? (Local = localSolutions()) : Local; };

    if (A.command == "check")
      return runCheck(A, A.sync ? syncSolutions(A.repo) : LocalRoot());
    if (A.command == "index") {
      if (A.sync)
        throw std::runtime_error("index writes the local folder; it takes no --sync");
      return runIndex(LocalRoot());
    }
    if (A.command == "get")
      return runGet(A, A.sync ? syncSolutions(A.repo) : LocalRoot());
    if (A.command == "list") {
      if (!A.sync)
        return runList(A, LocalRoot(), nullptr);
      fs::path Remote = syncSolutions(A.repo);
      std::vector<Solution> Mine;
      try {
        Mine = loadAll(LocalRoot());
      } catch (const std::exception &) {
      }
      return runList(A, Remote, &Mine);
    }
    throw std::runtime_error("unknown solutions command " + A.command + " (list, get, check, index)");
  }
} // namespace lms