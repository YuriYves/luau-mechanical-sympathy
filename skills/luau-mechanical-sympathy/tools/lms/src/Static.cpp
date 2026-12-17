//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Static.h"

#include "RobloxApi.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <tuple>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace fs = std::filesystem;

namespace lms {
	namespace {
		using json::Value;

		constexpr double FrameNs = 16.7e6;
		constexpr double FrameRate = 60.0;
		constexpr size_t SamePerFile = 5;
		constexpr size_t MostHot = 8;

		//===--------------------------------------------------------------------===//
		// The rules
		//===--------------------------------------------------------------------===//

		const std::vector<StaticRule> Rules = {
			{"nested-scan", "complexity", "Testing everything against everything grows with the square of the count.", "Put the items in a grid of cells and test only the neighbours.", "lms_solutions spatial-grid"},
			{"search-in-loop", "complexity", "table.find reads the array from the start, so a search per turn costs items x items.", "Keep a table keyed by the value: `if Set[value] then`.", "lms_solutions sparse-set"},
			{"join-in-loop", "complexity", "Strings never change in place: each `..` copies all the text so far.", "Put the pieces in a table and call table.concat once after the loop.", "lms_stockfish"},
			{"shift-in-loop", "complexity", "Inserting or removing anywhere but the end moves every element after it.", "For a queue, keep the index of the first element. When order does not matter, move the last element into the hole.", "lms_solutions sparse-set"},
			{"copy-to-append", "complexity", "Building a new table to add one element copies all the others.", "Use table.insert, or write at a counted index.", "lms_stockfish"},
			{"sort-often", "complexity", "Sorting calls the comparison about items x log(items) times.", "Sort when the data changes. When only the first items are used, keep a heap.", "lms_solutions update-queue"},
			{"count-by-walking", "complexity", "Counting reads the whole table.", "Keep the count beside the table. To know whether it is empty, `next(t) == nil` is enough.", ""},
			{"exponential-recursion", "complexity", "Two calls per level double the work at each level.", "Store each answer in a table, or compute from the smallest up in a loop.", ""},

			{"lookup-often", "engine", "A search by name crosses into the engine and costs about 50 times a field of a Lua table.", "Look it up once, keep it in a local or a table, and refresh it when it changes.", "lms_reference roblox"},
			{"read-in-loop", "engine", "Reading a property crosses into the engine every time.", "Read it into a local before the loop.", "lms_stockfish"},
			{"list-often", "engine", "These methods build a new table on every call.", "Keep a list of your own, updated by the Added and Removed signals.", "lms_reference roblox"},
			{"spatial-query-in-loop", "engine", "Each query walks the engine's spatial index.", "Spread the queries over several frames, skip what is far, or ask a grid of your own.", "lms_solutions time-slicer"},
			{"part-by-part", "engine", "Each write updates physics and the spatial index on its own.", "Use workspace:BulkMoveTo, or joints moved through Motor6D.Transform.", "lms_solutions joint-wave"},
			{"joint-offset", "engine", "Roblox advises against animating C0 and C1: Transform is applied in one batch before physics.", "Write Motor6D.Transform in PreSimulation.", "lms_solutions joint-wave"},
			{"same-write", "engine", "A write goes to the engine even when the value is the same, and text is laid out again.", "Keep the last value in a local and write only when it differs.", "lms_reference roblox"},
			{"particle-rewrite", "engine", "Roblox lists property changes on particle emitters among the costly ones for rendering.", "Set the sequences once and change Enabled, or keep one emitter per look.", ""},
			{"instance-often", "engine", "Creating, parenting and destroying an Instance is among the most expensive things a script does.", "Create a pool at the start, and show, move and hide its members.", "lms_reference roblox"},
			{"effects-in-loop", "engine", "Interfaces, particles, lights and sounds made in a loop are created, laid out and destroyed each time.", "Make them once and reuse them. For lists, reuse the rows and show only the visible ones.", "lms_reference roblox"},
			{"parent-first", "engine", "Once the Instance is in the game, every property set replicates or runs signals on its own.", "Set the properties first and Parent last.", ""},
			{"loose-parts", "engine", "Parts that are not anchored are simulated, and parts that can collide, be touched or be queried cost more.", "Set Anchored, CanCollide, CanTouch and CanQuery before parenting.", ""},
			{"precise-collision", "engine", "Roblox names it the most expensive choice, in time and in memory.", "Use Box or Hull, or a few invisible parts.", ""},
			{"tween-often", "engine", "A tween made every frame replaces the one before it and is never finished.", "Compute the value yourself each frame, or start one tween when the target changes.", "lms_solutions spring-bank"},
			{"track-reloaded", "memory", "Each LoadAnimation adds a track to the Animator until the character is gone.", "Load each animation once per character and keep the track.", ""},
			{"owner-often", "engine", "Changing the owner sends the physics of the assembly to another machine.", "Set it once, when the owner changes.", ""},
			{"handler-per-object", "engine", "Each handler is a separate call from the engine into Luau.", "Keep the objects in an array and walk it in one handler.", "lms_solutions sparse-set"},

			{"yield-in-frame", "frame", "Frame signals do not wait for their handlers, so the waiting threads pile up.", "Start the slow work elsewhere, keep its answer in a variable, and let the handler read that.", "lms_reference time"},
			{"print-often", "frame", "Printing formats the text and sends it to the console, several microseconds each time.", "Print when something changes, or remove it.", ""},
			{"json-often", "frame", "JSON reads or writes the whole value as text.", "To copy a table, use table.clone for each level. To send data, send the table or a buffer.", "lms_solutions snapshot-codec"},
			{"settings-in-loop", "frame", "The same settings give the same object.", "Make it once outside the function.", "lms_stockfish"},
			{"closure-in-loop", "frame", "A function that uses variables around it is a new object each time.", "Define it once outside the loop and pass what it needs as arguments.", "lms_stockfish"},
			{"table-in-loop", "frame", "Each table is an allocation that the collector frees later.", "Use locals for a few values, or reuse one table.", "lms_stockfish"},
			{"text-key", "frame", "Joining text to make a key allocates and hashes it for each lookup.", "Use nested tables, or one number such as x * 4096 + y.", "lms_reference data"},

			{"remote-often", "network", "Reliable messages are kept, ordered and sent again, so sending them faster than needed fills the queue.", "Send when the value changes, at a fixed rate, or through an UnreliableRemoteEvent.", "lms_solutions snapshot-codec"},
			{"remote-in-loop", "network", "Each message has its own overhead, and each Invoke waits for an answer before the next one starts.", "Collect the values in one table or buffer and send it once.", "lms_solutions snapshot-codec"},
			{"replicate-often", "network", "Attributes and value objects replicate and run their signals on each change.", "Keep fast values in Luau, and write them when others need to know.", "lms_reference roblox"},
			{"invoke-client", "network", "If the client leaves or never answers, the server thread stays waiting.", "Send with FireClient and let the client answer with an event.", ""},
			{"client-key", "network", "Whatever a client sends can be anything, as often as it likes.", "Check it against a table of valid names before using it as a key.", ""},
			{"request-in-loop", "network", "The requests run one after another, and the services limit how many a server can make.", "Use a call that takes a list, keep the answers, or start them together with task.spawn.", ""},

			{"leaked-connection", "memory", "A connection lives as long as its signal and keeps everything its function uses in memory.", "Connect once, or keep the connection and disconnect it when the object goes away.", ""},
			{"endless-thread", "memory", "A thread that never ends keeps its variables in memory, and they add up with each player or event.", "Loop while the object is in the game (`while player.Parent do`), or keep the thread and cancel it.", ""},
			{"uncleared-entry", "memory", "A table keeps its keys and values in memory for as long as it exists.", "Remove the entry on PlayerRemoving or Destroying.", ""},
			{"growing-list", "memory", "A list that only grows uses more memory and makes every walk over it slower.", "Remove old entries, or keep a fixed number and overwrite the oldest.", ""},
			{"bind-without-unbind", "memory", "Each BindToRenderStep adds a function that runs every frame until it is unbound.", "Call UnbindFromRenderStep before binding again.", ""},
			{"no-finalizer", "memory", "Roblox removed this metamethod.", "Clean up in a method that you call.", ""},

			{"deprecated", "api", "Marked as deprecated in Roblox's API: it gets no fixes, and it may stop working.", "Use the replacement.", ""},
			{"remove-while-walking", "api", "After a removal the next element takes the place of the removed one, and the loop moves past it.", "Walk from the end to the start, or copy the elements to keep.", "lms_solutions sparse-set"},
			{"insert-while-walking", "api", "The order and the end of a walk are not defined when the table grows during it.", "Collect the new elements in another table and add them after the loop.", ""},
			{"filter-copy", "api", "The property returns a copy of the list.", "Call Params:AddToFilter(instance), or assign a new list.", ""},
			{"unprotected-request", "api", "Web and data store calls fail from time to time in every game.", "Wrap the call in pcall and decide what to do when it fails.", ""},
			{"get-then-set", "api", "Two servers can read the same value and overwrite each other.", "Use UpdateAsync, or IncrementAsync for a number.", ""},
			{"update-yields", "api", "Roblox does not allow the function to wait, and can call it several times.", "Do the waiting before UpdateAsync.", ""},
			{"name-as-key", "api", "Only UserId stays the same for an account.", "Use player.UserId in the key.", ""},
			{"save-without-close", "api", "A server that shuts down does not wait for PlayerRemoving handlers to finish.", "Save every player in game:BindToClose and wait for it.", ""},
			{"discarded-result", "api", "The function changes nothing, it only answers.", "Use the value or remove the call.", ""},
			{"endless-loop", "api", "Luau runs one thread at a time, so nothing else can run until the loop waits.", "Add task.wait() or a way out.", ""},

			{"environment-access", "compiler", "The compiler cannot trust any name once the environment can change.", "Remove it. To find the caller, use debug.info.", "lms_compiler"},
			{"builtin-overwritten", "compiler", "The fast paths for builtins only apply to names that the script never writes.", "Give your variable another name.", "lms_compiler"},
			{"global-variable", "compiler", "Globals live in a table, so each use is a lookup, and a typo makes one without an error.", "Declare it with `local`.", "lms_stockfish"},
		};

