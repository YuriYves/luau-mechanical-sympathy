//===--- Simulator.cpp - Dispatch/latency simulator for VM code -*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Simulator.h"

#include <algorithm>
#include <map>
#include <tuple>

namespace lms {
  namespace {
    constexpr int kRegisterCount = 256;

    bool isArith(LuauOpcode Op) {
      switch (Op) {
      case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW: case LOP_IDIV:
        return true;
      default:
        return false;
      }
    }

    bool isArithK(LuauOpcode Op) {
      switch (Op) {
      case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK:
        return true;
      default:
        return false;
      }
    }

    bool usesDivider(LuauOpcode Op) {
      switch (Op) {
      case LOP_DIV: case LOP_DIVK: case LOP_MOD: case LOP_MODK: case LOP_IDIV: case LOP_IDIVK: case LOP_DIVRK:
        return true;
      default:
        return false;
      }
    }

    /// Writes a TValue as payload + tag (two stores): a whole read right after cannot be store-forwarded.
    bool writesSplit(LuauOpcode Op) {
      if (isArith(Op) || isArithK(Op) || isBuiltinFastCall(Op))
        return true;
      switch (Op) {
      case LOP_SUBRK: case LOP_DIVRK: case LOP_LOADN: case LOP_LOADB: case LOP_LOADNIL: case LOP_MINUS:
      case LOP_NOT: case LOP_LENGTH: case LOP_NEWTABLE: case LOP_DUPTABLE: case LOP_NEWCLOSURE:
      case LOP_DUPCLOSURE: case LOP_CONCAT:
        return true;
      default:
        return false;
      }
    }

    bool isLoad(LuauOpcode Op) {
      switch (Op) {
      case LOP_LOADN: case LOP_LOADK: case LOP_LOADB: case LOP_LOADNIL: case LOP_LOADKX: case LOP_GETIMPORT:
      case LOP_GETUPVAL: case LOP_GETGLOBAL: case LOP_NEWTABLE: case LOP_DUPTABLE: case LOP_NEWCLOSURE:
      case LOP_DUPCLOSURE:
        return true;
      default:
        return false;
      }
    }

    /// Table slots get ids above the register file, one per (table register, key).
    class SlotIds {
    public:
      int get(int TableReg, int Kind, int Key) {
        auto [It, Inserted] = Ids.try_emplace(std::make_tuple(TableReg, Kind, Key), Next);
        if (Inserted)
          ++Next;
        return It->second;
      }

    private:
      std::map<std::tuple<int, int, int>, int> Ids;
      int Next = kRegisterCount;
    };

    enum SlotKind { SlotNumber, SlotConstant, SlotAny };

    void range(std::vector<int> &Out, int First, int Count) {
      for (int I = 0; I < Count; ++I)
        Out.push_back(First + I);
    }

    void dependencies(const Instr &I, SlotIds &Slots, Step &S) {
      LuauOpcode Op = modelOp(I.op);
      auto &Src = S.sources;
      auto &Dst = S.destinations;
      switch (Op) {
      case LOP_MOVE: case LOP_MINUS: case LOP_NOT: case LOP_LENGTH:
        Src = {I.b};
        Dst = {I.a};
        return;
      case LOP_SUBRK: case LOP_DIVRK:
        Src = {I.c};
        Dst = {I.a};
        return;
      case LOP_GETTABLEN:
        Src = {I.b, Slots.get(I.b, SlotNumber, I.c)};
        Dst = {I.a};
        return;
      case LOP_GETTABLEKS:
        Src = {I.b, Slots.get(I.b, SlotConstant, int(I.aux))};
        Dst = {I.a};
        return;
      case LOP_GETTABLE:
        Src = {I.b, I.c, Slots.get(I.b, SlotAny, 0)};
        Dst = {I.a};
        return;
      case LOP_SETTABLEN:
        Src = {I.a, I.b};
        Dst = {Slots.get(I.b, SlotNumber, I.c)};
        return;
      case LOP_SETTABLEKS:
        Src = {I.a, I.b};
        Dst = {Slots.get(I.b, SlotConstant, int(I.aux))};
        return;
      case LOP_SETTABLE:
        Src = {I.a, I.b, I.c};
        Dst = {Slots.get(I.b, SlotAny, 0)};
        return;
      case LOP_JUMPIFEQ: case LOP_JUMPIFLE: case LOP_JUMPIFLT: case LOP_JUMPIFNOTEQ: case LOP_JUMPIFNOTLE:
      case LOP_JUMPIFNOTLT:
        Src = {I.a, int(I.aux)};
        return;
      case LOP_JUMPIF: case LOP_JUMPIFNOT: case LOP_JUMPXEQKNIL: case LOP_JUMPXEQKB: case LOP_JUMPXEQKN:
      case LOP_JUMPXEQKS:
        Src = {I.a};
        return;
      case LOP_CALL:
        range(Src, I.a, std::max(I.b - 1, 1));
        range(Dst, I.a, std::max(I.c - 2, 0));
        return;
      case LOP_NAMECALL:
        Src = {I.b};
        Dst = {I.a, I.a + 1};
        return;
      case LOP_CONCAT:
        range(Src, I.b, I.c - I.b + 1);
        Dst = {I.a};
        return;
      case LOP_SETLIST:
        Src = {I.a, I.b};
        return;
      default:
        break;
      }
      if (isLoad(Op)) {
        Dst = {I.a};
      } else if (isArith(Op)) {
        Src = {I.b, I.c};
        Dst = {I.a};
      } else if (isArithK(Op)) {
        Src = {I.b};
        Dst = {I.a};
      }
    }

