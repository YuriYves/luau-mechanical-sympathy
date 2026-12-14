# Costs

1 VM cycle = `LOADNIL` = 1.226 ns. Roblox Studio, interpreter (no `--!native`), measured in a Pentium G3250 3.2 GHz.
DUR. is the best throughput time of many runs, measured with the instruction in a realistic short sequence. VM cycles are the same numbers divided by `LOADNIL`, so they move less between machines than nanoseconds do, but the ratios are not fixed: memory, branch prediction and engine calls scale differently on other CPUs, especially phones.

How to read it:
- Use it for orders of magnitude and for pricing a hot loop, not to choose between two operations that differ by less than about 1 ns. Rows were measured in separate runs, so small inversions (`Enum.Material.Plastic` below `GETIMPORT`, which is what it compiles to) are noise.
- Allocating instructions (`NEWTABLE`, `DUPTABLE`, `NEWCLOSURE`, `CONCAT`) exclude the collector. Add the allocation row of the last table for the real cost: for an empty table (48 bytes), creating it costs about 18 ns and the collector's share adds several times that.
- `FASTCALL` rows price the builtin when it succeeds, which skips the argument setup and the fallback `CALL` that follow it.
- `Vector3` members (`.Magnitude`, `:Dot`) go through handlers the engine registers for the `vector` type; the `vector.*` library is a VM builtin. That difference is Roblox's, not Luau's.
- The interpreter only. Under `--!native` most rows shrink and their order changes.

## Bytecode

