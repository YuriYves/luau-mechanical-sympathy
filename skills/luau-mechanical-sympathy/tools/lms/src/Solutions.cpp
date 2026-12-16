//===--- Solutions.cpp - The skill's catalog of solutions -------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Solutions.h"

#include "Embedded.h"
#include "Json.h"
#include "Remote.h"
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

namespace fs = std::filesystem;
namespace lms {
	namespace {
		constexpr const char *kUsage = R"(usage: lms solutions [command] [options]

    commands:
      list [WORDS...]   every solution, one line each (the default); WORDS filter by id, title, summary, tags
      get ID            one solution: when to use it, what it costs, and its code
      check             validate every solution and run its test
      index             rewrite solutions/INDEX.md from the solutions' headers

    options:
      --code            get: only the code
      --doc             get: only the explanation
      --tag TAG         list: only solutions with this tag
      --json            machine-readable output
      --sync            read the latest catalog from the GitHub repository instead of this copy
      --repo URL        repository for --sync (default the skill's own)
      --dir PATH        solutions folder (default: found next to the lms executable)
    )";

		constexpr const char *kRepoSolutions = "skills/luau-mechanical-sympathy/solutions";
		const std::vector<std::string> kRequiredKeys = {"title", "summary", "tags", "use", "avoid", "cost", "example"};
		const std::set<std::string> kOptionalKeys = {"notes", "see", "needs"};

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
			fs::path file;
			std::map<std::string, std::string> fields;
			std::vector<std::string> tags;
			std::vector<std::string> see;
			/// Solutions whose functions this one calls.
			std::vector<std::string> needs;
			/// What comes after the header.
			std::string code;
			/// Lines of the file before the code.
			int headerLines = 0;
			std::vector<std::string> problems;

			std::string get(const std::string &Key) const {
				auto It = fields.find(Key);
				return It == fields.end() ? std::string() : It->second;
			}
			std::string id() const { return file.stem().string(); }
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

		std::string lower(std::string S) {
			for (char &C : S)
				C = char(std::tolower(static_cast<unsigned char>(C)));
			return S;
		}