    void markWholeReads(Step &S) {
      S.wholeRead.assign(S.sources.size(), false);
      if (S.sources.empty())
        return;
      switch (modelOp(S.instr->op)) {
      case LOP_MOVE: case LOP_SETTABLEN: case LOP_SETTABLEKS: case LOP_SETTABLE:
        S.wholeRead[0] = true;
        break;
      default:
        break;
      }
    }

    Step fastCallStep(const Instr &I, const std::vector<Instr> &Code, size_t &Next, size_t End) {
      Step S;
      S.instr = &I;
      S.base = opName(I.op);
      // Builtins are priced by name, so a Luau release that renumbers them keeps their costs.
      const char *Builtin = builtinName(I.a);
      S.key = S.base + "#" + (Builtin ? std::string(Builtin) : std::to_string(I.a));
      switch (I.op) {
      case LOP_FASTCALL1: case LOP_FASTCALL2K:
        S.sources = {I.b};
        break;
      case LOP_FASTCALL2:
        S.sources = {I.b, int(I.aux & 0xff)};
        break;
      case LOP_FASTCALL3:
        S.sources = {I.b, int(I.aux & 0xff), int((I.aux >> 8) & 0xff)};
        break;
      default:
        break;
      }
      const Instr *Call = nullptr;
      size_t J = Next;
      while (J < End && Code[J].pc != I.target) {
        if (modelOp(Code[J].op) == LOP_CALL)
          Call = &Code[J];
        ++J;
      }
      if (Call)
        range(S.destinations, Call->a, std::max(Call->c - 2, 1));
      Next = J;
      return S;
    }

    struct SimState {
      std::vector<double> ready, wholeReady;
      std::vector<double> finish;
      double issue = 0.0, previousIssue = 0.0, divider = 0.0;

      explicit SimState(size_t Ids) : ready(Ids, 0.0), wholeReady(Ids, 0.0) {}

      void execute(const Step &S, const Model &M) {
        const OpCost &C = *S.cost;
        issue += previousIssue;
        size_t W = size_t(M.window);
        if (finish.size() >= W && finish[finish.size() - W] > issue)
          issue = finish[finish.size() - W];
        for (size_t K = 0; K < S.sources.size(); ++K)
          if (S.wholeRead[K] && wholeReady[size_t(S.sources[K])] > issue)
            issue = wholeReady[size_t(S.sources[K])];
        double Start = issue;
        for (int R : S.sources)
          Start = std::max(Start, ready[size_t(R)]);
        if (S.usesDivider && C.occupancy > 0) {
          Start = std::max(Start, divider);
          divider = Start + C.occupancy;
        }
        double Finish = Start + C.latency;
        for (int R : S.destinations) {
          ready[size_t(R)] = Finish;
          wholeReady[size_t(R)] = S.splitWrite ? issue + C.issue + M.storeForwardNs : 0.0;
        }
        finish.push_back(Finish);
        previousIssue = C.issue;
      }
    };

    size_t idSpace(const std::vector<Step> &Steps) {
      int Max = kRegisterCount;
      for (const Step &S : Steps) {
        for (int R : S.sources)
          Max = std::max(Max, R + 1);
        for (int R : S.destinations)
          Max = std::max(Max, R + 1);
      }
      return size_t(Max);
    }
  } // namespace

  std::vector<Step> linearize(const Proto *, const std::vector<Instr> &Code, size_t Begin, size_t End) {
    std::vector<Step> Steps;
    SlotIds Slots;
    for (size_t I = Begin; I < End;) {
      const Instr &X = Code[I];
      Step S;
      if (isBuiltinFastCall(X.op)) {
        size_t Next = I + 1;
        S = fastCallStep(X, Code, Next, End);
        I = Next;
      } else {
        S.instr = &X;
        S.base = opName(modelOp(X.op));
        S.key = S.base;
        dependencies(X, Slots, S);
        ++I;
      }
      S.usesDivider = usesDivider(modelOp(X.op));
      S.splitWrite = writesSplit(modelOp(X.op));
      markWholeReads(S);
      Steps.push_back(std::move(S));
    }
    return Steps;
  }

  double simulateSteady(const std::vector<Step> &Steps, const Model &M) {
    if (Steps.empty())
      return 0.0;
    constexpr int kReps = 24;
    SimState State(idSpace(Steps));
    std::vector<double> Marks;
    size_t N = Steps.size();
    for (int Rep = 0; Rep < kReps; ++Rep) {
      for (const Step &S : Steps)
        State.execute(S, M);
      double Last = *std::max_element(State.finish.end() - long(N), State.finish.end());
      Marks.push_back(std::max(State.issue + State.previousIssue, Last));
    }
    constexpr int A = kReps / 2, B = kReps - 1;
    return (Marks[B] - Marks[A]) / double(B - A);
  }

  double simulateOnce(const std::vector<Step> &Steps, const Model &M) {
    if (Steps.empty())
      return 0.0;
    SimState State(idSpace(Steps));
    for (const Step &S : Steps)
      State.execute(S, M);
    double Last = *std::max_element(State.finish.begin(), State.finish.end());
    return std::max(State.issue + State.previousIssue, Last);
  }
} // namespace lms