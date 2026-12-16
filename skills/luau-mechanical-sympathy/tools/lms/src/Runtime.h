//===--- Runtime.h - Luau VM host and execution tracer ----------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
// Compiles a file, loads it into a sandboxed Luau VM (optionally with the Roblox API mock) and runs it in single-step mode, recording per bytecode instruction what the cost model needs.
//===----------------------------------------------------------------------===//

#pragma once

#include "Bytecode.h"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace lms {
	enum class Event {
		IndexTable,
		IndexFunction,
		KeyMiss,
		VectorMember,
		LengthString,
		ApiGet,
		ApiSet,
		ApiCall,
		ApiArith,
		MockCall,
		CFrameGet,
		ApiArithVector,
		Count
			};

	constexpr size_t kEventCount = size_t(Event::Count);

	const char *eventName(Event E);

	/// The work of building strings, each with a cost of its own in the model ("strings" in model.json). Luau copies the pieces, hashes the result and looks it up among the interned strings.
	enum class StringWork {
		/// Pieces of a CONCAT.
		Piece,
		/// Bytes hashed one at a time: a whole string under 32 bytes, the last 20 to 31 of a longer one.
		Byte,
		/// 12-byte blocks hashed at once, in strings of 32 bytes or more.
		Block,
		/// Numbers a CONCAT converts to strings, which are hashed and looked up too.
		Number,
		/// The extra for a converted number that is not an integer, anywhere.
		Fraction,
		/// string.format calls, which string interpolation compiles to, the numbers they insert as they are, and the values they print: %f, %e and %g apart from %d, %x and the rest, which are much cheaper.
		Format,
		FormatNumber,
		FormatInteger,
		FormatFloat,
		/// table.concat calls, and the numbers among the elements.
		Join,
		JoinNumber,
		/// Strings either function copies to its buffer: inserted strings, elements and separators.
		Copy,
		Count
	};

	constexpr size_t kStringWorkCount = size_t(StringWork::Count);

	const char *stringWorkName(StringWork W);

	/// What one bytecode instruction did during the run.
	struct Site {
		double count = 0;
		double taken = 0;
		double mispredicted = 0;
		double subnormal = 0;
		double slowPath = 0;
		double allocBytes = 0;
		double allocBlocks = 0;
		double cCalls = 0;
		double hashNumericKeys = 0;
		std::array<double, kEventCount> events{};
		std::array<double, kStringWorkCount> strings{};
		std::string callee;

		double event(Event E) const { return events[size_t(E)]; }
		double work(StringWork W) const { return strings[size_t(W)]; }
	};

	/// Sites indexed by pc (only instruction-start pcs are used).
	using SiteTable = std::vector<Site>;

	struct RuntimeOptions {
		int optimizationLevel = 2;
		bool roblox = true;
		/// Limits for code nobody has looked at (the MCP server): run() stops with an error past either. 0 for none.
		double maxSeconds = 0.0;
		size_t maxBytes = 0;
		/// Keeps what the run leaves behind, for state(): the locals of the main chunk, its results and what it printed. Random numbers and os.clock then repeat from run to run.
		bool capture = false;
	};

	/// One value of the state a run left behind.
	struct Leaf {
		/// Where it is: "positions[3].X", "print 2", "print 3 value 2", "result 1".
		std::string path;
		std::string value;
		double number = 0;
		bool isNumber = false;
		/// Known without running the code: a constant, or that a local holds a function.
		bool isFixed = false;
	};

	/// A module loaded by require("./Name"). Its instructions carry line numbers shifted by index * kModuleLineStride, so reports can tell them apart.
	struct LoadedModule {
		std::string path;
		std::string name;
		std::vector<std::string> lines;
	};

	constexpr int kModuleLineStride = 1000000;

	/// The source annotated with the compiler's remarks (inlining, unrolling, builtins).
	std::string compilerRemarks(std::string_view Source, const RuntimeOptions &Options);

	class Runtime {
	public:
		Runtime(RuntimeOptions Options, std::string_view MockSource);
		~Runtime();

		Runtime(const Runtime &) = delete;
		Runtime &operator=(const Runtime &) = delete;

		/// The allocator of the VM; \p Ud is the Heap.
		static void *allocate(void *Ud, void *Ptr, size_t OldSize, size_t NewSize);

		/// Compiles and loads \p Source. Throws std::runtime_error on errors.
		void load(std::string_view Source, const std::string &ChunkName);

		/// Every function of the loaded chunk, main chunk first.
		const std::vector<Function> &functions() const { return Functions; }

		/// Modules the run loaded with require, in load order.
		const std::vector<LoadedModule> &modules() const { return Modules; }

		/// Runs the main chunk and returns the sites of every user function.
		std::unordered_map<const Proto *, SiteTable> run();

		/// The state the captured run left behind: "print" has the printed lines, "result" what the chunk returned, and every other key is a local of the main chunk or a global it wrote. Follows tables, vectors and mocked Instances, at most \p Limit values for each key.
		std::map<std::string, std::vector<Leaf>> state(size_t Limit);

		/// Runs the main chunk without tracing. Throws std::runtime_error on errors.
		void execute();

		/// Times the function the main chunk returns, untraced: the fastest of \p Trials calls with argument \p Arg, in seconds. The first call runs the main chunk.
		double benchmark(int Arg, int Trials);

		/// Loads the module at \p Path (once) and pushes its result. Used by require.
		int requireModule(lua_State *Caller, const std::string &Path);

		/// Records one call of print.
		void printed(std::vector<Leaf> Values);

	private:
		void findTopLocals(const std::string &Source, const Proto *P);

		RuntimeOptions Options;
		/// What the VM holds, and Options.maxBytes.
		struct Memory {
			size_t used = 0;
			size_t limit = 0;
		} Heap;
		lua_State *L = nullptr;
		lua_State *Thread = nullptr;
		int BenchRef = -1;
		int LocalsRef = -1;
		/// The locals declared at the top of the main chunk.
		std::set<std::string> TopLocals;
		/// Declares again those that the compiler folded into constants, which have no register to read.
		std::string Folded;
		/// Those locals as indices in the debug names of the main chunk, in the order in which their lives end: the compiler gives the register of a dead local to another one.
		std::vector<int> TopOrder;
		std::vector<Leaf> Printed;
		size_t PrintCalls = 0;
		std::vector<Function> Functions;
		std::vector<LoadedModule> Modules;
	};
} // namespace lms