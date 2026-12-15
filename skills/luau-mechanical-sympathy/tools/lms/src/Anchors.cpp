//===--- Anchors.cpp - Rescaling the model from a few real benchmarks -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Anchors.h"

#include "Embedded.h"
#include "Json.h"
#include "Model.h"
#include "Provenance.h"
#include "Remote.h"
#include "Runtime.h"
#include "Score.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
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
#include <sys/sysctl.h>
#endif

namespace fs = std::filesystem;
namespace lms {
  namespace {
    constexpr const char *kUsage = R"(usage: lms anchors [command] [options]
       lms build [--trials N] [--remove]

    anchors commands:
      list              the anchors, with what the model predicts and their reference times (the default)
      time              time the anchors here, natively
      studio            the script that times them in Roblox Studio (paste it in the command bar of a blank place)
      fit FILE          category factors from the lines that script printed, against the model's predictions

    lms build times the anchors here, compares them with the calibration machine and saves a local profile that
    lms applies to every prediction from then on (--reference ignores it, --remove deletes it).

    options:
      --anchors FILE    another anchors file
      --trials N        native timing: best of N runs per size (default 30), in each of 3 passes
      --json            machine-readable output
    )";

    //===----------------------------------------------------------------------===//
    // Groups of categories
    //===----------------------------------------------------------------------===//

    enum Group { Vm, Index, Calls, Alloc, kGroupCount };
    constexpr const char *kGroupNames[kGroupCount] = {"vm", "index", "calls", "alloc"};
    using PerGroup = std::array<double, kGroupCount>;

    /// The group a category's charges belong to; -1 for the Roblox API, which follows the common factor.
    int groupOf(Category C) {
      switch (C) {
      case Category::Index:
        return Index;
      case Category::Calls:
        return Calls;
      case Category::Alloc:
        return Alloc;
      case Category::RobloxApi:
        return -1;
      default:
        return Vm;
      }
    }

    //===----------------------------------------------------------------------===//
    // The kit
    //===----------------------------------------------------------------------===//

    struct Anchor {
      std::string name;
      std::string source;
      double studioNs = 0.0;
      double nativeNs = 0.0;
    };

    struct Kit {
      int k1 = 100;
      int k2 = 500;
      int trials = 9;
      int nativeTrials = 30;
      std::string luauTag;
      std::string nativeMachine;
      std::vector<Anchor> anchors;
    };

    std::string readText(const fs::path &Path) {
      std::ifstream In(Path, std::ios::binary);
      if (!In)
        throw std::runtime_error("cannot read " + Path.string());
      std::stringstream Buf;
      Buf << In.rdbuf();
      return Buf.str();
    }

    std::string stringOr(const json::Value &V, const char *Key) {
      const json::Value *M = V.find(Key);
      return M && M->kind == json::Value::Kind::String ? M->string : "";
    }

    Kit loadKit(const std::string &Path) {
      json::Value Doc = json::parse(Path.empty() ? std::string(embeddedAnchors()) : readText(Path));
      Kit K;
      K.k1 = int(Doc.numberOr("k1", 100));
      K.k2 = int(Doc.numberOr("k2", 500));
      K.trials = int(Doc.numberOr("trials", 9));
      K.nativeTrials = int(Doc.numberOr("native_trials", 30));
      if (const json::Value *Meta = Doc.find("meta")) {
        K.luauTag = stringOr(*Meta, "luau_tag");
        K.nativeMachine = stringOr(*Meta, "native_machine");
      }
      if (const json::Value *List = Doc.find("anchors"))
        for (const json::Value &A : List->array)
          K.anchors.push_back(Anchor{stringOr(A, "name"), stringOr(A, "source"), A.numberOr("studio_ns", 0.0),
                                     A.numberOr("native_ns", 0.0)});
      if (K.anchors.empty())
        throw std::runtime_error("the anchors file lists no anchors");
      return K;
    }

    //===----------------------------------------------------------------------===//
    // Predicting and timing
    //===----------------------------------------------------------------------===//

    struct Prediction {
      double ns = 0.0;
      PerGroup shares{};
    };