		//===--------------------------------------------------------------------===//
		// Reading files and their comments
		//===--------------------------------------------------------------------===//

		bool IsSkipped(const std::string &Folder) {
			static const std::set<std::string> Names = {"Packages", "ServerPackages", "DevPackages", "_Index", "node_modules", "roblox_packages", "luau_packages", "__tests__"};
			return Names.count(Folder) > 0 || (Folder.size() > 1 && Folder[0] == '.' && Folder != "..");
		}

		bool IsTest(const std::string &Name) {
			for (const char *Word : {".spec.", ".test.", ".story."})
				if (Name.find(Word) != std::string::npos) return true;
			return false;
		}

		std::string ReadWhole(const fs::path &Path) {
			std::ifstream In(Path, std::ios::binary);
			if (!In) throw std::runtime_error("cannot read " + Path.u8string());
			std::stringstream Buffer;
			Buffer << In.rdbuf();
			return Buffer.str();
		}

		struct Notes {
			std::map<int, std::set<std::string>> Lines;
			std::set<std::string> Whole;

			bool Cover(const Finding &F) const {
				auto Has = [&](const std::set<std::string> &Set) { return Set.count("*") || Set.count(F.Rule->Id); };
				auto It = Lines.find(F.Line);
				return Has(Whole) || (It != Lines.end() && Has(It->second));
			}
		};

