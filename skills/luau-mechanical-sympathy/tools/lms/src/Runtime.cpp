//===--- Runtime.cpp - Luau VM host and execution tracer --------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#include "Runtime.h"

#include "Luau/BytecodeBuilder.h"
#include "Luau/BytecodeUtils.h"
#include "Luau/Compiler.h"
#include "Luau/Parser.h"
#include "Luau/PrettyPrinter.h"
#include "lua.h"
#include "lualib.h"

#include "lapi.h"
#include "ldebug.h"
#include "lfunc.h"
#include "lnumutils.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "ltm.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace lms {
	namespace {
		constexpr const char *kEventNames[kEventCount] = {"index_table", "index_fn",   "key_miss",  "vector_prop",
			"len_string",  "api_get",    "api_set",   "api_call",
			"api_arith",   "mock_call",  "cframe_get", "api_arith_v"};

		constexpr const char *kStringWorkNames[kStringWorkCount] = {"piece", "byte", "block", "number", "fraction", "format",
			"format_number", "format_integer", "format_float", "join", "join_number", "copy"};

		constexpr const char *kMockChunk = "=lms_roblox";
		constexpr int kHistoryBits = 14;
		constexpr uint32_t kHistoryMask = (1u << kHistoryBits) - 1;

		//===----------------------------------------------------------------------===//
		// Tracer state
		//===----------------------------------------------------------------------===//

		struct Tracer {
			std::unordered_map<const Proto *, SiteTable> sites;
			const Proto *currentProto = nullptr;
			int currentPc = -1;
			bool inMock = false;

			double maxSeconds = 0.0;
			std::chrono::steady_clock::time_point deadline;
			uint64_t steps = 0;
			/// Bytes in use at which the next collection runs.
			size_t collectAt = 0;
			bool expired = false;

			/// The main chunk, its locals in the order in which their lives end, the first of them that is still alive, and the table that receives them, for a captured run.
			const Proto *mainProto = nullptr;
			const std::vector<int> *topOrder = nullptr;
			size_t nextToEnd = 0;
			int localsRef = -1;

			// Since Luau 0.744 a table's array part grows into a new block and the old one is freed, where it used to be realloc'd. The cost model was fitted on realloc growth (new size minus old size), so a store that grew the array gets the old array's bytes back.
			Site *growthSite = nullptr;
			LuaTable *growthTable = nullptr;
			int growthOldSize = 0;
			double growthGross = 0;

			// The string a string.format or table.concat call returns is hashed into the site of the call, at the step after it.
			Site *resultSite = nullptr;
			int resultRegister = 0;
			CallInfo *resultCall = nullptr;

			const Proto *branchProto = nullptr;
			int branchPc = -1;
			int branchLength = 0;
			CallInfo *branchCall = nullptr;

			uint32_t history = 0;
			uint8_t gshare[1 << kHistoryBits] = {};
			uint8_t bimodal[1 << kHistoryBits] = {};
			uint8_t chooser[1 << kHistoryBits] = {};

			Site &site(const Proto *P, int Pc) {
				auto It = sites.find(P);
				if (It == sites.end())
					It = sites.emplace(P, SiteTable(size_t(P->sizecode))).first;
				return It->second[size_t(Pc)];
			}
		};

		Tracer *tracerOf(lua_State *L) { return static_cast<Tracer *>(lua_callbacks(L)->userdata); }

		bool isMockProto(const Proto *P) { return P && P->source && std::strcmp(getstr(P->source), kMockChunk) == 0; }

		bool tracksBranch(int Op) {
			switch (Op) {
			case LOP_FORNPREP:
			case LOP_FORGPREP_INEXT:
			case LOP_FORGPREP_NEXT:
				return true;
			default:
				return isConditional(LuauOpcode(Op));
			}
		}

		void saturate(uint8_t &Counter, bool Up) {
			if (Up && Counter < 3)
				++Counter;
			else if (!Up && Counter > 0)
				--Counter;
		}

		/// Tournament predictor (gshare + bimodal + chooser), close to a desktop core's direction predictor.
		void resolveBranch(Tracer &T, bool Taken) {
			Site &S = T.site(T.branchProto, T.branchPc);
			if (Taken)
				S.taken += 1;
			uint32_t Key = (uint32_t(T.branchProto->bytecodeid) + 1) * 2654435761u + uint32_t(T.branchPc) * 40503u;
			uint32_t Bi = Key & kHistoryMask;
			uint32_t Gi = (Key ^ T.history) & kHistoryMask;
			bool PredBimodal = T.bimodal[Bi] >= 2;
			bool PredGshare = T.gshare[Gi] >= 2;
			bool Predicted = T.chooser[Bi] >= 2 ? PredGshare : PredBimodal;
			if (Predicted != Taken)
				S.mispredicted += 1;
			if (PredBimodal != PredGshare) {
				if (PredGshare == Taken)
					saturate(T.chooser[Bi], true);
				if (PredBimodal == Taken)
					saturate(T.chooser[Bi], false);
			}
			saturate(T.bimodal[Bi], Taken);
			saturate(T.gshare[Gi], Taken);
			T.history = ((T.history << 1) | (Taken ? 1u : 0u)) & kHistoryMask;
			T.branchProto = nullptr;
		}

		void checkNumber(Site &S, const TValue *V) {
			if (!ttisnumber(V)) {
				if (!ttisvector(V) && !ttisuserdata(V))
					S.slowPath += 1;
				return;
			}
			double D = nvalue(V);
			if (D != 0 && std::fabs(D) < DBL_MIN)
				S.subnormal += 1;
		}

		bool isVectorComponent(const TString *K) {
			if (!K || K->len != 1)
				return false;
			char C = getstr(K)[0];
			return C == 'X' || C == 'Y' || C == 'Z' || C == 'x' || C == 'y' || C == 'z';
		}

		void bump(Site &S, Event E) { S.events[size_t(E)] += 1; }

		//===----------------------------------------------------------------------===//
		// Access-path classification
		//===----------------------------------------------------------------------===//

		void classifyIndex(lua_State *L, const Proto *P, int Pc, int Op, Site &S, const TValue *Object, const TValue *KeyReg,
			int C) {
			bool IsSet = Op == LOP_SETTABLEKS || Op == LOP_SETTABLE || Op == LOP_SETTABLEN;
			TString *KeyString = nullptr;
			TValue NumberKey;
			const TValue *Key = nullptr;
			if (Op == LOP_GETTABLEKS || Op == LOP_SETTABLEKS || Op == LOP_NAMECALL) {
				const TValue *K = &P->k[P->code[Pc + 1]];
				if (ttisstring(K)) {
					KeyString = tsvalue(K);
					Key = K;
				}
			} else if (Op == LOP_GETTABLEN || Op == LOP_SETTABLEN) {
				setnvalue(&NumberKey, double(C + 1));
				Key = &NumberKey;
			} else {
				Key = KeyReg;
				if (ttisstring(KeyReg))
					KeyString = tsvalue(KeyReg);
			}

			if (ttisuserdata(Object)) {
				LuaTable *Meta = uvalue(Object)->metatable;
				const TValue *Type = Meta ? luaH_getstr(Meta, luaS_new(L, "__type")) : nullptr;
				if (Type && ttisstring(Type) && std::strcmp(svalue(Type), "CFrame") == 0 && !IsSet)
					bump(S, Event::CFrameGet);
				else
					bump(S, Op == LOP_NAMECALL ? Event::ApiCall : IsSet ? Event::ApiSet : Event::ApiGet);
				return;
			}
			if (ttisvector(Object)) {
				if (Op == LOP_NAMECALL || !isVectorComponent(KeyString))
					bump(S, Event::VectorMember);
				return;
			}
			if (ttisstring(Object))
				return;
			if (!ttistable(Object)) {
				S.slowPath += 1;
				return;
			}

			LuaTable *H = hvalue(Object);
			if ((Op == LOP_GETTABLE || Op == LOP_SETTABLE) && ttisnumber(KeyReg)) {
				double D = nvalue(KeyReg);
				int Index = int(D);
				if (double(Index) != D || Index < 1 || Index > H->sizearray)
					S.hashNumericKeys += 1;
			} else if ((Op == LOP_GETTABLEN || Op == LOP_SETTABLEN) && C + 1 > H->sizearray) {
				S.hashNumericKeys += 1;
			}
			if (!Key || ttisnil(Key))
				return;

			for (int Depth = 0; Depth < 16; ++Depth) {
				if (!ttisnil(luaH_get(H, Key)))
					return;
				LuaTable *Meta = H->metatable;
				const TValue *Handler =
					Meta ? luaH_getstr(Meta, L->global->tmname[IsSet ? TM_NEWINDEX : TM_INDEX]) : nullptr;
				if (!Handler || ttisnil(Handler)) {
					if (!IsSet && Depth == 0)
						bump(S, Event::KeyMiss);
					return;
				}
				if (ttisfunction(Handler)) {
					bump(S, Event::IndexFunction);
					return;
				}
				if (!ttistable(Handler))
					return;
				bump(S, Event::IndexTable);
				H = hvalue(Handler);
			}
		}

		void add(Site &S, StringWork W, double N = 1) { S.strings[size_t(W)] += N; }

		/// The bytes luaS_hash reads for a string of \p Length bytes.
		void addHash(Site &S, size_t Length) {
			size_t Blocks = Length >= 32 ? (Length - 32) / 12 + 1 : 0;
			add(S, StringWork::Block, double(Blocks));
			add(S, StringWork::Byte, double(Length - Blocks * 12));
		}

		/// Counts the conversion of number \p V and returns its length as a string.
		size_t addNumber(Site &S, const TValue *V, StringWork Kind) {
			char Buffer[LUAI_MAXNUM2STR];
			add(S, Kind);
			if (nvalue(V) != std::floor(nvalue(V)))
				add(S, StringWork::Fraction);
			return size_t(luai_num2str(Buffer, nvalue(V)) - Buffer);
		}

		/// What luaV_concat is about to do with the registers [First, Last]. A piece that is neither a string nor a number goes to a __concat metamethod and is left out.
		void measureConcat(Site &S, const TValue *First, const TValue *Last) {
			size_t Length = 0;
			for (const TValue *V = First; V <= Last; ++V) {
				if (ttisstring(V)) {
					Length += tsvalue(V)->len;
				} else if (ttisnumber(V)) {
					size_t Digits = addNumber(S, V, StringWork::Number);
					addHash(S, Digits);
					Length += Digits;
				} else {
					continue;
				}
				add(S, StringWork::Piece);
			}
			addHash(S, Length);
		}

		/// What string.format is about to do with its arguments [First, Last). The result is hashed after the call.
		void measureFormat(Site &S, const TValue *First, const TValue *Last) {
			add(S, StringWork::Format);
			const char *At = svalue(First), *End = At + tsvalue(First)->len;
			const TValue *Argument = First + 1;
			for (; At < End; ++At) {
				if (*At != '%')
					continue;
				if (++At < End && *At == '%')
					continue;
				bool Plain = At < End && (*At == '*' || *At == 's');
				while (At < End && !std::isalpha(static_cast<unsigned char>(*At)) && *At != '*')
					++At;
				if (Argument >= Last)
					return;
				if (!Plain)
					add(S, At < End && std::strchr("eEfgG", *At) ? StringWork::FormatFloat : StringWork::FormatInteger);
				else if (ttisnumber(Argument))
					addNumber(S, Argument, StringWork::FormatNumber);
				else
					add(S, StringWork::Copy);
				++Argument;
			}
		}

		/// What table.concat is about to do with its arguments [First, Last). The result is hashed after the call.
		void measureJoin(Site &S, const TValue *First, const TValue *Last) {
			LuaTable *T = hvalue(First);
			auto Integer = [&](int K, int Default) { return First + K < Last && ttisnumber(First + K) ? int(nvalue(First + K)) : Default; };
			int From = Integer(2, 1), To = Integer(3, luaH_getn(T));
			bool Separated = First + 1 < Last && ttisstring(First + 1) && tsvalue(First + 1)->len > 0;
			add(S, StringWork::Join);
			for (int K = From; K <= To; ++K) {
				const TValue *V = luaH_getnum(T, K);
				add(S, StringWork::Copy, Separated && K < To ? 2 : 1);
				if (ttisnumber(V))
					addHash(S, addNumber(S, V, StringWork::JoinNumber));
			}
		}

		//===----------------------------------------------------------------------===//
		// VM callbacks
		//===----------------------------------------------------------------------===//

		void settleGrowth(Tracer &T) {
			if (!T.growthSite)
				return;
			if (T.growthOldSize > 0 && T.growthTable->sizearray > T.growthOldSize)
				T.growthSite->allocBytes -= std::min(double(T.growthOldSize) * sizeof(TValue), T.growthGross);
			T.growthSite = nullptr;
		}

		// The table a store instruction may grow: the target of a table store, or the first argument of a builtin or C function (table.insert).
		const TValue *storeTarget(int Op, StkId Base, int A, int B) {
			switch (Op) {
			case LOP_SETTABLE:
			case LOP_SETTABLEN:
			case LOP_SETTABLEKS:
				return Base + B;
			case LOP_SETLIST:
				return Base + A;
			case LOP_FASTCALL1:
			case LOP_FASTCALL2:
			case LOP_FASTCALL2K:
			case LOP_FASTCALL3:
				return Base + B;
			case LOP_CALL:
			case LOP_CALLFB:
				return ttisfunction(Base + A) && clvalue(Base + A)->isC ? Base + A + 1 : nullptr;
			default:
				return nullptr;
			}
		}

		/// Collects everything and schedules the next time for twice what is left, as the incremental collector does. Luau paces its own by the clock, and a string that is collected has to be made again, so equal runs would cost different amounts.
		void collect(lua_State *L, Tracer &T) {
			lua_gc(L, LUA_GCCOLLECT, 0);
			lua_gc(L, LUA_GCSTOP, 0);
			T.collectAt = std::max<size_t>(2 * L->global->totalbytes, 1 << 20);
		}

		/// Copies the locals of the main chunk whose lives have ended when it gets to \p Pc to the table at T.localsRef, before anything else uses their registers.
		void keepLocals(lua_State *L, Tracer &T, const Proto *P, int Pc) {
			const Proto *Current = std::exchange(T.currentProto, nullptr);
			lua_getref(L, T.localsRef);
			bool IsLast = LUAU_INSN_OP(P->code[Pc]) == LOP_RETURN;
			for (; T.nextToEnd < T.topOrder->size(); ++T.nextToEnd) {
				const LocVar &V = P->locvars[(*T.topOrder)[T.nextToEnd]];
				if (!IsLast && V.endpc > Pc)
					break;
				if (V.startpc > Pc)
					continue;
				lua_rawcheckstack(L, 2);
				luaA_pushvalue(L, L->base + V.reg);
				lua_setfield(L, -2, getstr(V.varname));
			}
			lua_pop(L, 1);
			T.currentProto = Current;
		}

		void onStep(lua_State *L, lua_Debug *) {
			Tracer &T = *tracerOf(L);
			// Past the deadline every step fails, so that a pcall in the code cannot swallow the error and go on.
			if (T.maxSeconds > 0 && (T.expired || ((++T.steps & 4095) == 0 && std::chrono::steady_clock::now() > T.deadline))) {
				T.expired = true;
				luaL_error(L, "stopped after %g s: run fewer iterations", T.maxSeconds);
			}
			settleGrowth(T);
			if (L->global->totalbytes > T.collectAt)
				collect(L, T);
			CallInfo *Ci = L->ci;
			if (Site *Built = std::exchange(T.resultSite, nullptr))
				if (const TValue *Result = L->base + T.resultRegister; Ci == T.resultCall && ttisstring(Result))
					addHash(*Built, tsvalue(Result)->len);
			Proto *P = Ci->p;
			if (!P || !Ci->savedpc)
				return;
			int Pc = int(Ci->savedpc - P->code) - 1;
			if (Pc < 0 || Pc >= P->sizecode)
				return;
			if (isMockProto(P)) {
				T.inMock = true;
				return;
			}
			T.inMock = false;

			if (T.branchProto && T.branchCall == Ci && T.branchProto == P)
				resolveBranch(T, Pc != T.branchPc + T.branchLength);

			Instruction Insn = P->code[Pc];
			int Op = LUAU_INSN_OP(Insn);
			if (P == T.mainProto && T.nextToEnd < T.topOrder->size() && (Op == LOP_RETURN || P->locvars[(*T.topOrder)[T.nextToEnd]].endpc <= Pc))
				keepLocals(L, T, P, Pc);
			Site &S = T.site(P, Pc);
			S.count += 1;
			T.currentProto = P;
			T.currentPc = Pc;

			StkId Base = L->base;
			int A = LUAU_INSN_A(Insn);
			if (const TValue *Target = storeTarget(Op, Base, A, LUAU_INSN_B(Insn)); Target && ttistable(Target)) {
				T.growthSite = &S;
				T.growthTable = hvalue(Target);
				T.growthOldSize = hvalue(Target)->sizearray;
				T.growthGross = 0;
			}
			int B = LUAU_INSN_B(Insn);
			int C = LUAU_INSN_C(Insn);
			switch (Op) {
			case LOP_ADD:
			case LOP_SUB:
			case LOP_MUL:
			case LOP_DIV:
			case LOP_MOD:
			case LOP_POW:
			case LOP_IDIV:
				checkNumber(S, Base + B);
				checkNumber(S, Base + C);
				if (ttisuserdata(Base + B) && ttisuserdata(Base + C))
					bump(S, Event::ApiArith);
				else if (ttisuserdata(Base + B) || ttisuserdata(Base + C))
					bump(S, Event::ApiArithVector);
				break;
			case LOP_ADDK:
			case LOP_SUBK:
			case LOP_MULK:
			case LOP_DIVK:
			case LOP_MODK:
			case LOP_POWK:
			case LOP_IDIVK:
			case LOP_MINUS:
				checkNumber(S, Base + B);
				break;
			case LOP_SUBRK:
			case LOP_DIVRK:
				checkNumber(S, Base + C);
				break;
			case LOP_GETTABLEKS:
			case LOP_SETTABLEKS:
			case LOP_NAMECALL:
			case LOP_GETTABLE:
			case LOP_SETTABLE:
			case LOP_GETTABLEN:
			case LOP_SETTABLEN:
				classifyIndex(L, P, Pc, Op, S, Base + B, Base + C, C);
				break;
			case LOP_CONCAT:
				measureConcat(S, Base + B, Base + C);
				break;
			case LOP_LENGTH:
				if (ttisstring(Base + B))
					bump(S, Event::LengthString);
				break;
			case LOP_CALL:
			case LOP_CALLFB: {
				const TValue *Callee = Base + A;
				if (!ttisfunction(Callee))
					break;
				Closure *Cl = clvalue(Callee);
				if (Cl->isC) {
					S.cCalls += 1;
					S.callee = Cl->c.debugname ? getstr(Cl->c.debugname) : "?";
					const TValue *First = Callee + 1, *Last = B ? Callee + B : L->top;
					if (First < Last && S.callee == "format" && ttisstring(First)) {
						measureFormat(S, First, Last);
						T.resultSite = &S;
					} else if (First < Last && S.callee == "concat" && ttistable(First)) {
						measureJoin(S, First, Last);
						T.resultSite = &S;
					}
					T.resultRegister = A;
					T.resultCall = Ci;
				} else if (isMockProto(Cl->l.p)) {
					bump(S, Event::MockCall);
					S.callee = Cl->l.p->debugname ? getstr(Cl->l.p->debugname) : "?";
				}
				break;
			}
			default:
				break;
			}

			if (tracksBranch(Op)) {
				T.branchProto = P;
				T.branchPc = Pc;
				T.branchLength = Luau::getOpLength(LuauOpcode(Op));
				T.branchCall = Ci;
			}
		}

		void onAllocate(lua_State *L, void *, size_t OldSize, size_t NewSize, uint8_t, int, int) {
			Tracer &T = *tracerOf(L);
			if (!T.currentProto || NewSize <= OldSize || T.inMock)
				return;
			auto It = T.sites.find(T.currentProto);
			if (It == T.sites.end())
				return;
			Site &S = It->second[size_t(T.currentPc)];
			S.allocBytes += double(NewSize - OldSize);
			S.allocBlocks += 1;
			if (&S == T.growthSite)
				T.growthGross += double(NewSize - OldSize);
		}

		int silentPrint(lua_State *) { return 0; }

		int capturedPrint(lua_State *L) {
			auto *R = static_cast<Runtime *>(lua_tolightuserdata(L, lua_upvalueindex(1)));
			std::vector<Leaf> Values;
			// luaL_tolstring leaves each text on the stack.
			for (int I = 1, Arguments = lua_gettop(L); I <= Arguments; ++I) {
				luaL_checkstack(L, 2, "print");
				Leaf Value;
				if (Value.isNumber = lua_type(L, I) == LUA_TNUMBER; Value.isNumber)
					Value.number = lua_tonumber(L, I);
				bool HasAddress = lua_istable(L, I) || lua_isfunction(L, I) || lua_isuserdata(L, I) || lua_isthread(L, I);
				size_t Length = 0;
				const char *Text = HasAddress ? nullptr : luaL_tolstring(L, I, &Length);
				Value.value = Text ? std::string(Text, Length) : std::string(luaL_typename(L, I));
				Values.push_back(std::move(Value));
			}
			R->printed(std::move(Values));
			return 0;
		}

		/// A clock that moves 0.1 ms per reading, so that a captured run does not depend on the computer.
		int steadyClock(lua_State *L) {
			double Now = lua_tonumber(L, lua_upvalueindex(1)) + 1e-4;
			lua_pushnumber(L, Now);
			lua_replace(L, lua_upvalueindex(1));
			lua_pushnumber(L, Now);
			return 1;
		}

		constexpr const char *kModulesKey = "lms_modules";
		/// Module chunks stay referenced so their protos outlive the run (reports read them).
		constexpr const char *kChunksKey = "lms_module_chunks";

		int luaRequire(lua_State *L) {
			auto *R = static_cast<Runtime *>(lua_tolightuserdata(L, lua_upvalueindex(1)));
			const char *Spec = luaL_checkstring(L, 1);
			return R->requireModule(L, Spec);
		}

		/// The file a require spec names, relative to the file of the calling chunk.
		std::filesystem::path resolveModule(lua_State *Caller, const std::string &Spec) {
			namespace fs = std::filesystem;
			fs::path Base;
			lua_Debug Ar;
			if (lua_getinfo(Caller, 1, "s", &Ar) && Ar.source && (Ar.source[0] == '=' || Ar.source[0] == '@'))
				Base = fs::path(Ar.source + 1).parent_path();
			fs::path Wanted = Base / fs::path(Spec);
			std::error_code Ec;
			for (const fs::path &Candidate : {Wanted, fs::path(Wanted).concat(".luau"), fs::path(Wanted).concat(".lua"),
					Wanted / "init.luau"})
				if (fs::is_regular_file(Candidate, Ec))
					return fs::weakly_canonical(Candidate, Ec);
			return {};
		}

		std::vector<std::string> splitSource(const std::string &Text) {
			std::vector<std::string> Lines;
			std::stringstream In(Text);
			for (std::string Line; std::getline(In, Line);)
				Lines.push_back(Line);
			return Lines;
		}

		Luau::CompileOptions compileOptions(const RuntimeOptions &Options) {
			Luau::CompileOptions Co;
			Co.optimizationLevel = Options.optimizationLevel;
			// Level 2 only adds the names of the locals.
			Co.debugLevel = Options.capture ? 2 : 1;
			if (Options.roblox) {
				Co.vectorLib = "Vector3";
				Co.vectorCtor = "new";
				Co.vectorType = "Vector3";
			}
			return Co;
		}

		void loadChunk(lua_State *L, std::string_view Source, const char *ChunkName, const RuntimeOptions &Options) {
			std::string Bytecode = Luau::compile(std::string(Source), compileOptions(Options));
			if (luau_load(L, ChunkName, Bytecode.data(), Bytecode.size(), 0) != 0) {
				std::string Message = lua_tostring(L, -1);
				lua_pop(L, 1);
				throw std::runtime_error(Message);
			}
		}

		void collectFunctions(const Proto *P, std::vector<Function> &Out) {
			Out.push_back(decode(P));
			for (int I = 0; I < P->sizep; ++I)
				collectFunctions(P->p[I], Out);
		}
	} // namespace

	const char *eventName(Event E) { return kEventNames[size_t(E)]; }

	const char *stringWorkName(StringWork W) { return kStringWorkNames[size_t(W)]; }

	//===----------------------------------------------------------------------===//
	// Runtime
	//===----------------------------------------------------------------------===//

	void *Runtime::allocate(void *Ud, void *Ptr, size_t OldSize, size_t NewSize) {
		Memory &Heap = *static_cast<Memory *>(Ud);
		if (NewSize > OldSize && Heap.limit && Heap.used + (NewSize - OldSize) > Heap.limit)
			return nullptr;
		Heap.used += NewSize - OldSize;
		if (NewSize == 0) {
			std::free(Ptr);
			return nullptr;
		}
		return std::realloc(Ptr, NewSize);
	}

	Runtime::Runtime(RuntimeOptions Opts, std::string_view MockSource) : Options(Opts) {
		Heap.limit = Options.maxBytes;
		L = lua_newstate(allocate, &Heap);
		luaL_openlibs(L);
		lua_pushlightuserdata(L, this);
		lua_pushcclosure(L, Options.capture ? capturedPrint : silentPrint, "print", 1);
		lua_setglobal(L, "print");
		if (Options.capture) {
			L->global->rngstate = 0x853c49e6748fea9bull;
			lua_getglobal(L, "os");
			lua_pushnumber(L, 0);
			lua_pushcclosure(L, steadyClock, "clock", 1);
			lua_setfield(L, -2, "clock");
			lua_pop(L, 1);
			lua_newtable(L);
			LocalsRef = lua_ref(L, -1);
			lua_pop(L, 1);
		}
		lua_pushlightuserdata(L, this);
		lua_pushcclosure(L, luaRequire, "require", 1);
		lua_setglobal(L, "require");
		lua_newtable(L);
		lua_setfield(L, LUA_REGISTRYINDEX, kModulesKey);
		lua_newtable(L);
		lua_setfield(L, LUA_REGISTRYINDEX, kChunksKey);

		if (Options.roblox && !MockSource.empty()) {
			loadChunk(L, MockSource, kMockChunk, Options);
			if (lua_pcall(L, 0, 0, 0) != 0)
				throw std::runtime_error(std::string("roblox mock: ") + lua_tostring(L, -1));
			lua_pushvector(L, 0.0f, 0.0f, 0.0f);
			lua_newtable(L);
			lua_getglobal(L, "_LMS_VECTOR_INDEX");
			lua_setfield(L, -2, "__index");
			lua_setmetatable(L, -2);
			lua_pop(L, 1);
		}

		luaL_sandbox(L);
		Thread = lua_newthread(L);
		luaL_sandboxthread(Thread);
	}

	Runtime::~Runtime() {
		if (L)
			lua_close(L);
	}

	void Runtime::load(std::string_view Source, const std::string &ChunkName) {
		loadChunk(Thread, Source, ("=" + ChunkName).c_str(), Options);
		const TValue *Main = Thread->top - 1;
		Functions.clear();
		collectFunctions(clvalue(Main)->l.p, Functions);
		if (Options.capture)
			findTopLocals(std::string(Source), clvalue(Main)->l.p);
	}

	void Runtime::findTopLocals(const std::string &Source, const Proto *P) {
		Luau::Allocator Memory;
		Luau::AstNameTable Names(Memory);
		Luau::ParseResult Parsed = Luau::Parser::parse(Source.data(), Source.size(), Names, Memory);
		// The names each line declares at the top, and in blocks and functions: an inlined function brings its locals along.
		std::set<std::pair<int, std::string>> Declared, Inner;
		TopLocals.clear();
		Folded.clear();
		std::set<std::string> Named;
		for (int I = 0; I < P->sizelocvars; ++I)
			Named.insert(getstr(P->locvars[I].varname));
		TopOrder.clear();
		if (!Parsed.root)
			return;
		for (Luau::AstStat *Statement : Parsed.root->body) {
			auto *Local = Statement->as<Luau::AstStatLocal>();
			if (!Local)
				continue;
			for (size_t I = 0; I < Local->vars.size; ++I) {
				std::string Name = Local->vars.data[I]->name.value;
				TopLocals.insert(Name);
				for (unsigned Line = Local->location.begin.line; Line <= Local->location.end.line; ++Line)
					Declared.insert({int(Line) + 1, Name});
				if (!Named.count(Name) && I < Local->values.size)
					Folded += "local " + Name + " = " + Luau::toString(Local->values.data[I]) + "\n";
			}
		}
		struct InnerNames : Luau::AstVisitor {
			std::set<std::pair<int, std::string>> &Out;
			const std::set<std::pair<int, std::string>> &Top;
			InnerNames(std::set<std::pair<int, std::string>> &Out, const std::set<std::pair<int, std::string>> &Top) : Out(Out), Top(Top) {}
			void add(Luau::AstLocal *L) {
				if (std::pair<int, std::string> Key{int(L->location.begin.line) + 1, L->name.value}; !Top.count(Key))
					Out.insert(Key);
			}
			bool visit(Luau::AstStatLocal *N) override {
				for (Luau::AstLocal *L : N->vars)
					add(L);
				return true;
			}
			bool visit(Luau::AstStatFor *N) override {
				add(N->var);
				return true;
			}
			bool visit(Luau::AstStatForIn *N) override {
				for (Luau::AstLocal *L : N->vars)
					add(L);
				return true;
			}
			bool visit(Luau::AstExprFunction *N) override {
				for (Luau::AstLocal *L : N->args)
					add(L);
				return true;
			}
		} Visitor(Inner, Declared);
		Parsed.root->visit(&Visitor);
		// The line of a value that an inlined function computes is a line of that function, so a name is matched by its line only when it is declared twice.
		std::set<std::string> Twice, Found;
		for (const auto &[Line, Name] : Inner)
			Twice.insert(Name);
		auto LineOf = [&](const LocVar &V) { return luaG_getline(const_cast<Proto *>(P), std::max(V.startpc - 1, 0)); };
		for (int I = 0; I < P->sizelocvars; ++I)
			if (const LocVar &V = P->locvars[I]; Declared.count({LineOf(V), getstr(V.varname)}))
				Found.insert(getstr(V.varname));
		for (int I = 0; I < P->sizelocvars; ++I) {
			const LocVar &V = P->locvars[I];
			std::string Name = getstr(V.varname);
			if (!TopLocals.count(Name))
				continue;
			if (Twice.count(Name) && (Found.count(Name) ? !Declared.count({LineOf(V), Name}) : Inner.count({LineOf(V), Name}) > 0))
				continue;
			TopOrder.push_back(I);
		}
		std::stable_sort(TopOrder.begin(), TopOrder.end(), [&](int A, int B) { return P->locvars[A].endpc < P->locvars[B].endpc; });
	}

	std::unordered_map<const Proto *, SiteTable> Runtime::run() {
		Tracer T;
		T.maxSeconds = Options.maxSeconds;
		T.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(int64_t(Options.maxSeconds * 1000));
		if (Options.capture) {
			T.mainProto = Functions.empty() ? nullptr : Functions.front().proto;
			T.topOrder = &TopOrder;
			T.localsRef = LocalsRef;
		}
		collect(L, T);
		lua_Callbacks *Cb = lua_callbacks(L);
		Cb->userdata = &T;
		Cb->debugstep = onStep;
		Cb->onallocate = onAllocate;
		lua_singlestep(Thread, 1);
		int Status = lua_resume(Thread, nullptr, 0);
		settleGrowth(T);
		Cb->debugstep = nullptr;
		Cb->onallocate = nullptr;
		Cb->userdata = nullptr;
		if (Status != LUA_OK && Status != LUA_YIELD)
			throw std::runtime_error(std::string("runtime error: ") + lua_tostring(Thread, -1));

		for (auto It = T.sites.begin(); It != T.sites.end();)
			It = isMockProto(It->first) ? T.sites.erase(It) : std::next(It);
		return std::move(T.sites);
	}

	namespace {
		/// Walks the values at the top of a stack into a list of leaves.
		struct Walker {
			lua_State *L;
			std::vector<Leaf> &out;
			size_t limit;
			std::unordered_map<const void *, std::string> seen;

			bool full() const { return out.size() >= limit; }
			void text(const std::string &Path, std::string Value) { out.push_back({Path, std::move(Value), 0, false}); }
			void number(const std::string &Path, double N) {
				char Buffer[40];
				std::snprintf(Buffer, sizeof(Buffer), "%.17g", N);
				out.push_back({Path, Buffer, N, true});
			}

			/// Visits the value at the top of the stack and leaves the stack as it was.
			void visit(const std::string &Path, int Depth) {
				if (full() || Depth > 60)
					return;
				lua_checkstack(L, 8);
				switch (lua_type(L, -1)) {
				case LUA_TNIL: return text(Path, "nil");
				case LUA_TBOOLEAN: return text(Path, lua_toboolean(L, -1) ? "true" : "false");
				case LUA_TNUMBER: return number(Path, lua_tonumber(L, -1));
				case LUA_TSTRING: {
					size_t Length = 0;
					const char *S = lua_tolstring(L, -1, &Length);
					return text(Path, "\"" + std::string(S, Length) + "\"");
				}
				case LUA_TVECTOR: {
					const float *V = lua_tovector(L, -1);
					number(Path + ".X", V[0]);
					number(Path + ".Y", V[1]);
					return number(Path + ".Z", V[2]);
				}
				case LUA_TBUFFER: {
					size_t Length = 0;
					const auto *Bytes = static_cast<const unsigned char *>(lua_tobuffer(L, -1, &Length));
					for (size_t I = 0; I < Length && !full(); ++I)
						number(Path + " byte " + std::to_string(I), Bytes[I]);
					return;
				}
				case LUA_TTABLE: return visitTable(Path, Depth);
				case LUA_TUSERDATA: {
					if (!first(Path))
						return;
					lua_getglobal(L, "_LMS_STATE");
					if (!lua_isfunction(L, -1)) {
						lua_pop(L, 1);
						return text(Path, "userdata");
					}
					lua_pushvalue(L, -2);
					if (lua_pcall(L, 1, 1, 0) == 0)
						visit(Path, Depth + 1);
					lua_pop(L, 1);
					return;
				}
				default: return text(Path, luaL_typename(L, -1));
				}
			}

			/// Whether the object at the top is new; one that was already visited is named by its first path.
			bool first(const std::string &Path) {
				auto [It, IsNew] = seen.emplace(lua_topointer(L, -1), Path);
				if (!IsNew)
					text(Path, "same as " + It->second);
				return IsNew;
			}

			void visitTable(const std::string &Path, int Depth) {
				if (!first(Path))
					return;
				int Array = lua_objlen(L, -1);
				for (int I = 1; I <= Array && !full(); ++I) {
					lua_rawgeti(L, -1, I);
					visit(Path + "[" + std::to_string(I) + "]", Depth + 1);
					lua_pop(L, 1);
				}
				// The rest in the order of the keys' text. A key that is an object has no text of its own: those are counted.
				std::map<std::string, int> Order;
				int Objects = 0;
				lua_newtable(L);
				int Keys = 0;
				lua_pushnil(L);
				while (lua_next(L, -3)) {
					lua_pop(L, 1);
					int Type = lua_type(L, -1);
					double N = Type == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
					if (Type == LUA_TNUMBER && N >= 1 && N <= Array && N == std::floor(N))
						continue;
					std::string Name;
					if (Type == LUA_TSTRING) {
						Name = "." + std::string(lua_tostring(L, -1));
					} else if (Type == LUA_TNUMBER) {
						char Buffer[40];
						std::snprintf(Buffer, sizeof(Buffer), "[%.17g]", N);
						Name = Buffer;
					} else if (Type == LUA_TBOOLEAN) {
						Name = lua_toboolean(L, -1) ? "[true]" : "[false]";
					} else {
						Objects += 1;
						continue;
					}
					Order[Name] = ++Keys;
					lua_pushvalue(L, -1);
					lua_rawseti(L, -3, Keys);
				}
				for (const auto &[Name, Index] : Order) {
					if (full())
						break;
					lua_rawgeti(L, -1, Index);
					lua_rawget(L, -3);
					visit(Path + Name, Depth + 1);
					lua_pop(L, 1);
				}
				lua_pop(L, 1);
				if (Array == 0 && Order.empty())
					text(Path, "empty table");
				if (Objects)
					number(Path + " keys that are objects", Objects);
			}
		};
	} // namespace

	void Runtime::printed(std::vector<Leaf> Values) {
		std::string Name = "print " + std::to_string(++PrintCalls);
		for (size_t I = 0; I < Values.size(); ++I) {
			Values[I].path = Values.size() == 1 ? Name : Name + " value " + std::to_string(I + 1);
			Printed.push_back(std::move(Values[I]));
		}
	}

	std::map<std::string, std::vector<Leaf>> Runtime::state(size_t Limit) {
		std::map<std::string, std::vector<Leaf>> Out;
		auto Walk = [&](const std::string &Key, const std::string &Path) {
			std::vector<Leaf> &Leaves = Out[Key];
			Walker{L, Leaves, Leaves.size() + Limit, {}}.visit(Path, 0);
		};
		if (!Printed.empty())
			Out["print"].assign(Printed.begin(), Printed.begin() + std::ptrdiff_t(std::min(Printed.size(), Limit)));
		lua_checkstack(L, 8);
		for (int I = 1, Results = lua_gettop(Thread); I <= Results; ++I) {
			lua_rawcheckstack(Thread, 1);
			lua_pushvalue(Thread, I);
			lua_xmove(Thread, L, 1);
			Walk("result", "result " + std::to_string(I));
			lua_pop(L, 1);
		}
		if (LocalsRef < 0)
			return Out;
		lua_getref(L, LocalsRef);
		lua_pushnil(L);
		while (lua_next(L, -2)) {
			std::string Name = lua_tostring(L, -2);
			// A function has no state to compare.
			if (lua_isfunction(L, -1))
				Out[Name].push_back({Name, "function", 0, false, true});
			else
				Walk(Name, Name);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		// A local without a register: the compiler folded it, or the run returned before it.
		std::set<std::string> Missing;
		for (const std::string &Name : TopLocals)
			if (!Out.count(Name))
				Missing.insert(Name);
		for (const std::string &Name : Missing) {
			std::string Bytecode = Luau::compile(Folded + "return " + Name, compileOptions(Options));
			bool IsKnown = Folded.find("local " + Name + " = ") != std::string::npos && luau_load(L, "=folded", Bytecode.data(), Bytecode.size(), 0) == 0 && lua_pcall(L, 0, 1, 0) == 0;
			if (IsKnown)
				Walk(Name, Name);
			else
				Out[Name].push_back({Name, "no value", 0, false, true});
			for (Leaf &Value : Out[Name])
				Value.isFixed = true;
			lua_settop(L, 0);
		}
		lua_rawcheckstack(Thread, 1);
		lua_pushvalue(Thread, LUA_GLOBALSINDEX);
		lua_xmove(Thread, L, 1);
		lua_pushnil(L);
		while (lua_next(L, -2)) {
			if (std::string Name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : ""; !Name.empty() && !lua_isfunction(L, -1) && !Out.count(Name))
				Walk(Name, Name);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		return Out;
	}

	void Runtime::execute() {
		int Status = lua_resume(Thread, nullptr, 0);
		if (Status != LUA_OK && Status != LUA_YIELD)
			throw std::runtime_error(lua_isstring(Thread, -1) ? lua_tostring(Thread, -1) : "runtime error");
	}

	double Runtime::benchmark(int Arg, int Trials) {
		if (BenchRef < 0) {
			execute();
			if (!lua_isfunction(Thread, -1))
				throw std::runtime_error("the chunk must return the function to time");
			BenchRef = lua_ref(Thread, -1);
			lua_settop(Thread, 0);
		}
		double Best = 1e300;
		for (int T = 0; T < Trials; ++T) {
			lua_getref(Thread, BenchRef);
			lua_pushinteger(Thread, Arg);
			auto Start = std::chrono::steady_clock::now();
			int Status = lua_pcall(Thread, 1, 0, 0);
			double Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - Start).count();
			if (Status != LUA_OK)
				throw std::runtime_error(lua_isstring(Thread, -1) ? lua_tostring(Thread, -1) : "runtime error");
			Best = std::min(Best, Seconds);
		}
		return Best;
	}

	int Runtime::requireModule(lua_State *Caller, const std::string &Spec) {
		std::filesystem::path File = resolveModule(Caller, Spec);
		if (File.empty())
			luaL_error(Caller, "require: no module file for '%s' next to the calling file", Spec.c_str());
		std::string Key = File.string();

		lua_getfield(Caller, LUA_REGISTRYINDEX, kModulesKey);
		lua_getfield(Caller, -1, Key.c_str());
		if (!lua_isnil(Caller, -1))
			return 1;
		lua_pop(Caller, 1);

		std::ifstream In(File, std::ios::binary);
		std::stringstream Buf;
		Buf << In.rdbuf();
		std::string Source = Buf.str();
		std::string Bytecode = Luau::compile(Source, compileOptions(Options));
		if (luau_load(Caller, ("=" + Key).c_str(), Bytecode.data(), Bytecode.size(), 0) != 0)
			lua_error(Caller);

		int Offset = int(Modules.size() + 1) * kModuleLineStride;
		std::vector<Function> Loaded;
		collectFunctions(clvalue(Caller->top - 1)->l.p, Loaded);
		for (Function &F : Loaded) {
			F.lineDefined += Offset;
			for (Instr &I : F.code)
				I.line += Offset;
			Functions.push_back(std::move(F));
		}
		Modules.push_back(LoadedModule{Key, File.filename().string(), splitSource(Source)});

		lua_getfield(Caller, LUA_REGISTRYINDEX, kChunksKey);
		lua_pushvalue(Caller, -2);
		lua_rawseti(Caller, -2, int(Modules.size()));
		lua_pop(Caller, 1);
		lua_call(Caller, 0, 1);
		if (lua_isnil(Caller, -1)) {
			lua_pop(Caller, 1);
			lua_pushboolean(Caller, 1);
		}
		lua_pushvalue(Caller, -1);
		lua_setfield(Caller, -3, Key.c_str());
		return 1;
	}

	std::string compilerRemarks(std::string_view Source, const RuntimeOptions &Options) {
		Luau::BytecodeBuilder Builder;
		std::string Text(Source);
		Builder.setDumpFlags(Luau::BytecodeBuilder::Dump_Source | Luau::BytecodeBuilder::Dump_Remarks);
		Builder.setDumpSource(Text);
		try {
			Luau::compileOrThrow(Builder, Text, compileOptions(Options));
		} catch (const std::exception &E) {
			throw std::runtime_error(std::string("compile error: ") + E.what());
		}
		return Builder.dumpSourceRemarks();
	}
} // namespace lms