    /// What the model predicts for one outer iteration of an anchor: the difference of two traced runs, so the
    /// setup cancels out, as it does in the timings.
    Prediction predict(const Model &M, const Anchor &A) {
      constexpr int K1 = 10, K2 = 40;
      auto At = [&](int K) {
        Runtime R(RuntimeOptions{}, embeddedMock());
        R.load("local bench = (function()\n" + A.source + "\nend)()\nbench(" + std::to_string(K) + ")\n", A.name);
        TraceMap Traced = R.run();
        return score(M, R.functions(), Traced, ScoreOptions{});
      };
      Score Low = At(K1), High = At(K2);
      Prediction P;
      P.ns = (High.ns - Low.ns) / (K2 - K1);
      double Grouped = 0.0;
      for (size_t C = 0; C < kCategoryCount; ++C)
        if (int G = groupOf(Category(C)); G >= 0) {
          double Ns = std::max(0.0, High.categories[C] - Low.categories[C]);
          P.shares[G] += Ns;
          Grouped += Ns;
        }
      for (double &S : P.shares)
        S = Grouped > 0 ? S / Grouped : 0.25;
      return P;
    }

    /// Native ns per outer iteration: the best of \p Trials runs at two sizes, differenced like the Studio script.
    double timeNative(const Kit &K, const Anchor &A, int Trials) {
      Runtime R(RuntimeOptions{}, embeddedMock());
      R.load(A.source, A.name);
      R.benchmark(50, 1);
      double Low = R.benchmark(K.k1, Trials), High = R.benchmark(K.k2, Trials);
      return std::max(0.0, (High - Low) / (K.k2 - K.k1) * 1e9);
    }

    //===----------------------------------------------------------------------===//
    // Fitting
    //===----------------------------------------------------------------------===//

    struct Fit {
      double common = 1.0;
      PerGroup factors{};
      double lambda = 0.0;
      /// Median error of each anchor predicted from the others.
      double looError = 0.0;
      std::vector<double> fitted;
    };

    double median(std::vector<double> V) {
      std::sort(V.begin(), V.end());
      size_t N = V.size();
      return N == 0 ? 0.0 : N % 2 ? V[N / 2] : 0.5 * (V[N / 2 - 1] + V[N / 2]);
    }

    /// Solves (WᵀW + Lambda·n·I) f = Wᵀr + Lambda·n·Common, skipping anchor \p Skip.
    PerGroup ridge(const std::vector<PerGroup> &W, const std::vector<double> &R, double Common, double Lambda,
                   size_t Skip) {
      double A[kGroupCount][kGroupCount + 1] = {};
      double N = double(W.size() - (Skip < W.size() ? 1 : 0));
      for (size_t I = 0; I < W.size(); ++I) {
        if (I == Skip)
          continue;
        for (int G = 0; G < kGroupCount; ++G) {
          for (int H = 0; H < kGroupCount; ++H)
            A[G][H] += W[I][G] * W[I][H];
          A[G][kGroupCount] += W[I][G] * R[I];
        }
      }
      for (int G = 0; G < kGroupCount; ++G) {
        A[G][G] += Lambda * N;
        A[G][kGroupCount] += Lambda * N * Common;
      }
      for (int C = 0; C < kGroupCount; ++C) {
        int Pivot = C;
        for (int Row = C + 1; Row < kGroupCount; ++Row)
          if (std::fabs(A[Row][C]) > std::fabs(A[Pivot][C]))
            Pivot = Row;
        std::swap(A[C], A[Pivot]);
        for (int Row = 0; Row < kGroupCount; ++Row)
          if (Row != C && A[C][C] != 0.0) {
            double F = A[Row][C] / A[C][C];
            for (int Col = C; Col <= kGroupCount; ++Col)
              A[Row][Col] -= F * A[C][Col];
          }
      }
      PerGroup Out;
      for (int G = 0; G < kGroupCount; ++G)
        Out[G] = std::clamp(A[G][G] != 0.0 ? A[G][kGroupCount] / A[G][G] : Common, 0.2, 5.0);
      return Out;
    }

    double mix(const PerGroup &F, const PerGroup &W) {
      double Sum = 0.0;
      for (int G = 0; G < kGroupCount; ++G)
        Sum += F[G] * W[G];
      return Sum;
    }