		Notes ReadNotes(const std::string &Text) {
			Notes Out;
			std::stringstream In(Text);
			int Line = 0;
			for (std::string Row; std::getline(In, Row);) {
				Line += 1;
				size_t At = Row.find("lms-ignore");
				size_t Dashes = Row.find("--");
				if (At == std::string::npos || Dashes == std::string::npos || Dashes > At) continue;

				std::string Rest = Row.substr(At + 10);
				bool IsWhole = Rest.rfind("-file", 0) == 0;
				if (IsWhole) Rest = Rest.substr(5);
				std::set<std::string> Ids;
				for (char &Letter : Rest)
					if (Letter == ',' || Letter == ':' || Letter == '\r') Letter = ' ';
				std::stringstream Words(Rest);
				for (std::string Word; Words >> Word && FindStaticRule(Word);) Ids.insert(Word);
				if (Ids.empty()) Ids.insert("*");

				if (IsWhole) {
					Out.Whole.insert(Ids.begin(), Ids.end());
				} else {
					bool IsAlone = Row.find_first_not_of(" \t") == Dashes;
					Out.Lines[IsAlone ? Line + 1 : Line].insert(Ids.begin(), Ids.end());
				}
			}
			return Out;
		}

		//===--------------------------------------------------------------------===//
		// Words for the reader
		//===--------------------------------------------------------------------===//

