//===--- Bytecode.h - Decoded Luau instructions -----------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include "Luau/Bytecode.h"

#include <cstdint>
#include <string>
#include <vector>

struct Proto;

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
    /// Jump or fast-call skip target pc, or -1.
    int target = -1;
  };

  struct Function {
    const Proto *proto = nullptr;
    std::string name;
    int lineDefined = 0;
    std::vector<Instr> code;
  };

  /// The opcode's name, from the Luau version lms is built with.
  const char *opName(LuauOpcode Op);

  /// The name of builtin function \p Id ("MATH_ABS"), from the Luau version lms is built with, or nullptr for an unused id.
  const char *builtinName(int Id);

  /// The opcode the cost model uses: CALLFB executes as CALL.
  LuauOpcode modelOp(LuauOpcode Op);

  /// FASTCALL, FASTCALL1/2/2K/3: on success they skip to their target, past the fallback CALL.
  bool isBuiltinFastCall(LuauOpcode Op);
  /// Instructions that end a basic block.
  bool isControl(LuauOpcode Op);
  /// Control instructions whose outcome depends on data.
  bool isConditional(LuauOpcode Op);
  bool isLoopBack(LuauOpcode Op);

  /// Decodes every instruction of \p P (aux words folded into their instruction).
  Function decode(const Proto *P);

  /// Number constant at index \p K of \p P, or nullptr if it is not a number.
  const double *numberConstant(const Proto *P, int K);
  /// String constant at index \p K of \p P, or an empty string.
  std::string stringConstant(const Proto *P, int K);

  /// The string constant an instruction names (member, global, method), if any.
  std::string memberName(const Proto *P, const Instr &I);
} // namespace lms