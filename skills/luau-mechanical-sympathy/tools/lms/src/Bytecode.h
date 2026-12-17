#pragma once

//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Luau/Bytecode.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <cstdint>
#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Structs
//===----------------------------------------------------------------------===//

struct Proto;

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	struct Instr {
		int pc = 0;
		LuauOpcode op = LOP_NOP;
		int a = 0;
		int b = 0;
		int c = 0;
		int d = 0;
		uint32_t aux = 0;
		int line = 0;
		int target = -1;
	};
	
	struct Function {
		const Proto *proto = nullptr;
		std::string name;
		int lineDefined = 0;
		std::vector<Instr> code;
	};

	const char *opName(LuauOpcode Op);
	const char *builtinName(int Id);

	LuauOpcode modelOp(LuauOpcode Op);

	bool isBuiltinFastCall(LuauOpcode Op);
	bool isControl(LuauOpcode Op);
	bool isConditional(LuauOpcode Op);
	bool isLoopBack(LuauOpcode Op);

	Function decode(const Proto *P);
	
	const double *numberConstant(const Proto *P, int K);
	
	std::string stringConstant(const Proto *P, int K);
	std::string memberName(const Proto *P, const Instr &I);
} // namespace lms