		std::string Format(const char *Pattern, double Number) {
			char Buffer[64];
			std::snprintf(Buffer, sizeof Buffer, Pattern, Number);
			return Buffer;
		}

		std::string TimeText(double Nanoseconds) {
			if (Nanoseconds < 1e3) return Format("%.0f ns", Nanoseconds);
			if (Nanoseconds < 1e6) return Format(Nanoseconds < 1e4 ? "%.1f us" : "%.0f us", Nanoseconds / 1e3);
			return Format(Nanoseconds < 1e8 ? "%.1f ms" : "%.0f ms", Nanoseconds / 1e6);
		}

		std::string RateText(const Heat &Place) {
			switch (Place.From) {
			case Trigger::Frame:
			case Trigger::Timer: return Place.IsHot() ? "every frame" : Place.IsGuarded ? "every few frames" : "on a timer";
			case Trigger::Frequent: return Place.IsGuarded ? "often, but limited" : "many times a second";
			case Trigger::Remote: return "each message";
			case Trigger::Player: return "each player or character";
			case Trigger::Event: return "each event";
			case Trigger::Load: return "once, when the script loads";
			case Trigger::Unknown: break;
			}
			return "each call";
		}

		std::string PlaceText(const Finding &F, double Items) {
			std::string Out = RateText(F.Place);
			if (F.Place.OpenLoops) Out += ", in " + (F.Place.OpenLoops == 1 ? std::string("a loop") : std::to_string(F.Place.OpenLoops) + " nested loops");
			if (F.Nanoseconds > 0) {
				double PerFrame = F.PerSecond() / FrameRate;
				bool IsHot = F.Place.IsHot();
				Out += "; about " + TimeText(IsHot ? PerFrame : F.PerRun()) + (IsHot ? " per frame" : " each time");
				if (F.Place.OpenLoops) Out += Format(" with %.0f items", Items);
				if (IsHot && PerFrame >= FrameNs / 1000) Out += Format(" (%.1f%% of it)", 100 * PerFrame / FrameNs);
			}
			if (!F.Place.Path.empty()) Out += "; from " + F.Place.Path;
			return Out;
		}

		Value TextValue(const std::string &Text) { return Value::makeString(Text); }
	} // namespace

	const std::vector<StaticRule> &StaticRules() { return Rules; }

	const StaticRule *FindStaticRule(const std::string &Id) {
		auto It = std::find_if(Rules.begin(), Rules.end(), [&](const StaticRule &R) { return Id == R.Id; });
		return It == Rules.end() ? nullptr : &*It;
	}

	const char *SeverityName(Severity Level) { return Level == Severity::Error ? "error" : Level == Severity::Warning ? "warning" : "info"; }

	Severity SeverityNamed(const std::string &Name) {
		for (Severity Level : {Severity::Error, Severity::Warning, Severity::Info})
			if (Name == SeverityName(Level)) return Level;
		throw std::runtime_error("no level '" + Name + "': use error, warning or info");
	}

	//===--------------------------------------------------------------------===//
	// Checking
	//===--------------------------------------------------------------------===//

	std::vector<SourceText> ReadSources(const std::string &Path) {
		fs::path Root = fs::u8path(Path);
		if (!fs::exists(Root)) throw std::runtime_error("cannot read " + Path);
		if (!fs::is_directory(Root)) return {{Path, ReadWhole(Root)}};

		std::vector<SourceText> Out;
		for (auto It = fs::recursive_directory_iterator(Root, fs::directory_options::skip_permission_denied); It != fs::recursive_directory_iterator(); ++It) {
			std::string Name = It->path().filename().u8string(), Extension = It->path().extension().u8string();
			if (It->is_directory() && IsSkipped(Name)) It.disable_recursion_pending();
			if (It->is_regular_file() && (Extension == ".luau" || Extension == ".lua") && Name.find(".d.") == std::string::npos && !IsTest(Name))
				Out.push_back({It->path().lexically_relative(Root).generic_u8string(), ReadWhole(It->path())});
		}
		std::sort(Out.begin(), Out.end(), [](const SourceText &A, const SourceText &B) { return A.Path < B.Path; });
		if (Out.empty()) throw std::runtime_error("no .luau or .lua files in " + Path);
		return Out;
	}

