//===--- Bytecode.cpp - Decoded Luau instructions ---------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Bytecode.h"

#include "Luau/BytecodeUtils.h"

#include "ldebug.h"
#include "lobject.h"

namespace lms {
  namespace {
    constexpr const char *kOpNames[] = {
        "NOP",         "BREAK",       "LOADNIL",    "LOADB",       "LOADN",          "LOADK",       "MOVE",
        "GETGLOBAL",   "SETGLOBAL",   "GETUPVAL",   "SETUPVAL",    "CLOSEUPVALS",    "GETIMPORT",   "GETTABLE",
        "SETTABLE",    "GETTABLEKS",  "SETTABLEKS", "GETTABLEN",   "SETTABLEN",      "NEWCLOSURE",  "NAMECALL",
        "CALL",        "RETURN",      "JUMP",       "JUMPBACK",    "JUMPIF",         "JUMPIFNOT",   "JUMPIFEQ",
        "JUMPIFLE",    "JUMPIFLT",    "JUMPIFNOTEQ", "JUMPIFNOTLE", "JUMPIFNOTLT",   "ADD",         "SUB",
        "MUL",         "DIV",         "MOD",        "POW",         "ADDK",           "SUBK",        "MULK",
        "DIVK",        "MODK",        "POWK",       "AND",         "OR",             "ANDK",        "ORK",
        "CONCAT",      "NOT",         "MINUS",      "LENGTH",      "NEWTABLE",       "DUPTABLE",    "SETLIST",
        "FORNPREP",    "FORNLOOP",    "FORGLOOP",   "FORGPREP_INEXT", "FASTCALL3",   "FORGPREP_NEXT", "NATIVECALL",
        "GETVARARGS",  "DUPCLOSURE",  "PREPVARARGS", "LOADKX",     "JUMPX",          "FASTCALL",    "COVERAGE",
        "CAPTURE",     "SUBRK",       "DIVRK",      "FASTCALL1",   "FASTCALL2",      "FASTCALL2K",  "FORGPREP",
        "JUMPXEQKNIL", "JUMPXEQKB",   "JUMPXEQKN",  "JUMPXEQKS",   "IDIV",           "IDIVK",       "GETUDATAKS",
        "SETUDATAKS",  "NAMECALLUDATA", "NEWCLASSMEMBER", "CALLFB", "CMPPROTO",     "FASTPCALL",   "NEWCLASS",
        "CONSTRUCT",   "FINCONSTRUCT", "GETPRIVATEFIELD", "SETPRIVATEFIELD"};

    constexpr size_t kOpNameCount = sizeof(kOpNames) / sizeof(kOpNames[0]);
    static_assert(kOpNameCount == LOP__COUNT, "opcode names out of step with the Luau version");
  } // namespace

  const char *opName(LuauOpcode Op) { return size_t(Op) < kOpNameCount ? kOpNames[Op] : "?"; }

  LuauOpcode modelOp(LuauOpcode Op) { return Op == LOP_CALLFB ? LOP_CALL : Op; }
  bool isBuiltinFastCall(LuauOpcode Op) {
    switch (Op) {
    case LOP_FASTCALL:
    case LOP_FASTCALL1:
    case LOP_FASTCALL2:
    case LOP_FASTCALL2K:
    case LOP_FASTCALL3:
      return true;
    default:
      return false;
    }
  }

  bool isControl(LuauOpcode Op) {
    switch (Op) {
    case LOP_JUMP:
    case LOP_JUMPBACK:
    case LOP_JUMPX:
    case LOP_FORNPREP:
    case LOP_FORNLOOP:
    case LOP_FORGPREP:
    case LOP_FORGPREP_INEXT:
    case LOP_FORGPREP_NEXT:
    case LOP_FORGLOOP:
    case LOP_RETURN:
      return true;
    default:
      return isConditional(Op);
    }
  }

  bool isConditional(LuauOpcode Op) {
    switch (Op) {
    case LOP_JUMPIF:
    case LOP_JUMPIFNOT:
    case LOP_JUMPIFEQ:
    case LOP_JUMPIFLE:
    case LOP_JUMPIFLT:
    case LOP_JUMPIFNOTEQ:
    case LOP_JUMPIFNOTLE:
    case LOP_JUMPIFNOTLT:
    case LOP_JUMPXEQKNIL:
    case LOP_JUMPXEQKB:
    case LOP_JUMPXEQKN:
    case LOP_JUMPXEQKS:
    case LOP_FORNLOOP:
    case LOP_FORGLOOP:
      return true;
    default:
      return false;
    }
  }

  bool isLoopBack(LuauOpcode Op) { return Luau::isLoopJump(Op); }

  Function decode(const Proto *P) {
    Function F;
    F.proto = P;
    F.name = P->debugname ? getstr(P->debugname) : "";
    F.lineDefined = P->linedefined;
    for (int Pc = 0; Pc < P->sizecode;) {
      Instruction Insn = P->code[Pc];
      Instr I;
      I.pc = Pc;
      I.op = LuauOpcode(LUAU_INSN_OP(Insn));
      I.a = LUAU_INSN_A(Insn);
      I.b = LUAU_INSN_B(Insn);
      I.c = LUAU_INSN_C(Insn);
      I.d = LUAU_INSN_D(Insn);
      int Length = Luau::getOpLength(I.op);
      I.aux = Length > 1 && Pc + 1 < P->sizecode ? P->code[Pc + 1] : 0;
      I.line = luaG_getline(const_cast<Proto *>(P), Pc);
      I.target = Luau::getJumpTarget(Insn, uint32_t(Pc));
      F.code.push_back(I);
      Pc += Length;
    }
    return F;
  }

  const double *numberConstant(const Proto *P, int K) {
    if (K < 0 || K >= P->sizek || !ttisnumber(&P->k[K]))
      return nullptr;
    return &P->k[K].value.n;
  }

  std::string stringConstant(const Proto *P, int K) {
    if (K < 0 || K >= P->sizek || !ttisstring(&P->k[K]))
      return {};
    return getstr(tsvalue(&P->k[K]));
  }

  std::string memberName(const Proto *P, const Instr &I) {
    switch (I.op) {
    case LOP_GETTABLEKS:
    case LOP_SETTABLEKS:
    case LOP_NAMECALL:
    case LOP_GETGLOBAL:
    case LOP_SETGLOBAL:
      return stringConstant(P, int(I.aux));
    case LOP_LOADK:
      return stringConstant(P, I.d);
    case LOP_LOADKX:
      return stringConstant(P, int(I.aux));
    default:
      return {};
    }
  }
} // namespace lms