| OP | DUR. (≤) | VM Cycles |
| :-- | --: | --: |
| `JUMP` | 1.19 ns | 0.970 |
| `LOADNIL` | 1.23 ns | 1.000 |
| `MOVE` | 1.44 ns | 1.178 |
| `LOADN` | 1.54 ns | 1.253 |
| `LOADK` | 1.69 ns | 1.379 |
| `MOVE` (dependent chain) | 1.79 ns | 1.461 |
| `JUMPXEQKNIL` | 1.82 ns | 1.483 |
| `NOT` | 2.02 ns | 1.650 |
| `JUMPIF` | 2.06 ns | 1.683 |
| `SETUPVAL` | 2.15 ns | 1.751 |
| `ANDK` | 2.17 ns | 1.767 |
| `GETUPVAL` | 2.23 ns | 1.815 |
| `MINUS` | 2.25 ns | 1.835 |
| `JUMPBACK` | 2.37 ns | 1.931 |
| `JUMPIFNOT` | 2.38 ns | 1.944 |
| `ORK` | 2.39 ns | 1.950 |
| `LENGTH` (string) | 2.42 ns | 1.977 |
| `GETIMPORT` | 2.45 ns | 2.001 |
| `SUBRK` | 2.47 ns | 2.015 |
| `SUBK` | 2.48 ns | 2.022 |
| `SUB` | 2.56 ns | 2.086 |
| `AND` | 2.58 ns | 2.105 |
| `JUMPIFNOTLT` | 2.59 ns | 2.111 |
| `JUMPIFNOTLE` | 2.67 ns | 2.176 |
| `SUB` (dependent chain) | 2.68 ns | 2.187 |
| `ADDK` | 2.68 ns | 2.190 |
| `MULK` | 2.69 ns | 2.198 |
| `GETTABLEN` | 2.72 ns | 2.216 |
| `JUMPXEQKB` | 2.80 ns | 2.286 |
| `ADD` | 2.81 ns | 2.295 |
| `ADD` (dependent chain) | 2.84 ns | 2.318 |
| `JUMPXEQKS` | 2.87 ns | 2.340 |
| `OR` | 2.87 ns | 2.343 |
| `POWK` (^2) | 2.87 ns | 2.344 |
| `MUL` (dependent chain) | 3.10 ns | 2.532 |
| `MUL` | 3.11 ns | 2.537 |
| `GETGLOBAL` | 3.16 ns | 2.580 |
| `JUMPIFNOTEQ` | 3.20 ns | 2.607 |
| `JUMPIF` (taken) | 3.35 ns | 2.736 |
| `LOADB` | 3.43 ns | 2.798 |
| `SETTABLEN` | 3.44 ns | 2.804 |
| `FORNLOOP` | 3.47 ns | 2.832 |
| `SETGLOBAL` | 3.49 ns | 2.845 |
| `JUMPIFNOTLT` (alternating) | 3.55 ns | 2.897 |
| `ADD` (vector) | 3.56 ns | 2.904 |
| `JUMPIFNOTLT` (taken) | 3.74 ns | 3.054 |
| `JUMPIFNOT` (taken) | 3.91 ns | 3.194 |
| `MUL` (vector) | 4.07 ns | 3.321 |
| `POWK` (^3) | 4.10 ns | 3.348 |
| `DIVRK` | 4.33 ns | 3.536 |
| `DIVK` | 4.34 ns | 3.537 |
| `DIV` | 4.38 ns | 3.574 |
| `JUMPXEQKN` (taken) | 4.40 ns | 3.593 |
| `POWK` (^0.5) | 4.43 ns | 3.611 |
| `GETTABLEKS` (vector .X) | 4.44 ns | 3.622 |
| `DIV` (dependent chain) | 4.44 ns | 3.625 |
| `JUMPIFNOTEQ` (taken) | 4.49 ns | 3.659 |
| `GETTABLEKS` | 4.53 ns | 3.697 |
| `SETTABLEKS` | 4.77 ns | 3.891 |
| `GETTABLE` | 4.88 ns | 3.980 |
| `LENGTH` (small table) | 5.02 ns | 4.097 |
| `FORGLOOP` (ipairs) | 5.18 ns | 4.229 |
| `IDIVK` | 5.20 ns | 4.246 |
| `FORNPREP` | 5.27 ns | 4.298 |
| `SETTABLE` | 5.37 ns | 4.378 |
| `x=(a==b) JUMPIFEQ+LOADB` | 5.40 ns | 4.407 |
| `FORGLOOP` (for k, v in t) | 5.47 ns | 4.460 |
| `FORGLOOP` (pairs) | 5.53 ns | 4.512 |
| `IDIV` (dependent chain) | 5.72 ns | 4.663 |
| `MODK` | 5.91 ns | 4.819 |
| `MOD` | 6.01 ns | 4.905 |
| `IDIV` | 6.08 ns | 4.964 |
| `LENGTH` | 6.23 ns | 5.082 |
| `DUPCLOSURE` | 6.52 ns | 5.322 |
| `GETTABLEKS` (missing key) | 6.95 ns | 5.667 |
| `FASTCALL1` (math.abs) | 7.49 ns | 6.115 |
| `FASTCALL1` (math.sqrt) | 7.52 ns | 6.137 |
| `FASTCALL1` (type) | 7.54 ns | 6.152 |
| `FASTCALL1` (math.floor) | 7.55 ns | 6.156 |
| `FASTCALL1` (string.len) | 7.65 ns | 6.245 |
| `x=(a<b) JUMPIFLT+LOADB` | 7.95 ns | 6.489 |
| `FASTCALL2` (math.max) | 8.39 ns | 6.843 |
| `FASTCALL2K` (math.max(a,1)) | 8.41 ns | 6.865 |
| `FASTCALL2` (bit32.band) | 8.42 ns | 6.872 |
| `FASTCALL2` (vector.dot) | 8.60 ns | 7.016 |
| `FASTCALL1` (vector.magnitude) | 8.79 ns | 7.174 |
| `MOD` (dependent chain) | 8.96 ns | 7.310 |
| `FASTCALL3` (math.clamp) | 9.12 ns | 7.443 |
| `NAMECALL` | 9.41 ns | 7.678 |
| `FASTCALL2` (rawget) | 9.83 ns | 8.017 |
| `FASTCALL1` (typeof) | 10.55 ns | 8.609 |
| `FASTCALL3` (Vector3.new) | 10.58 ns | 8.628 |
| `FASTCALL2K` (string.byte) | 10.61 ns | 8.658 |
| `GETTABLE` (string key) | 10.64 ns | 8.680 |
| `SETTABLE` (string key) | 11.04 ns | 9.010 |
| `FORGPREP` | 12.62 ns | 10.299 |
| `CALL+RETURN` (Lua 1->1) | 13.32 ns | 10.863 |
| `CALL+RETURN` (Lua 0->0) | 13.74 ns | 11.213 |
| `CALL+RETURN` (Lua 3->1) | 14.90 ns | 12.152 |
| `CALL+RETURN` (Lua 2->2) | 15.01 ns | 12.247 |
| `NAMECALL` (__index) | 16.47 ns | 13.439 |
| `NEWTABLE` | 17.79 ns | 14.510 |
| `FASTCALL1` (math.sin) | 19.47 ns | 15.880 |
| `CALL` (C select) | 19.93 ns | 16.262 |
| `CALL+RETURN` (vararg local p,q=...) | 22.35 ns | 18.231 |
| `NEWCLOSURE` | 22.47 ns | 18.335 |
| `CALL+RETURN` (vararg ...) | 23.04 ns | 18.800 |
| `GETTABLEKS` (__index) | 23.39 ns | 19.085 |
| `FASTCALL3` (string.sub(s,1,2)) | 25.10 ns | 20.476 |
| `CALL` (C next) | 26.68 ns | 21.763 |
| `DUPTABLE` | 29.25 ns | 23.863 |
| `NAMECALL+CALL` (string :len) | 29.61 ns | 24.156 |
| `GETTABLEKS` (vector .Magnitude) | 34.54 ns | 28.182 |
| `NAMECALL+CALL` (vector :Dot) | 34.55 ns | 28.186 |
| `CONCAT` (2 short) | 35.67 ns | 29.103 |
| `pairs() call + FORGPREP_NEXT` | 36.48 ns | 29.761 |
| `DUPTABLE` (2 const) | 36.95 ns | 30.142 |
| `CONCAT` (3 short) | 37.51 ns | 30.603 |
| `ipairs() call + FORGPREP_INEXT` | 37.55 ns | 30.631 |
| `pcall(f0) total` | 41.37 ns | 33.754 |
| `POW` | 47.45 ns | 38.707 |
| `POW` (a^k, k=2 var) | 47.65 ns | 38.877 |
| `POWK` (^4 generic) | 49.13 ns | 40.082 |
| `NAMECALL+CALL` (string :byte) | 49.28 ns | 40.203 |
| `POWK` (^1.7 generic) | 49.66 ns | 40.515 |
| `POW` (dependent chain) | 54.56 ns | 44.515 |
| `NEWTABLE+SETLIST` ({a, b, c, d}) | 66.77 ns | 54.473 |
| `FASTCALL1` (tostring(a) number) | 75.25 ns | 61.390 |
| `CONCAT` (14 parts, 35 chars) | 139.30 ns | 113.641 |