	StaticReport CheckStatic(const Model &M, const std::vector<SourceText> &Files, const StaticOptions &Options) {
		StaticReport Report;
		Project P(Files, Options.Items);
		for (int File = 0; File < int(Files.size()); ++File) {
			const Syntax &Code = *P.GetModules()[size_t(File)].Code;
			Report.Files.push_back(Files[size_t(File)].Path);
			Report.Lines += size_t(std::count(Files[size_t(File)].Text.begin(), Files[size_t(File)].Text.end(), '\n'));
			if (Code.failed()) {
				const Luau::ParseError &First = Code.errors().front();
				Report.Unread.push_back(Files[size_t(File)].Path + ":" + std::to_string(First.getLocation().begin.line + 1) + ": " + First.getMessage());
				continue;
			}
			Notes Comments = ReadNotes(Files[size_t(File)].Text);
			std::set<std::tuple<std::string, int, std::string>> Seen;
			for (Finding &F : Inspect(P, M, File, Options.Items)) {
				if (!Options.Only.empty() && !Options.Only.count(F.Rule->Id) && !Options.Only.count(F.Rule->Category)) continue;
				if (Options.Skip.count(F.Rule->Id) || Options.Skip.count(F.Rule->Category)) continue;
				if (!Seen.insert({F.Rule->Id, F.Line, F.Message}).second) continue;
				if (Comments.Cover(F)) Report.Ignored += 1;
				else if (F.Level > Options.Least) Report.Below += 1;
				else Report.Findings.push_back(std::move(F));
			}
		}
		for (const FunctionInfo &F : P.GetFunctions()) {
			if (F.Node < 0) continue;
			Report.Functions += 1;
			if (F.Base.IsHot()) Report.Hot.push_back({F.Name, F.File, int(P.GetModules()[size_t(F.File)].Code->node(F.Node)->location.begin.line) + 1, F.Base});
		}
		std::stable_sort(Report.Findings.begin(), Report.Findings.end(), [](const Finding &A, const Finding &B) {
			return std::make_tuple(A.Level, -A.PerSecond(), A.File, A.Line) < std::make_tuple(B.Level, -B.PerSecond(), B.File, B.Line);
		});
		std::stable_sort(Report.Hot.begin(), Report.Hot.end(), [](const HotFunction &A, const HotFunction &B) { return A.Place.PerSecond() > B.Place.PerSecond(); });
		return Report;
	}

	//===--------------------------------------------------------------------===//
	// Answers
	//===--------------------------------------------------------------------===//

