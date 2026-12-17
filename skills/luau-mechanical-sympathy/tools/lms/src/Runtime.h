#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Bytecode.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

//===----------------------------------------------------------------------===//
// Structs
//===----------------------------------------------------------------------===//

struct lua_State;

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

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

	enum class StringWork {
		Piece,
		Byte,
		Block,
		Number,
		Fraction,
		Format,
		FormatNumber,
		FormatInteger,
		FormatFloat,
		Join,
		JoinNumber,
		Copy,
		Count
	};
	constexpr size_t kStringWorkCount = size_t(StringWork::Count);
	const char *stringWorkName(StringWork W);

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
	using SiteTable = std::vector<Site>;

	struct RuntimeOptions {
		int optimizationLevel = 2;
		bool roblox = true;
		double maxSeconds = 0.0;
		size_t maxBytes = 0;
		bool capture = false;
	};

	struct Leaf {
		std::string path;
		std::string value;
		double number = 0;
		bool isNumber = false;
		bool isFixed = false;
	};

	struct LoadedModule {
		std::string path;
		std::string name;
		std::vector<std::string> lines;
	};
	constexpr int kModuleLineStride = 1000000;

	std::string compilerRemarks(std::string_view Source, const RuntimeOptions &Options);

	class Runtime {
	public:
		Runtime(RuntimeOptions Options, std::string_view MockSource);
		~Runtime();

		Runtime(const Runtime &) = delete;
		Runtime &operator=(const Runtime &) = delete;

		static void *allocate(void *Ud, void *Ptr, size_t OldSize, size_t NewSize);

		void load(std::string_view Source, const std::string &ChunkName);
		const std::vector<Function> &functions() const { return Functions; }
		const std::vector<LoadedModule> &modules() const { return Modules; }

		std::unordered_map<const Proto *, SiteTable> run();
		std::map<std::string, std::vector<Leaf>> state(size_t Limit);

		void execute();

		double benchmark(int Arg, int Trials);
		int requireModule(lua_State *Caller, const std::string &Path);
		void printed(std::vector<Leaf> Values);

	private:
		void findTopLocals(const std::string &Source, const Proto *P);

		RuntimeOptions Options;
		
		struct Memory {
			size_t used = 0;
			size_t limit = 0;
		} Heap;
		
		lua_State *L = nullptr;
		lua_State *Thread = nullptr;
		
		int BenchRef = -1;
		int LocalsRef = -1;
		
		std::set<std::string> TopLocals;
		std::string Folded;
		std::vector<int> TopOrder;
		std::vector<Leaf> Printed;
		size_t PrintCalls = 0;
		std::vector<Function> Functions;
		std::vector<LoadedModule> Modules;
	};
}