    /// Ratios R (measured / reference) explained by group shares W. The strength of the pull toward the common factor
    /// is the one that best predicts each anchor from the others.
    Fit fit(const std::vector<PerGroup> &W, const std::vector<double> &R) {
      Fit F;
      std::vector<double> Logs;
      for (double X : R)
        Logs.push_back(std::log(X));
      F.common = std::exp(median(Logs));
      double BestError = 1e300;
      for (double Lambda : {0.003, 0.01, 0.03, 0.1, 0.3, 1.0, 3.0, 10.0}) {
        std::vector<double> Errors;
        for (size_t I = 0; I < W.size(); ++I)
          Errors.push_back(std::fabs(std::log(mix(ridge(W, R, F.common, Lambda, I), W[I]) / R[I])));
        double Error = 0.0;
        for (double E : Errors)
          Error += E;
        if (Error < BestError) {
          BestError = Error;
          F.lambda = Lambda;
          F.looError = std::exp(median(Errors)) - 1.0;
        }
      }
      F.factors = ridge(W, R, F.common, F.lambda, W.size());
      for (const PerGroup &Shares : W)
        F.fitted.push_back(mix(F.factors, Shares));
      return F;
    }

    PerCategory<double> categoryScale(const Fit &F) {
      PerCategory<double> Out;
      for (size_t C = 0; C < kCategoryCount; ++C) {
        int G = groupOf(Category(C));
        Out[C] = G >= 0 ? F.factors[G] : F.common;
      }
      return Out;
    }

    json::Value fitToJson(const Fit &F, const Kit &K, const std::vector<double> &Reference,
                          const std::vector<double> &Measured) {
      json::Value Out = json::Value::makeObject();
      Out.set("common", json::Value::makeNumber(F.common));
      json::Value &Factors = Out.set("factors", json::Value::makeObject());
      for (int G = 0; G < kGroupCount; ++G)
        Factors.set(kGroupNames[G], json::Value::makeNumber(F.factors[G]));
      json::Value &Scale = Out.set("category_scale", json::Value::makeObject());
      PerCategory<double> S = categoryScale(F);
      for (size_t C = 0; C < kCategoryCount; ++C)
        Scale.set(categoryName(Category(C)), json::Value::makeNumber(S[C]));
      Out.set("lambda", json::Value::makeNumber(F.lambda));
      Out.set("loo_error", json::Value::makeNumber(F.looError));
      json::Value &List = Out.set("anchors", json::Value::makeArray());
      for (size_t I = 0; I < K.anchors.size(); ++I) {
        json::Value A = json::Value::makeObject();
        A.set("name", json::Value::makeString(K.anchors[I].name));
        A.set("reference_ns", json::Value::makeNumber(Reference[I]));
        A.set("measured_ns", json::Value::makeNumber(Measured[I]));
        A.set("fitted_ratio", json::Value::makeNumber(F.fitted[I]));
        List.push(std::move(A));
      }
      return Out;
    }

    void printFit(const Fit &F, const Kit &K, const std::vector<double> &Reference, const std::vector<double> &Measured,
                  const char *ReferenceName, const char *MeasuredName) {
      std::printf("%-34s %10s %10s %7s %7s\n", "anchor", ReferenceName, MeasuredName, "ratio", "fitted");
      for (size_t I = 0; I < K.anchors.size(); ++I)
        std::printf("%-34s %10.1f %10.1f %7.3f %7.3f\n", K.anchors[I].name.c_str(), Reference[I], Measured[I],
                    Measured[I] / Reference[I], F.fitted[I]);
      std::printf("\ncommon x%.3f;", F.common);
      for (int G = 0; G < kGroupCount; ++G)
        std::printf(" %s x%.3f", kGroupNames[G], F.factors[G]);
      std::printf("\neach anchor predicted from the others: median error %.1f%% (pull toward the common factor %g)\n",
                  100 * F.looError, F.lambda);
    }

    //===----------------------------------------------------------------------===//
    // The local profile
    //===----------------------------------------------------------------------===//

    fs::path profilePath() { return executablePath().parent_path() / "profile.json"; }

    std::string today() {
      std::time_t Now = std::time(nullptr);
      char Buf[16];
      std::strftime(Buf, sizeof(Buf), "%Y-%m-%d", std::localtime(&Now));
      return Buf;
    }