	std::string StaticText(const StaticReport &Report, const StaticOptions &Options) {
		size_t Counts[3] = {};
		for (const Finding &F : Report.Findings) Counts[size_t(F.Level)] += 1;
		std::string Out = std::to_string(Counts[0]) + " errors, " + std::to_string(Counts[1]) + " warnings, " + std::to_string(Counts[2]) + " infos in " + std::to_string(Report.Files.size()) +
			(Report.Files.size() == 1 ? " file, " : " files, ") + std::to_string(Report.Lines) + " lines";
		if (Report.Below) Out += "; " + std::to_string(Report.Below) + " of lower level not shown";
		if (Report.Ignored) Out += "; " + std::to_string(Report.Ignored) + " ignored by comments";
		Out += "\n";
		for (const std::string &Unread : Report.Unread) Out += "cannot read " + Unread + "\n";

		std::vector<const StaticRule *> Used;
		std::map<std::pair<int, const StaticRule *>, size_t> Same;
		size_t Shown = 0, Hidden = 0;
		for (const Finding &F : Report.Findings) {
			if (Shown >= Options.Top || ++Same[{F.File, F.Rule}] > SamePerFile) {
				Hidden += 1;
				continue;
			}
			Shown += 1;
			if (std::find(Used.begin(), Used.end(), F.Rule) == Used.end()) Used.push_back(F.Rule);
			Out += "\n" + Report.Files[size_t(F.File)] + ":" + std::to_string(F.Line) + ":" + std::to_string(F.Column) + " " + SeverityName(F.Level) + " [" + F.Rule->Id + "] " + F.Message + "\n";
			Out += "    " + PlaceText(F, Options.Items) + "\n";
		}
		if (Hidden) Out += "\n" + std::to_string(Hidden) + " more of these: raise `top`, or use JSON for all of them\n";

		if (!Used.empty()) Out += "\nWhat to do\n";
		for (const StaticRule *R : Used) Out += std::string("  ") + R->Id + ": " + R->Why + " " + R->Fix + (*R->Next ? std::string(" See ") + R->Next + "." : "") + "\n";

		if (!Report.Hot.empty()) Out += "\nRuns every frame: " + std::to_string(Report.Hot.size()) + " functions, the candidates for lms_score and lms_stockfish\n";
		for (size_t K = 0; K < std::min(Report.Hot.size(), MostHot); ++K) {
			const HotFunction &F = Report.Hot[K];
			Out += "  " + Report.Files[size_t(F.File)] + ":" + std::to_string(F.Line) + " " + F.Name + (F.Place.Path.empty() ? "" : "  (" + F.Place.Path + ")") + "\n";
		}
		return Out;
	}

	Value StaticJson(const StaticReport &Report, const StaticOptions &Options) {
		Value Out = Value::makeObject();
		Out.set("files", Value::makeNumber(double(Report.Files.size())));
		Out.set("lines", Value::makeNumber(double(Report.Lines)));
		Out.set("functions", Value::makeNumber(double(Report.Functions)));
		Out.set("items", Value::makeNumber(Options.Items));
		Out.set("lower_level", Value::makeNumber(double(Report.Below)));
		Out.set("ignored", Value::makeNumber(double(Report.Ignored)));

		Value &Unread = Out.set("unread", Value::makeArray());
		for (const std::string &Text : Report.Unread) Unread.push(TextValue(Text));

		std::set<const StaticRule *> Used;
		Value &List = Out.set("findings", Value::makeArray());
		for (const Finding &F : Report.Findings) {
			Used.insert(F.Rule);
			Value &Row = List.push(Value::makeObject());
			Row.set("rule", TextValue(F.Rule->Id));
			Row.set("severity", TextValue(SeverityName(F.Level)));
			Row.set("file", TextValue(Report.Files[size_t(F.File)]));
			Row.set("line", Value::makeNumber(F.Line));
			Row.set("column", Value::makeNumber(F.Column));
			Row.set("message", TextValue(F.Message));
			Row.set("runs", TextValue(RateText(F.Place)));
			Row.set("loops", Value::makeNumber(F.Place.OpenLoops));
			if (F.Nanoseconds > 0) Row.set("ns_each_run", Value::makeNumber(F.PerRun()));
			if (F.Nanoseconds > 0 && F.Place.IsHot()) Row.set("frame_percent", Value::makeNumber(100 * F.PerSecond() / FrameRate / FrameNs));
			if (!F.Place.Path.empty()) Row.set("path", TextValue(F.Place.Path));
		}
		Value &Advice = Out.set("rules", Value::makeArray());
		for (const StaticRule &R : Rules) {
			if (!Used.count(&R)) continue;
			Value &Row = Advice.push(Value::makeObject());
			Row.set("rule", TextValue(R.Id));
			Row.set("category", TextValue(R.Category));
			Row.set("why", TextValue(R.Why));
			Row.set("fix", TextValue(R.Fix));
			if (*R.Next) Row.set("next", TextValue(R.Next));
		}
		Value &Hot = Out.set("hot", Value::makeArray());
		for (const HotFunction &F : Report.Hot) {
			Value &Row = Hot.push(Value::makeObject());
			Row.set("name", TextValue(F.Name));
			Row.set("file", TextValue(Report.Files[size_t(F.File)]));
			Row.set("line", Value::makeNumber(F.Line));
			Row.set("path", TextValue(F.Place.Path));
		}
		return Out;
	}
} // namespace lms
