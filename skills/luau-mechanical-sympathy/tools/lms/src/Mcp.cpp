//===--- Mcp.cpp - lms as an MCP server -------------------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// The protocol: tools (McpTools.cpp), resources (the solutions and the reference files, to read without a call) and prompts (ways of working the user can start).
//===----------------------------------------------------------------------===//

#include "Mcp.h"

#include "Json.h"
#include "McpTools.h"
#include "Provenance.h"
#include "Solutions.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace lms {
	namespace {
		using json::Value;

		/// The revision without a handshake: every request names its version in _meta.
		constexpr const char *kModernVersion = "2026-07-28";
		/// Revisions that open with `initialize`, newest first. The server offers the same in all of them.
		constexpr const char *kLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
		constexpr const char *kVersionKey = "io.modelcontextprotocol/protocolVersion";
		constexpr const char *kServerInfoKey = "io.modelcontextprotocol/serverInfo";

		constexpr const char *kInstructions =
			"Measured costs of Luau code in Roblox, for code that runs every frame or over large data. "
			"Use `lms_score` to see what each line of a function costs and how often it runs, `lms_compare` before claiming that one version is faster, "
			"`lms_stockfish` to search for a faster version of a function (it tries many small rewrites, and keeps those that cost less and leave the same results), "
			"`lms_try` to price many ways to write one thing in a single call, "
			"`lms_compiler` to see what Luau inlined, unrolled or turned into a builtin, `lms_solutions` for short tested functions to copy (spatial grid, springs, priority queue, "
			"sparse set, network snapshots, grass), and `lms_reference` for measured facts about the VM, the engine API, data layout and frame budgets. "
			"The solutions and the reference files are also resources (lms://solutions/ID, lms://reference/TOPIC).\n\n"
			"How to work: find out how often the code runs and on how much data (a 60 Hz frame is 16.7 ms); question the design and the amount of work before the instructions; "
			"look for a solution; write the candidates and compare them with the same `run`; leave the small rewrites to `lms_stockfish`, then review each change and what it assumes. "
			"A TIE means: keep the more readable version. "
			"Costs are predicted for the interpreter, from measurements in Roblox Studio; engine calls run against a mock with measured prices. "
			"Confirm close calls in Studio.";

		struct RpcError {
			int code;
			std::string message;
			Value data;
		};

		/// JSON text must be UTF-8 and a source file may not be: every byte outside a valid sequence becomes '?'.
		void makeUtf8(std::string &S) {
			for (size_t I = 0; I < S.size();) {
				unsigned char C = static_cast<unsigned char>(S[I]);
				size_t Length = C < 0x80 ? 1 : C >= 0xC2 && C < 0xE0 ? 2 : C >= 0xE0 && C < 0xF0 ? 3 : C >= 0xF0 && C < 0xF5 ? 4 : 0;
				bool Valid = Length > 0 && I + Length <= S.size();
				for (size_t K = 1; Valid && K < Length; ++K)
					Valid = (static_cast<unsigned char>(S[I + K]) & 0xC0) == 0x80;
				if (!Valid)
					S[I] = '?';
				I += Valid ? Length : 1;
			}
		}

		Value object(std::initializer_list<std::pair<const char *, Value>> Members) {
			Value Out = Value::makeObject();
			for (const auto &[Key, Member] : Members)
				Out.set(Key, Member);
			return Out;
		}

		Value text(std::string S) { return Value::makeString(std::move(S)); }

		/// The string member \p Key of \p Params, or "".
		std::string param(const Value &Params, std::string_view Key) {
			const Value *V = Params.find(Key);
			return V ? V->string : std::string();
		}

		//===----------------------------------------------------------------------===//
		// Resources
		//===----------------------------------------------------------------------===//

		constexpr std::string_view kReferenceUri = "lms://reference/", kSolutionUri = "lms://solutions/";

		Value resource(const std::string &Uri, const std::string &Name, const std::string &Title, const std::string &Description) {
			return object({{"uri", text(Uri)}, {"name", text(Name)}, {"title", text(Title)}, {"description", text(Description)}, {"mimeType", text("text/markdown")}});
		}

		/// The title of a Markdown document and the names of its sections.
		std::pair<std::string, std::string> outline(const std::string &Document) {
			std::string Title, Sections;
			for (size_t At = 0; At < Document.size();) {
				size_t End = std::min(Document.find('\n', At), Document.size());
				std::string Line = Document.substr(At, End - At);
				if (Title.empty() && Line.rfind("# ", 0) == 0)
					Title = Line.substr(2);
				if (Line.rfind("## ", 0) == 0)
					Sections += (Sections.empty() ? "" : "; ") + Line.substr(3);
				At = End + 1;
			}
			return {Title, Sections};
		}

		Value resourceList() {
			Value Out = Value::makeArray();
			for (const auto &[Topic, File] : referenceFiles()) {
				auto [Title, Sections] = outline(referenceText(File));
				Out.push(resource(std::string(kReferenceUri) + Topic, Topic, Title, Sections));
			}
			for (const SolutionEntry &S : findSolutions({}))
				Out.push(resource(std::string(kSolutionUri) + S.id, S.id, S.title, S.summary));
			return Out;
		}

		std::string readResource(const std::string &Uri) {
			if (Uri.rfind(kReferenceUri, 0) == 0) {
				auto Files = referenceFiles();
				if (auto It = Files.find(Uri.substr(kReferenceUri.size())); It != Files.end())
					return referenceText(It->second);
			}
			if (Uri.rfind(kSolutionUri, 0) == 0)
				for (const SolutionEntry &S : findSolutions({}))
					if (S.id == Uri.substr(kSolutionUri.size()))
						return solutionText(S.id, "");
			throw RpcError{-32602, "Resource not found", object({{"uri", text(Uri)}})};
		}

		//===----------------------------------------------------------------------===//
		// Prompts
		//===----------------------------------------------------------------------===//

		struct Prompt {
			const char *name;
			const char *title;
			const char *description;
			/// The required argument, and what it is.
			const char *subject;
			const char *subjectIs;
			/// {subject} and {context} stand for the arguments.
			const char *body;
		};

		constexpr const char *kContextIs = "How often it runs and on how much data, such as \"every frame, 5000 parts\".";

		constexpr Prompt kPrompts[] = {
			{"optimize", "Make code faster", "Find out whether code is worth making faster, compare designs, and prove the gain.", "target", "The code, or the file or function that holds it.",
				R"(Make this faster: {subject}

How often it runs and on how much data: {context}

Work in this order, and show the numbers of each step.
1. Read the whole hot path and its callers. Write down how many times it runs per frame and on how many items.
2. Run `lms_score` on it, with a `run` that looks like the real data. Multiply the cost per call by the calls per frame. If that is under 1% of a frame, say so and stop.
3. Before touching any line, list at least two other designs that produce the same result: work only on what changed, run less often, invert the query, change the data layout, use a batch engine API. Search `lms_solutions` for one that exists. Estimate each.
4. Write the best candidates and run `lms_compare` with the same `run`. Keep a change only when the verdict is not a TIE.
5. Run `lms_stockfish` on the winner with the same `run`. Review what it changed: check every assumption against the real callers and drop the changes that do not hold or are not worth the reading. Pass your own ideas for a line as `alternatives`.
6. Look at every line of the result once more in `lms_score`: say what each expensive line pays for, and whether it can be moved out of the loop, done once, or dropped.

Finish with the code, its cost before and after per frame, and what still needs to be confirmed in Studio.)"},
			{"line_costs", "Explain the cost of each line", "Walk through code line by line: what each line costs, why, and what it pays for.", "target", "The code, or the file or function that holds it.",
				R"(Explain what each line of this code costs: {subject}

How often it runs and on how much data: {context}

Before running anything, write your own guess of the three most expensive lines. Then run `lms_score` with a `run` that looks like the real data, and `lms_compiler` to see what was inlined or turned into a builtin.

Go through the lines that hold most of the time, from the most expensive. For each one, say what the VM does there (table reads, calls, allocation, engine calls, branches), how many times it runs, and why it costs what it costs, with `lms_reference` for the measured price of an operation. Say where your guess was wrong and why. Do not rewrite the code; end with the one or two changes that would matter, or say that none would.)"},
			{"design", "Design a system within a budget", "Choose the design of a system that will run every frame, before writing it.", "problem", "What the system has to do.",
				R"(Design this for Roblox before writing it: {subject}

How often it runs and on how much data: {context}

1. Write down exactly what it must produce each frame, how many items it handles, and the time it may take (a 60 Hz frame is 16.7 ms, and scripts usually get a few of them).
2. Read `lms_reference` topic "optimizing", and the topics close to the problem (spatial, simulation, data, roblox, time, encoding).
3. Search `lms_solutions`. If one fits, start from it and say what changes.
4. List at least three designs that differ in what work is done, not in how lines are written. For each, estimate the cost per frame: items times the price of the operations, from `lms_reference`.
5. Prototype the inner loop of the best two and run `lms_compare` with data of the real size.

Finish with the chosen design, its cost per frame at the expected size and at ten times that size, what breaks first, and the code of its inner loop.)"},
			{"review", "Review code for performance", "Review code that runs often, and report only what the numbers support.", "target", "The code, the files or the change to review.",
				R"(Review the performance of this: {subject}

How often it runs and on how much data: {context}

Find the code that runs every frame or over many items, and leave the rest alone. Run `lms_score` on each hot function with a `run` that looks like the real data. For anything you would change, write the change and run `lms_compare` on both versions.

Report the one or two changes that matter, each with its measured gain per frame, the line, and the new code. Do not list micro-optimizations that the comparison calls a TIE. If nothing is worth changing, say that plainly and give the cost per frame that shows it.)"},
		};

		Value promptList() {
			Value Out = Value::makeArray();
			for (const Prompt &P : kPrompts) {
				Value Arguments = Value::makeArray();
				Arguments.push(object({{"name", text(P.subject)}, {"description", text(P.subjectIs)}, {"required", Value::makeBool(true)}}));
				Arguments.push(object({{"name", text("context")}, {"description", text(kContextIs)}, {"required", Value::makeBool(false)}}));
				Out.push(object({{"name", text(P.name)}, {"title", text(P.title)}, {"description", text(P.description)}, {"arguments", Arguments}}));
			}
			return Out;
		}

		Value getPrompt(const Value &Params) {
			const Value *Arguments = Params.find("arguments");
			for (const Prompt &P : kPrompts) {
				if (param(Params, "name") != P.name)
					continue;
				std::string Subject = Arguments ? param(*Arguments, P.subject) : "", Context = Arguments ? param(*Arguments, "context") : "";
				if (Subject.empty())
					throw RpcError{-32602, std::string("missing argument ") + P.subject, Value()};
				if (Context.empty())
					Context = "not given. Find it in the code that calls it, and ask if that does not tell.";
				std::string Body = P.body;
				// The context first: it comes after the subject, so what the user wrote is never searched.
				Body.replace(Body.find("{context}"), 9, Context);
				Body.replace(Body.find("{subject}"), 9, Subject);
				Value Messages = Value::makeArray();
				Messages.push(object({{"role", text("user")}, {"content", object({{"type", text("text")}, {"text", text(Body)}})}}));
				return object({{"description", text(P.description)}, {"messages", Messages}});
			}
			throw RpcError{-32602, "unknown prompt " + param(Params, "name"), Value()};
		}

		//===----------------------------------------------------------------------===//
		// Protocol
		//===----------------------------------------------------------------------===//

		Value serverInfo() {
			return object({{"name", text("luau-mechanical-sympathy")}, {"title", text("Luau mechanical sympathy")}, {"version", text(kLmsVersion)}});
		}

		Value supportedVersions() {
			Value Out = Value::makeArray();
			Out.push(text(kModernVersion));
			return Out;
		}

		Value runTool(const Value &Params) {
			std::string Name = param(Params, "name");
			const Value *Arguments = Params.find("arguments");
			if (!hasTool(Name))
				throw RpcError{-32602, "unknown tool " + Name, Value()};
			ToolResult Reply;
			bool IsError = false;
			try {
				Reply = callTool(Name, Arguments && Arguments->isObject() ? *Arguments : Value::makeObject());
			} catch (const std::exception &E) {
				Reply.text = E.what();
				IsError = true;
			}
			Value Content = Value::makeArray();
			Content.push(object({{"type", text("text")}, {"text", text(Reply.text)}}));
			Value Out = object({{"content", Content}, {"isError", Value::makeBool(IsError)}});
			if (Reply.data.kind != Value::Kind::Null)
				Out.set("structuredContent", Reply.data);
			return Out;
		}

		Value handle(const std::string &Method, const Value &Params) {
			const Value *Meta = Params.find("_meta");
			const Value *Version = Meta ? Meta->find(kVersionKey) : nullptr;
			if (Version && Version->string != kModernVersion)
				throw RpcError{-32022, "Unsupported protocol version", object({{"supported", supportedVersions()}, {"requested", *Version}})};
			Value Capabilities = object({{"tools", Value::makeObject()}, {"resources", Value::makeObject()}, {"prompts", Value::makeObject()}});

			if (Method == "initialize") {
				std::string Chosen = kLegacyVersions[0];
				for (const char *V : kLegacyVersions)
					if (param(Params, "protocolVersion") == V)
						Chosen = V;
				return object({{"protocolVersion", text(Chosen)}, {"capabilities", Capabilities}, {"serverInfo", serverInfo()}, {"instructions", text(kInstructions)}});
			}
			if (Method == "ping")
				return Value::makeObject();

			Value Result;
			bool Cacheable = true;
			if (Method == "server/discover") {
				Result = object({{"supportedVersions", supportedVersions()}, {"capabilities", Capabilities}, {"instructions", text(kInstructions)}});
			} else if (Method == "tools/list") {
				Result = object({{"tools", toolList()}});
			} else if (Method == "resources/list") {
				Result = object({{"resources", resourceList()}});
			} else if (Method == "resources/templates/list") {
				Result = object({{"resourceTemplates", Value::makeArray()}});
			} else if (Method == "resources/read") {
				std::string Uri = param(Params, "uri");
				Value Contents = Value::makeArray();
				Contents.push(object({{"uri", text(Uri)}, {"mimeType", text("text/markdown")}, {"text", text(readResource(Uri))}}));
				Result = object({{"contents", Contents}});
			} else if (Method == "prompts/list") {
				Result = object({{"prompts", promptList()}});
			} else {
				Cacheable = false;
				if (Method == "prompts/get")
					Result = getPrompt(Params);
				else if (Method == "tools/call")
					Result = runTool(Params);
				else
					throw RpcError{-32601, "method not found: " + Method, Value()};
			}
			if (Version || Method == "server/discover") {
				Result.set("resultType", text("complete"));
				Result.set("_meta", object({{kServerInfoKey, serverInfo()}}));
				if (Cacheable) {
					Result.set("ttlMs", Value::makeNumber(3600000));
					Result.set("cacheScope", text("public"));
				}
			}
			return Result;
		}

		/// The answer to one line of input, or "" when it needs none (a notification).
		std::string answer(const std::string &Line) {
			Value Id, Outcome;
			const char *Key = "result";
			try {
				Value Message;
				try {
					Message = json::parse(Line);
				} catch (const std::exception &E) {
					throw RpcError{-32700, std::string("parse error: ") + E.what(), Value()};
				}
				const Value *Method = Message.find("method"), *Sender = Message.find("id"), *Params = Message.find("params");
				if (!Message.isObject() || !Method || Method->kind != Value::Kind::String)
					throw RpcError{-32600, "invalid request", Value()};
				if (!Sender)
					return "";
				Id = *Sender;
				Outcome = handle(Method->string, Params && Params->isObject() ? *Params : Value::makeObject());
			} catch (const RpcError &E) {
				Key = "error";
				Outcome = object({{"code", Value::makeNumber(E.code)}, {"message", text(E.message)}});
				if (E.data.kind != Value::Kind::Null)
					Outcome.set("data", E.data);
			} catch (const std::exception &E) {
				Key = "error";
				Outcome = object({{"code", Value::makeNumber(-32603)}, {"message", text(E.what())}});
			}
			std::string Reply = json::dump(object({{"jsonrpc", text("2.0")}, {"id", Id}, {Key, Outcome}}));
			makeUtf8(Reply);
			return Reply;
		}
	} // namespace

	int runMcp() {
#ifdef _WIN32
		_setmode(_fileno(stdin), _O_BINARY);
		_setmode(_fileno(stdout), _O_BINARY);
#endif
		for (std::string Line; std::getline(std::cin, Line);) {
			if (!Line.empty() && Line.back() == '\r')
				Line.pop_back();
			std::string Reply = Line.empty() ? "" : answer(Line);
			if (Reply.empty())
				continue;
			Reply += '\n';
			std::fwrite(Reply.data(), 1, Reply.size(), stdout);
			std::fflush(stdout);
		}
		return 0;
	}
} // namespace lms