		/// "a, b, c" -> {a, b, c}.
		std::vector<std::string> parseList(const std::string &S) {
			std::vector<std::string> Out;
			std::stringstream In(S);
			for (std::string Item; std::getline(In, Item, ',');)
				if (!trim(Item).empty())
					Out.push_back(trim(Item));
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

		/// Reads a solution: a Luau file that starts with a --[[ ]] header of `key: value` lines, where the example takes the lines below its key.
		Solution loadSolution(const fs::path &File) {
			Solution S;
			S.file = File;
			std::string Text = readText(File);
			size_t End = Text.find("\n]]\n");
			if (Text.rfind("--[[\n", 0) != 0 || End == std::string::npos) {
				S.problems.push_back("does not start with a --[[ ]] header");
				return S;
			}
			std::stringstream Header(Text.substr(5, End - 4));
			std::string Key;
			for (std::string Line; std::getline(Header, Line);) {
				if (Line.rfind("\t\t", 0) == 0 && Key == "example") {
					S.fields[Key] += Line.substr(2) + "\n";
					continue;
				}
				if (trim(Line).empty())
					continue;
				size_t Colon = Line.find(':');
				Key = trim(Line.substr(0, Colon));
				if (Colon == std::string::npos || (!kOptionalKeys.count(Key) && std::find(kRequiredKeys.begin(), kRequiredKeys.end(), Key) == kRequiredKeys.end())) {
					S.problems.push_back("header line without a known key: " + trim(Line));
					continue;
				}
				S.fields[Key] = trim(Line.substr(Colon + 1));
			}
			S.tags = parseList(S.get("tags"));
			S.see = parseList(S.get("see"));
			S.needs = parseList(S.get("needs"));
			size_t Code = Text.find_first_not_of('\n', End + 4);
			S.code = Code == std::string::npos ? "" : Text.substr(Code);
			S.headerLines = int(std::count(Text.begin(), Text.begin() + std::min(Code, Text.size()), '\n'));
			return S;
		}

		std::vector<Solution> loadAll(const fs::path &Root) {
			if (!fs::is_directory(Root))
				throw std::runtime_error("no solutions folder at " + Root.string());
			std::vector<Solution> All;
			for (const fs::directory_entry &E : fs::directory_iterator(Root))
				if (E.is_regular_file() && E.path().extension() == ".luau")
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

		fs::path localSolutions() { return skillRoot() / "solutions"; }

		/// Brings a sparse clone of the repository's solutions folder up to date and returns that folder.
		fs::path syncSolutions(const std::string &Repo) {
			return (syncRepoFolder(Repo, kRepoSolutions, "solutions-remote") / kRepoSolutions).make_preferred();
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
			json::Value &Needs = V.set("needs", json::Value::makeArray());
			for (const std::string &T : S.needs)
				Needs.push(json::Value::makeString(T));
			for (const char *Key : {"use", "avoid", "cost", "notes", "example"})
				V.set(Key, json::Value::makeString(S.get(Key)));
			V.set("file", json::Value::makeString(S.file.string()));
			return V;
		}

		int runList(const Arguments &A, const fs::path &Root, const std::vector<Solution> *Local) {
			std::vector<Solution> All = loadAll(Root);
			std::map<std::string, std::string> Status;
			std::vector<std::string> OnlyLocal;
			if (Local) {
				for (const Solution &S : All) {
					const Solution *Mine = findSolution(*Local, S.id());
					Status[S.id()] = !Mine ? "new" : readText(Mine->file) != readText(S.file) ? "changed" : "";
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

		const Solution &requireSolution(const std::vector<Solution> &All, const std::string &Id) {
			if (const Solution *S = findSolution(All, Id))
				return *S;
			std::string Near;
			for (const Solution &O : All)
				if (O.id().find(Id) != std::string::npos || Id.find(O.id()) != std::string::npos)
					Near += " " + O.id();
			throw std::runtime_error("no solution '" + Id + "'" + (Near.empty() ? "" : "; did you mean:" + Near));
		}

		/// The header as Markdown.
		std::string docText(const Solution &S) {
			std::string Out = "# " + S.get("title") + "\n\n" + S.get("summary") + "\n";
			for (const auto &[Key, Label] : {std::pair("use", "Use it for"), {"avoid", "Avoid it for"}, {"cost", "Cost"}, {"notes", "Notes"}, {"see", "See"}})
				if (!S.get(Key).empty())
					Out += "\n" + std::string(Label) + ": " + S.get(Key) + "\n";
			return Out + "\n```luau\n" + S.get("example") + "```\n";
		}

		/// A piece of a chunk put together from several files, to say where a line came from.
		struct Piece {
			fs::path file;
			/// Lines of the chunk before it, and lines of its file before it.
			int chunkLine, fileLine;
		};

		/// The code of \p S after the code of the solutions it needs, ready to paste.
		std::string fullCode(const Solution &S, const std::vector<Solution> &All, std::vector<Piece> *Pieces = nullptr) {
			std::string Out;
			std::vector<const Solution *> Order;
			for (const std::string &Id : S.needs)
				Order.push_back(&requireSolution(All, Id));
			Order.push_back(&S);
			for (const Solution *P : Order) {
				if (Order.size() > 1)
					Out += (Out.empty() ? "" : "\n") + ("-- " + P->id() + "\n\n");
				if (Pieces)
					Pieces->push_back({P->file, int(std::count(Out.begin(), Out.end(), '\n')), P->headerLines});
				Out += P->code;
			}
			return Out;
		}

		std::string getText(const Solution &S, const std::vector<Solution> &All, const std::string &Part) {
			if (Part == "code")
				return fullCode(S, All);
			std::string Out = docText(S);
			if (Part == "doc")
				return Out;
			return Out + "\nThe functions, to copy into the script that calls them (with `--!optimize 2` at its top Luau inlines the small ones):\n\n```luau\n" + fullCode(S, All) + "```\n";
		}

		int runGet(const Arguments &A, const fs::path &Root) {
			if (A.words.size() != 1)
				throw std::runtime_error("get needs one solution id (see lms solutions list)");
			std::vector<Solution> All = loadAll(Root);
			const Solution &S = requireSolution(All, A.words[0]);
			if (A.json) {
				json::Value V = toJson(S);
				if (!A.doc)
					V.set("code", json::Value::makeString(fullCode(S, All)));
				std::printf("%s\n", json::dump(V, 1).c_str());
				return 0;
			}
			std::fputs(getText(S, All, A.code ? "code" : A.doc ? "doc" : "").c_str(), stdout);
			return 0;
		}

		std::string indexText(const std::vector<Solution> &All) {
			std::string Out = "# Solutions\n\n"
				"Generated by `lms solutions index` from the header of each solution. Do not edit by hand.\n\n"
				"| Solution | What it does | Tags |\n| :-- | :-- | :-- |";
			for (const Solution &S : All)
				Out += "\n| [" + S.id() + "](" + S.file.filename().string() + ") | " + S.get("summary") +
					" | " + join(S.tags, ", ") + " |";
			return Out;
		}

		/// Problems with one solution, without running anything.
		std::vector<std::string> validate(const Solution &S, const std::set<std::string> &References, const std::vector<Solution> &All) {
			std::vector<std::string> P = S.problems;
			if (!P.empty())
				return P;
			for (const std::string &K : kRequiredKeys)
				if (S.get(K).empty())
					P.push_back("the header has no '" + K + "'");
			if (S.code.empty())
				P.push_back("no code after the header");
			for (const std::string &Ref : S.see)
				if (!References.count(Ref))
					P.push_back("see: no reference named " + Ref);
			for (const std::string &Id : S.needs)
				if (!findSolution(All, Id))
					P.push_back("needs: no solution named " + Id);
			return P;
		}

		/// Compiles a chunk and, with \p Execute, runs it with the Roblox mock; returns an error or "". Line numbers in the error are those of the files the chunk came from.
		std::string runChunk(const std::string &Text, const std::vector<Piece> &Pieces, bool Execute) {
			const std::string Name = "solution";
			try {
				RuntimeOptions Options;
				Runtime R(Options, embeddedMock());
				R.load(Text, Name);
				if (Execute)
					R.execute();
				return "";
			} catch (const std::exception &E) {
				std::string Error = E.what();
				for (size_t At = Error.find(Name + ":"); At != std::string::npos; At = Error.find(Name + ":", At + 1)) {
					char *End = nullptr;
					long Line = std::strtol(Error.c_str() + At + Name.size() + 1, &End, 10);
					const Piece *From = nullptr;
					for (const Piece &P : Pieces)
						if (Line > P.chunkLine)
							From = &P;
					if (From)
						Error.replace(At, size_t(End - Error.c_str()) - At, From->file.filename().string() + ":" + std::to_string(Line - From->chunkLine + From->fileLine));
				}
				return Error;
			}
		}

		/// Compiles the example of a solution after its code, then runs the test the same way: a test calls the functions as a script that pasted them would.
		std::vector<std::string> test(const Solution &S, const std::vector<Solution> &All, const fs::path &File) {
			std::vector<std::string> P;
			std::vector<Piece> Pieces;
			std::string Code = fullCode(S, All, &Pieces);
			Pieces.push_back({"example", int(std::count(Code.begin(), Code.end(), '\n')), 0});
			if (std::string Error = runChunk(Code + S.get("example"), Pieces, false); !Error.empty())
				P.push_back(Error);
			if (!fs::is_regular_file(File)) {
				P.push_back("no test at " + File.string());
				return P;
			}
			Pieces.back().file = "test of " + S.id();
			if (std::string Error = runChunk(Code + readText(File), Pieces, true); !Error.empty())
				P.push_back(Error);
			return P;
		}

		int runCheck(const Arguments &A, const fs::path &Root) {
			std::vector<Solution> All = loadAll(Root);
			std::set<std::string> References;
			fs::path RefDir = Root.parent_path() / "references";
			if (fs::is_directory(RefDir))
				for (const fs::directory_entry &E : fs::directory_iterator(RefDir))
					References.insert(E.path().filename().string());

			int Failed = 0;
			fs::path Tests = Root.parent_path() / "tools" / "lms" / "tests";
			json::Value Results = json::Value::makeArray();
			for (const Solution &S : All) {
				std::vector<std::string> P = validate(S, References, All);
				double Ms = 0;
				if (P.empty()) {
					auto Start = std::chrono::steady_clock::now();
					P = test(S, All, Tests / S.file.filename());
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

	std::vector<SolutionEntry> findSolutions(const std::vector<std::string> &Words) {
		std::vector<Solution> All = loadAll(localSolutions());
		std::vector<std::pair<int, const Solution *>> Found;
		for (const Solution &S : All) {
			int Hits = 0;
			for (const std::string &W : Words) {
				Arguments One;
				One.words = {W};
				Hits += matches(S, One);
			}
			if (Hits > 0 || Words.empty())
				Found.emplace_back(-Hits, &S);
		}
		std::stable_sort(Found.begin(), Found.end(), [](const auto &A, const auto &B) { return A.first < B.first; });
		std::vector<SolutionEntry> Out;
		for (const auto &[Hits, S] : Found)
			Out.push_back({S->id(), S->get("title"), S->get("summary"), S->tags});
		return Out;
	}

	std::string solutionText(const std::string &Id, const std::string &Part) {
		std::vector<Solution> All = loadAll(localSolutions());
		return getText(requireSolution(All, Id), All, Part);
	}

	int runSolutions(int Argc, char **Argv) {
		Arguments A = parse(Argc, Argv);
		if (A.command == "help" || A.command == "--help") {
			std::fputs(kUsage, stdout);
			return 0;
		}
		fs::path Local = A.dir.empty() ? fs::path() : A.dir;
		auto LocalRoot = [&]() { return Local.empty() ? (Local = localSolutions()) : Local; };

		if (A.command == "check") {
			if (A.sync)
				throw std::runtime_error("check runs the tests of this copy; it takes no --sync");
			return runCheck(A, LocalRoot());
		}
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