    std::string cpuName() {
    #if defined(_WIN32)
      char Buf[256];
      DWORD Size = sizeof(Buf);
      if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                       "ProcessorNameString", RRF_RT_REG_SZ, nullptr, Buf, &Size) == ERROR_SUCCESS)
        return Buf;
    #elif defined(__APPLE__)
      char Buf[256];
      size_t Size = sizeof(Buf);
      if (sysctlbyname("machdep.cpu.brand_string", Buf, &Size, nullptr, 0) == 0)
        return Buf;
    #else
      std::ifstream In("/proc/cpuinfo");
      for (std::string Line; std::getline(In, Line);)
        if (Line.rfind("model name", 0) == 0 && Line.find(':') != std::string::npos)
          return Line.substr(Line.find(':') + 2);
    #endif
      return "unknown CPU";
    }

    //===----------------------------------------------------------------------===//
    // Commands
    //===----------------------------------------------------------------------===//

    struct Arguments {
      std::string command = "list";
      std::string file;
      std::string anchors;
      int trials = 0;
      bool json = false;
      bool remove = false;
    };

    Arguments parseArguments(int Argc, char **Argv) {
      Arguments A;
      bool Build = std::strcmp(Argv[1], "build") == 0;
      if (Build)
        A.command = "build";
      for (int I = 2; I < Argc; ++I) {
        std::string S = Argv[I];
        if (S == "--anchors" && I + 1 < Argc)
          A.anchors = Argv[++I];
        else if (S == "--trials" && I + 1 < Argc)
          A.trials = std::max(1, std::atoi(Argv[++I]));
        else if (S == "--json")
          A.json = true;
        else if (S == "--remove" && Build)
          A.remove = true;
        else if (S == "help" || S == "--help" || S == "-h")
          A.command = "help";
        else if (!S.empty() && S[0] == '-')
          throw std::runtime_error("unknown option " + S + " (lms anchors help)");
        else if (!Build && A.command == "list" && I == 2)
          A.command = S;
        else
          A.file = S;
      }
      return A;
    }

    Model baseModel() {
      Model M = Model::load(embeddedModel(), AllocMode::Gc);
      M.scale = unitScale();
      return M;
    }

    std::vector<Prediction> predictAll(const Model &M, const Kit &K) {
      std::vector<Prediction> Out;
      for (const Anchor &A : K.anchors)
        Out.push_back(predict(M, A));
      return Out;
    }

    /// Native times: the median of kPasses passes over every anchor, since allocation-heavy anchors vary with when
    /// the collector runs.
    std::vector<double> timeAll(const Kit &K, int Trials, bool Progress) {
      constexpr int kPasses = 3;
      std::vector<std::vector<double>> Runs(K.anchors.size());
      for (int Pass = 0; Pass < kPasses; ++Pass)
        for (size_t I = 0; I < K.anchors.size(); ++I) {
          if (Progress && I == 0) {
            std::fprintf(stderr, "\rpass %d of %d", Pass + 1, kPasses);
            std::fflush(stderr);
          }
          Runs[I].push_back(timeNative(K, K.anchors[I], Trials));
        }
      if (Progress)
        std::fprintf(stderr, "\r%20s\r", "");
      std::vector<double> Out;
      for (const std::vector<double> &R : Runs)
        Out.push_back(median(R));
      return Out;
    }

    int runList(const Arguments &A, const Kit &K) {
      Model M = Model::load(embeddedModel(), AllocMode::Gc);
      std::vector<Prediction> P = predictAll(M, K);
      std::printf("%-34s %10s %10s %10s   %s\n", "anchor", "lms", "Studio", "native", "vm/index/calls/alloc");
      for (size_t I = 0; I < K.anchors.size(); ++I)
        std::printf("%-34s %10.1f %10.1f %10.1f   %.2f/%.2f/%.2f/%.2f\n", K.anchors[I].name.c_str(), P[I].ns,
                    K.anchors[I].studioNs, K.anchors[I].nativeNs, P[I].shares[Vm], P[I].shares[Index],
                    P[I].shares[Calls], P[I].shares[Alloc]);
      std::printf("\nns per outer iteration; native: lms on %s\n",
                  K.nativeMachine.empty() ? "(not measured yet)" : K.nativeMachine.c_str());
      (void)A;
      return 0;
    }

    int runTime(const Arguments &A, const Kit &K) {
      std::vector<double> T = timeAll(K, A.trials ? A.trials : K.nativeTrials, !A.json);
      if (A.json) {
        json::Value Out = json::Value::makeObject();
        Out.set("machine", json::Value::makeString(cpuName()));
        json::Value &List = Out.set("anchors", json::Value::makeArray());
        for (size_t I = 0; I < T.size(); ++I) {
          json::Value E = json::Value::makeObject();
          E.set("name", json::Value::makeString(K.anchors[I].name));
          E.set("native_ns", json::Value::makeNumber(T[I]));
          List.push(std::move(E));
        }
        std::printf("%s\n", json::dump(Out, 1).c_str());
      } else
        for (size_t I = 0; I < T.size(); ++I)
          std::printf("%-34s %10.1f ns\n", K.anchors[I].name.c_str(), T[I]);
      return 0;
    }

    std::string luaLongString(const std::string &S) {
      std::string Eq = "=";
      while (S.find("]" + Eq + "]") != std::string::npos)
        Eq += "=";
      return "[" + Eq + "[" + S + "]" + Eq + "]";
    }

    int runStudio(const Kit &K) {
      std::string Out = "-- lms anchors: paste in the command bar of a blank place, in Edit mode. Prints one A: line.\n";
      Out += "local SRC = {\n";
      for (const Anchor &A : K.anchors)
        Out += luaLongString("--!optimize 2\n" + A.source) + ",\n";
      Out += "}\n";
      Out += "local K1, K2, TR = " + std::to_string(K.k1) + ", " + std::to_string(K.k2) + ", " +
             std::to_string(K.trials) + "\n";
      Out += R"(local out = {}
for i, src in SRC do
  local bench = loadstring(src)()
  bench(50)
  local function best(k)
    local m = math.huge
    for _ = 1, TR do local t0 = os.clock(); bench(k); m = math.min(m, os.clock() - t0) end
    return m
  end
  out[i] = string.format("%.1f", (best(K2) - best(K1)) / (K2 - K1) * 1e9)
  if i % 4 == 0 then task.wait() end
end
print("A:" .. version() .. ":" .. table.concat(out, ";"))
)";
      std::fputs(Out.c_str(), stdout);
      return 0;
    }

    /// The A: lines of a Studio output: the Studio version and, per anchor, the median over the lines.
    std::pair<std::string, std::vector<double>> readStudio(const std::string &Path, size_t Count) {
      std::ifstream In(Path, std::ios::binary);
      if (!In)
        throw std::runtime_error("cannot read " + Path);
      std::string Version;
      std::vector<std::vector<double>> Columns(Count);
      for (std::string Line; std::getline(In, Line);) {
        size_t At = Line.find("A:");
        if (At == std::string::npos)
          continue;
        std::string Rest = Line.substr(At + 2);
        size_t Colon = Rest.find(':');
        if (Colon == std::string::npos)
          continue;
        Version = Rest.substr(0, Colon);
        std::stringstream Values(Rest.substr(Colon + 1));
        std::vector<double> Row;
        for (std::string V; std::getline(Values, V, ';');)
          Row.push_back(std::atof(V.c_str()));
        if (Row.size() != Count)
          throw std::runtime_error("an A: line has " + std::to_string(Row.size()) + " values for " +
                                   std::to_string(Count) + " anchors: was it printed by this kit?");
        for (size_t I = 0; I < Count; ++I)
          Columns[I].push_back(Row[I]);
      }
      if (Version.empty())
        throw std::runtime_error(Path + " has no A: line (the output of lms anchors studio)");
      std::vector<double> Out;
      for (const std::vector<double> &C : Columns)
        Out.push_back(median(C));
      return {Version, Out};
    }

    int runFit(const Arguments &A, const Kit &K) {
      if (A.file.empty())
        throw std::runtime_error("lms anchors fit FILE: FILE holds the lines the Studio script printed");
      auto [Version, Measured] = readStudio(A.file, K.anchors.size());
      std::vector<Prediction> P = predictAll(baseModel(), K);
      std::vector<PerGroup> W;
      std::vector<double> Reference, Ratios;
      for (size_t I = 0; I < P.size(); ++I) {
        W.push_back(P[I].shares);
        Reference.push_back(P[I].ns);
        Ratios.push_back(Measured[I] / P[I].ns);
      }
      Fit F = fit(W, Ratios);
      std::string Tag = Version.substr(0, Version.find('.', Version.find('.') + 1));
      if (A.json) {
        json::Value Out = fitToJson(F, K, Reference, Measured);
        Out.set("studio_version", json::Value::makeString(Version));
        Out.set("luau_tag", json::Value::makeString(Tag));
        std::printf("%s\n", json::dump(Out, 1).c_str());
      } else {
        std::printf("Roblox Studio %s (Luau %s) against the model (calibrated on Luau %s)\n\n", Version.c_str(),
                    Tag.c_str(), baseModel().meta.luauTag.c_str());
        printFit(F, K, Reference, Measured, "lms", "Studio");
        std::printf("\nsave this with --json and run `python model.py --anchors FILE` in tools/calibration\n");
      }
      return 0;
    }

    int runBuildProfile(const Arguments &A, const Kit &K) {
      fs::path Path = profilePath();
      if (A.remove) {
        std::error_code Ec;
        std::printf(fs::remove(Path, Ec) ? "removed %s\n" : "no profile at %s\n", Path.string().c_str());
        return 0;
      }
      for (const Anchor &X : K.anchors)
        if (X.nativeNs <= 0)
          throw std::runtime_error("the anchors have no native reference times yet (tools/calibration/anchors.py)");
      std::printf("timing %zu anchors on %s (a few seconds)\n", K.anchors.size(), cpuName().c_str());
      std::vector<double> Measured = timeAll(K, A.trials ? A.trials : K.nativeTrials, true);
      std::vector<Prediction> P = predictAll(baseModel(), K);
      std::vector<PerGroup> W;
      std::vector<double> Reference, Ratios;
      for (size_t I = 0; I < K.anchors.size(); ++I) {
        W.push_back(P[I].shares);
        Reference.push_back(K.anchors[I].nativeNs);
        Ratios.push_back(Measured[I] / K.anchors[I].nativeNs);
      }
      Fit F = fit(W, Ratios);
      json::Value Out = fitToJson(F, K, Reference, Measured);
      Out.set("machine", json::Value::makeString(cpuName()));
      Out.set("reference_machine", json::Value::makeString(K.nativeMachine));
      Out.set("built", json::Value::makeString(today()));
      Out.set("lms", json::Value::makeString(kLmsVersion));
      Out.set("luau", json::Value::makeString(kLuauTag));
      std::ofstream(Path, std::ios::binary) << json::dump(Out, 1) << "\n";
      printFit(F, K, Reference, Measured, "reference", "here");
      std::printf("\nsaved %s: lms now predicts Roblox on this computer (--reference for the calibration machine, "
                  "lms build --remove to drop it)\n",
                  Path.string().c_str());
      return 0;
    }
  } // namespace

  int runAnchors(int Argc, char **Argv) {
    Arguments A = parseArguments(Argc, Argv);
    if (A.command == "help") {
      std::fputs(kUsage, stdout);
      return 0;
    }
    Kit K = loadKit(A.anchors);
    if (A.command == "build")
      return runBuildProfile(A, K);
    if (A.command == "list")
      return runList(A, K);
    if (A.command == "time")
      return runTime(A, K);
    if (A.command == "studio")
      return runStudio(K);
    if (A.command == "fit")
      return runFit(A, K);
    throw std::runtime_error("unknown anchors command " + A.command + " (list, time, studio, fit)");
  }

  int runBuild(int Argc, char **Argv) { return runAnchors(Argc, Argv); }

  void applyLocalProfile(Model &M) {
    fs::path Path = profilePath();
    if (!fs::is_regular_file(Path))
      return;
    json::Value Doc = json::parse(readText(Path));
    std::string Luau = stringOr(Doc, "luau");
    if (Luau != kLuauTag) {
      M.localProfile = "the local profile was built with Luau " + Luau + " and is ignored: run lms build again";
      return;
    }
    const json::Value *Scale = Doc.find("category_scale");
    if (!Scale)
      return;
    for (size_t C = 0; C < kCategoryCount; ++C)
      M.scale[C] *= Scale->numberOr(categoryName(Category(C)), 1.0);
    char Buf[160];
    std::snprintf(Buf, sizeof(Buf), "local profile for %s (lms build, %s): x%.2f against the calibration machine",
                  stringOr(Doc, "machine").c_str(), stringOr(Doc, "built").c_str(), Doc.numberOr("common", 1.0));
    M.localProfile = Buf;
  }
} // namespace lms
