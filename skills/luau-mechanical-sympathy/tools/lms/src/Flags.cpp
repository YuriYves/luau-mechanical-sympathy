//===--- Flags.cpp - Luau flags as Roblox Studio sets them ------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Flags.h"
#include "Embedded.h"
#include "Json.h"
#include "Provenance.h"

#include "Luau/Common.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lms {
  namespace {
    constexpr const char *kUsage = R"(usage: lms flags [command] [options]

  Luau flags change what the compiler emits and how the VM runs. lms sets every Luau
  flag it is built with to the value Roblox Studio uses, from data/flags.json.

  commands:
    (none)           list the flags: value, where it was read, open-source default
    --studio-script  print a Luau snippet for the Studio command bar; it prints a dump of
                     the flags as Studio sets them (save it to a file for --update)
    --update         print a new flags.json on stdout, a summary on stderr

  --update options:
    --endpoint FILE  the PCStudioApp client settings, from
                     https://clientsettingscdn.roblox.com/v2/settings/application/PCStudioApp
    --studio FILE    the dump printed by --studio-script (wins over the endpoint)
    --studio-version V  the Studio version, from
                     https://clientsettingscdn.roblox.com/v2/client-version/WindowsStudio64

  A flag keeps its last value read in Studio until a new dump replaces it: the endpoint
  only lists the flags Roblox overrides, and its values can differ from Studio's.
  )";

    struct FlagState {
      bool value = false;
      std::string source;
    };

    FlagsMeta Meta;
    std::map<std::string, bool> Defaults;
    std::map<std::string, FlagState> Applied;

    /// The name Roblox knows the flag by: LUAU_FLAGVERSION appends its version.
    std::string externalName(const Luau::FValue<bool> &Flag) {
      return Flag.version ? std::string(Flag.name) + std::to_string(Flag.version) : std::string(Flag.name);
    }

    std::string stringOr(const json::Value &Object, std::string_view Key) {
      const json::Value *V = Object.find(Key);
      return V && V->kind == json::Value::Kind::String ? V->string : std::string();
    }

    std::string readFile(const std::string &Path) {
      std::ifstream In(Path, std::ios::binary);
      if (!In)
        throw std::runtime_error("cannot read " + Path);
      std::stringstream Buf;
      Buf << In.rdbuf();
      return Buf.str();
    }

    std::string today() {
      std::time_t Now = std::time(nullptr);
      char Buf[16];
      std::strftime(Buf, sizeof(Buf), "%Y-%m-%d", std::gmtime(&Now));
      return Buf;
    }

    FlagsMeta readMeta(const json::Value &Doc) {
      FlagsMeta M;
      if (const json::Value *V = Doc.find("meta")) {
        M.luauTag = stringOr(*V, "luau_tag");
        M.studioVersion = stringOr(*V, "studio_version");
        M.studioRead = stringOr(*V, "studio_read");
        M.endpointRead = stringOr(*V, "endpoint_read");
      }
      return M;
    }

    std::map<std::string, FlagState> readFlags(const json::Value &Doc) {
      std::map<std::string, FlagState> Out;
      if (const json::Value *Flags = Doc.find("flags"))
        for (const auto &[Name, V] : Flags->object)
          if (const json::Value *Value = V.find("value"))
            Out[Name] = FlagState{Value->boolean, stringOr(V, "source")};
      return Out;
    }

    int printList() {
      std::printf("Luau flags lms is built with (Luau %s), as set from flags.json\n", kLuauTag);
      std::printf("read in Studio %s on %s, endpoint read on %s\n\n", Meta.studioVersion.c_str(),
                  Meta.studioRead.empty() ? "-" : Meta.studioRead.c_str(),
                  Meta.endpointRead.empty() ? "-" : Meta.endpointRead.c_str());
      std::printf("  %-52s %-6s %-9s %s\n", "flag", "value", "source", "default");
      for (const auto &[Name, Default] : Defaults) {
        auto It = Applied.find(Name);
        bool Value = It != Applied.end() ? It->second.value : Default;
        std::printf("  %-52s %-6s %-9s %s\n", Name.c_str(), Value ? "true" : "false",
                    It != Applied.end() ? It->second.source.c_str() : "-", Default ? "true" : "false");
      }
      return 0;
    }

    int printStudioScript() {
      // One line, for the command bar. GetFFlag fails on names this Studio does not know: those are left out.
      std::string Names;
      for (const auto &[Name, Default] : Defaults)
        Names += (Names.empty() ? "\"" : ", \"") + Name + "\"";
      std::printf("local o = {} for _, n in {%s} do local ok, v = pcall(function() return settings():GetFFlag(n) end) "
                  "if ok then table.insert(o, string.format(\"%%q: %%s\", n, tostring(v))) end end "
                  "print(string.format('{\"studio_version\": %%q, \"flags\": {%%s}}', version(), "
                  "table.concat(o, \", \")))\n",
                  Names.c_str());
      return 0;
    }

    int update(const std::string &EndpointPath, const std::string &StudioPath, std::string StudioVersion) {
      if (EndpointPath.empty() && StudioPath.empty())
        throw std::runtime_error("flags --update needs --endpoint FILE, --studio FILE or both");

      json::Value Previous = json::parse(embeddedFlags());
      std::map<std::string, FlagState> Old = readFlags(Previous);
      FlagsMeta NewMeta = readMeta(Previous);
      NewMeta.luauTag = kLuauTag;

      std::map<std::string, bool> Studio;
      if (!StudioPath.empty()) {
        json::Value Dump = json::parse(readFile(StudioPath));
        if (const json::Value *Flags = Dump.find("flags"))
          for (const auto &[Name, V] : Flags->object)
            Studio[Name] = V.boolean;
        if (StudioVersion.empty())
          StudioVersion = stringOr(Dump, "studio_version");
        NewMeta.studioRead = today();
      }
      std::map<std::string, bool> Endpoint;
      if (!EndpointPath.empty()) {
        json::Value Settings = json::parse(readFile(EndpointPath));
        const json::Value *App = Settings.find("applicationSettings");
        if (!App)
          throw std::runtime_error(EndpointPath + ": no applicationSettings");
        for (const auto &[Key, V] : App->object)
          if (V.kind == json::Value::Kind::String)
            Endpoint[Key] = V.string == "True" || V.string == "true";
        NewMeta.endpointRead = today();
      }
      if (!StudioVersion.empty())
        NewMeta.studioVersion = StudioVersion;

      json::Value Out = json::Value::makeObject();
      json::Value &M = Out.set("meta", json::Value::makeObject());
      M.set("luau_tag", json::Value::makeString(NewMeta.luauTag));
      M.set("studio_version", json::Value::makeString(NewMeta.studioVersion));
      M.set("studio_read", json::Value::makeString(NewMeta.studioRead));
      M.set("endpoint_read", json::Value::makeString(NewMeta.endpointRead));
      std::map<std::string, FlagState> New; // sorted, so the file diffs cleanly

      int Changed = 0;
      for (Luau::FValue<bool> *Flag = Luau::FValue<bool>::list; Flag; Flag = Flag->next) {
        std::string Name = externalName(*Flag);
        if (New.count(Name))
          continue;
        FlagState S{Defaults[Name], "default"};
        auto InEndpoint = Endpoint.find((Flag->dynamic ? "DFFlag" : "FFlag") + Name);
        if (auto It = Studio.find(Name); It != Studio.end())
          S = {It->second, "studio"};
        else if (auto Prev = Old.find(Name); Prev != Old.end() && Prev->second.source == "studio")
          S = Prev->second;
        else if (InEndpoint != Endpoint.end())
          S = {InEndpoint->second, "endpoint"};

        if (InEndpoint != Endpoint.end() && S.source == "studio" && InEndpoint->second != S.value)
          std::fprintf(stderr, "  %s: Studio has %s, the endpoint %s (kept Studio's)\n", Name.c_str(),
                       S.value ? "true" : "false", InEndpoint->second ? "true" : "false");
        auto Prev = Old.find(Name);
        bool OldValue = Prev != Old.end() ? Prev->second.value : Defaults[Name];
        if (OldValue != S.value) {
          ++Changed;
          std::fprintf(stderr, "  %s: %s -> %s (%s)\n", Name.c_str(), OldValue ? "true" : "false",
                       S.value ? "true" : "false", S.source.c_str());
        }
        New[Name] = S;
      }
      json::Value &Flags = Out.set("flags", json::Value::makeObject());
      for (const auto &[Name, S] : New) {
        json::Value &Entry = Flags.set(Name, json::Value::makeObject());
        Entry.set("value", json::Value::makeBool(S.value));
        Entry.set("source", json::Value::makeString(S.source));
      }
      std::fprintf(stderr, "%d flag(s) changed value. Save stdout to data/flags.json and rebuild lms.\n", Changed);
      std::printf("%s\n", json::dump(Out, 1).c_str());
      return 0;
    }
  } // namespace

  void applyStudioFlags() {
    for (Luau::FValue<bool> *Flag = Luau::FValue<bool>::list; Flag; Flag = Flag->next)
      Defaults.emplace(externalName(*Flag), Flag->value);
    json::Value Doc = json::parse(embeddedFlags());
    Meta = readMeta(Doc);
    std::map<std::string, FlagState> Values = readFlags(Doc);
    for (Luau::FValue<bool> *Flag = Luau::FValue<bool>::list; Flag; Flag = Flag->next)
      if (auto It = Values.find(externalName(*Flag)); It != Values.end()) {
        Flag->value = It->second.value;
        Applied[It->first] = It->second;
      }
  }

  const FlagsMeta &studioFlagsMeta() { return Meta; }

  int runFlags(int Argc, char **Argv) {
    std::string Command, EndpointPath, StudioPath, StudioVersion;
    for (int I = 2; I < Argc; ++I) {
      std::string A = Argv[I];
      auto Value = [&]() -> std::string {
        if (I + 1 >= Argc)
          throw std::runtime_error("missing value for " + A);
        return Argv[++I];
      };
      if (A == "--endpoint")
        EndpointPath = Value();
      else if (A == "--studio")
        StudioPath = Value();
      else if (A == "--studio-version")
        StudioVersion = Value();
      else if (A == "--update" || A == "--studio-script" || A == "help" || A == "--help")
        Command = A;
      else
        throw std::runtime_error("unknown flags option " + A);
    }
    if (Command == "help" || Command == "--help") {
      std::fputs(kUsage, stdout);
      return 0;
    }
    if (Command == "--studio-script")
      return printStudioScript();
    if (Command == "--update")
      return update(EndpointPath, StudioPath, StudioVersion);
    return printList();
  }
} // namespace lms