## Roblox API

Per operation on Instances outside the DataModel, in Edit mode, including the bytecode of the expression. Writes to parts in the Workspace cost more: physics, the spatial index, replication and change events react to them.
| Operation | DUR. (≤) | VM Cycles |
| :-- | --: | --: |
| `Enum.Material.Plastic` | 1.93 ns | 1.6 |
| `workspace (global)` | 2.74 ns | 2.2 |
| `cf.X` | 5.11 ns | 4.2 |
| `cf.LookVector` | 7.43 ns | 6.1 |
| `cf.Position` | 7.86 ns | 6.4 |
| `typeof(part)` | 18.57 ns | 15.1 |
| `cf * v` | 36.23 ns | 29.6 |
| `cf + v` | 42.41 ns | 34.6 |
| `cf:PointToObjectSpace(v)` | 50.59 ns | 41.3 |
| `cf * cf2` | 50.66 ns | 41.3 |
| `Color3.new` | 52.20 ns | 42.6 |
| `Color3.fromRGB` | 63.78 ns | 52.0 |
| `CFrame.new(a,2,3)` | 65.87 ns | 53.7 |
| `cf:Inverse()` | 80.81 ns | 65.9 |
| `cf:ToObjectSpace(cf2)` | 92.20 ns | 75.2 |
| `get Size` | 96.50 ns | 78.7 |
| `get Anchored` | 96.61 ns | 78.8 |
| `get Transparency` | 96.83 ns | 79.0 |
| `get Position` | 104.98 ns | 85.6 |
| `IsA BasePart` | 127.80 ns | 104.3 |
| `get Color` | 135.41 ns | 110.5 |
| `part.Position.X` | 135.43 ns | 110.5 |
| `get CFrame` | 142.87 ns | 116.6 |
| `get Parent` | 144.10 ns | 117.6 |
| `get Name` | 162.09 ns | 132.2 |
| `set Transparency` | 167.00 ns | 136.2 |
| `set Color` | 173.62 ns | 141.6 |
| `set CFrame` | 183.38 ns | 149.6 |
| `FindFirstChild miss` | 184.37 ns | 150.4 |
| `GetFullName` | 184.53 ns | 150.5 |
| `CFrame.Angles` | 191.29 ns | 156.1 |
| `GetAttribute` | 193.19 ns | 157.6 |
| `get child by name model.C5` | 206.30 ns | 168.3 |
| `set Position` | 214.15 ns | 174.7 |
| `cf:Lerp(cf2,0.5)` | 215.23 ns | 175.6 |
| `FindFirstChildOfClass` | 222.47 ns | 181.5 |
| `FindFirstChild hit` | 233.31 ns | 190.3 |
| `set Name` | 240.34 ns | 196.1 |
| `SetAttribute` | 327.89 ns | 267.5 |
| `GetService` | 390.08 ns | 318.2 |
| `get event part.Touched` | 448.07 ns | 365.5 |
| `GetChildren (11)` | 561.01 ns | 457.7 |
| `GetDescendants (11)` | 570.39 ns | 465.3 |
| `set Anchored` | 771.25 ns | 629.2 |
| `Instance.new Part` | 2614.87 ns | 2133.3 |
| `Clone part` | 19542.42 ns | 15943.2 |

## Runtime penalties

Costs the bytecode does not show. `lms` detects them while it runs the code.
| Event | Extra | VM Cycles |
| :-- | --: | --: |
| `__index` table, per level | 16.8 ns | 13.7 |
| `__index` on NAMECALL, first level | 6.3 ns | 5.1 |
| `__index` function (plus its body) | 11.9 ns | 9.7 |
| Vector3 member through its metatable (`.Magnitude`, `:Dot`) | 26.7 ns | 21.8 |
| numeric key outside the array part | 14.0 ns | 11.4 |
| mispredicted branch | 13.0 ns | 10.6 |
| subnormal float operand | 55.0 ns | 44.9 |
| Lua call inside a real loop (CALL + RETURN) | 19.0 ns | 15.5 |
| allocation, GC included | 1.39 ns per byte + 45 ns per extra block | |