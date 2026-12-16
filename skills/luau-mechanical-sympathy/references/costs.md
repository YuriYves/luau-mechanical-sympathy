# Costs

1 VM cycle = `LOADNIL` = 1.25 ns. Roblox Studio (Luau 0.750), interpreter (no `--!native`), measured in a Pentium G3250 3.2 GHz.
That is `LOADNIL` timed alone, like every row below. Real code built from the same instructions runs about 11% faster than the sum of its rows, so `lms`, which predicts whole programs, converts cycles to time at 1.117 ns per cycle. Both numbers come from the same machine.
DUR. is the best throughput time of many runs, measured with the instruction in a realistic short sequence. VM cycles are the same numbers divided by `LOADNIL`, so they move less between machines than nanoseconds do, but the ratios are not fixed: memory, branch prediction and engine calls scale differently on other CPUs, especially phones.

How to read it:
- Use it for orders of magnitude and for pricing a hot loop, not to choose between two operations that differ by less than about 1 ns. Rows were measured in separate runs, so small inversions (`Enum.Material.Plastic` below `GETIMPORT`, which is what it compiles to) are noise.
- Allocating instructions (`NEWTABLE`, `DUPTABLE`, `NEWCLOSURE`, `CONCAT`) exclude the collector. Add the allocation row of the last table for the real cost: for an empty table (48 bytes), creating it costs about 19 ns and the collector's share adds several times that.
- Loops with an empty body rank generalized iteration (`for k, v in t`) last, but loops that do work rank it first: summing 64 items took 510 ns that way, 529 ns with `pairs` and 557 ns with `ipairs`. `lms` charges the in-context step.
- `FASTCALL` rows price the builtin when it succeeds, which skips the argument setup and the fallback `CALL` that follow it.
- `Vector3` members (`.Magnitude`, `:Dot`) go through handlers the engine registers for the `vector` type; the `vector.*` library is a VM builtin. That difference is Roblox's, not Luau's.
- The interpreter only. Under `--!native` most rows shrink and their order changes.

## Bytecode

| OP | DUR. (≤) | VM Cycles |
| :-- | --: | --: |
| `JUMP` | 1.03 ns | 0.821 |
| `LOADNIL` | 1.25 ns | 1.000 |
| `MOVE` | 1.43 ns | 1.143 |
| `LOADN` | 1.53 ns | 1.225 |
| `LOADK` | 1.70 ns | 1.362 |
| `JUMPXEQKNIL` | 1.79 ns | 1.430 |
| `MOVE` (dependent chain) | 1.80 ns | 1.442 |
| `JUMPIF` | 2.06 ns | 1.647 |
| `NOT` | 2.08 ns | 1.667 |
| `SETUPVAL` | 2.15 ns | 1.717 |
| `ANDK` | 2.16 ns | 1.731 |
| `JUMPBACK` | 2.19 ns | 1.754 |
| `MINUS` | 2.21 ns | 1.765 |
| `GETUPVAL` | 2.25 ns | 1.796 |
| `GETIMPORT` | 2.27 ns | 1.812 |
| `ORK` | 2.39 ns | 1.915 |
| `LENGTH` (string) | 2.41 ns | 1.931 |
| `ADDK` | 2.47 ns | 1.972 |
| `SUBK` | 2.47 ns | 1.979 |
| `SUBRK` | 2.48 ns | 1.983 |
| `JUMPIFNOT` | 2.48 ns | 1.983 |
| `SUB` | 2.53 ns | 2.024 |
| `AND` | 2.55 ns | 2.041 |
| `SUB` (dependent chain) | 2.57 ns | 2.055 |
| `JUMPIFNOTLT` | 2.59 ns | 2.069 |
| `JUMPIFNOTLE` | 2.68 ns | 2.141 |
| `GETTABLEN` | 2.70 ns | 2.156 |
| `ADD` (dependent chain) | 2.78 ns | 2.227 |
| `MULK` | 2.79 ns | 2.229 |
| `JUMPXEQKB` | 2.81 ns | 2.245 |
| `OR` | 2.84 ns | 2.271 |
| `POWK` (^2) | 2.86 ns | 2.288 |
| `ADD` | 2.87 ns | 2.296 |
| `JUMPXEQKS` | 2.88 ns | 2.300 |
| `FORGPREP` | 3.05 ns | 2.443 |
| `MUL` | 3.09 ns | 2.472 |
| `MUL` (dependent chain) | 3.11 ns | 2.485 |
| `GETGLOBAL` | 3.14 ns | 2.509 |
| `JUMPIFNOTEQ` | 3.20 ns | 2.563 |
| `JUMPIFNOTLT` (alternating) | 3.29 ns | 2.632 |
| `FORNLOOP` | 3.34 ns | 2.669 |
| `JUMPIF` (taken) | 3.36 ns | 2.686 |
| `SETTABLEN` | 3.44 ns | 2.750 |
| `SETGLOBAL` | 3.46 ns | 2.769 |
| `LOADB` | 3.49 ns | 2.794 |
| `ADD` (vector) | 3.56 ns | 2.848 |
| `JUMPIFNOTLT` (taken) | 3.73 ns | 2.985 |
| `JUMPIFNOT` (taken) | 3.89 ns | 3.111 |
| `POWK` (^3) | 4.00 ns | 3.201 |
| `MUL` (vector) | 4.09 ns | 3.274 |
| `DIV` | 4.31 ns | 3.449 |
| `DIVK` | 4.32 ns | 3.454 |
| `DIVRK` | 4.32 ns | 3.457 |
| `DIV` (dependent chain) | 4.34 ns | 3.470 |
| `POWK` (^0.5) | 4.41 ns | 3.525 |
| `JUMPXEQKN` (taken) | 4.43 ns | 3.547 |
| `JUMPIFNOTEQ` (taken) | 4.48 ns | 3.580 |
| `GETTABLEKS` (vector .X) | 4.52 ns | 3.616 |
| `GETTABLEKS` | 4.54 ns | 3.634 |
| `LENGTH` (small table) | 4.71 ns | 3.768 |
| `SETTABLEKS` | 4.77 ns | 3.817 |
| `GETTABLE` | 4.87 ns | 3.892 |
| `IDIVK` | 5.19 ns | 4.155 |
| `FORGLOOP` (ipairs) | 5.25 ns | 4.201 |
| `SETTABLE` | 5.32 ns | 4.258 |
| `x=(a==b) JUMPIFEQ+LOADB` | 5.40 ns | 4.316 |
| `FORGLOOP` (pairs) | 5.48 ns | 4.387 |
| `FORNPREP` | 5.62 ns | 4.497 |
| `IDIV` (dependent chain) | 5.65 ns | 4.519 |
| `MODK` | 5.90 ns | 4.717 |
| `IDIV` | 5.99 ns | 4.793 |
| `MOD` | 6.01 ns | 4.810 |
| `LENGTH` | 6.34 ns | 5.067 |
| `DUPCLOSURE` | 6.54 ns | 5.230 |
| `FORGLOOP` (for k, v in t, 8 array + 2 hash items) | 6.73 ns | 5.386 |
| `GETTABLEKS` (missing key) | 7.00 ns | 5.599 |
| `FASTCALL1` (table.clear) | 7.19 ns | 5.753 |
| `FORGLOOP` (for k, v in t, empty body) | 7.28 ns | 5.823 |
| `FASTCALL1` (math.floor) | 7.51 ns | 6.009 |
| `FASTCALL1` (type) | 7.53 ns | 6.019 |
| `FASTCALL1` (string.len) | 7.57 ns | 6.053 |
| `FASTCALL1` (math.sqrt) | 7.61 ns | 6.086 |
| `FASTCALL1` (math.abs) | 7.63 ns | 6.101 |
| `x=(a<b) JUMPIFLT+LOADB` | 7.97 ns | 6.376 |
| `FASTCALL2` (bit32.band) | 8.41 ns | 6.729 |
| `FASTCALL2K` (math.max(a,1)) | 8.41 ns | 6.730 |
| `FASTCALL2` (vector.dot) | 8.42 ns | 6.732 |
| `FASTCALL2` (math.max) | 8.47 ns | 6.772 |
| `FASTCALL1` (vector.magnitude) | 8.87 ns | 7.096 |
| `MOD` (dependent chain) | 8.91 ns | 7.128 |
| `FASTCALL3` (math.clamp) | 9.05 ns | 7.242 |
| `NAMECALL` | 9.41 ns | 7.525 |
| `FASTCALL2` (rawget) | 9.61 ns | 7.690 |
| `FASTCALL2K` (string.byte) | 10.33 ns | 8.260 |
| `FASTCALL1` (typeof) | 10.58 ns | 8.464 |
| `GETTABLE` (string key) | 10.61 ns | 8.489 |
| `FASTCALL3` (Vector3.new) | 10.65 ns | 8.522 |
| `SETTABLE` (string key) | 11.03 ns | 8.822 |
| `CALL+RETURN` (Lua 1->1) | 13.52 ns | 10.815 |
| `CALL+RETURN` (Lua 0->0) | 13.81 ns | 11.049 |
| `CALL+RETURN` (Lua 2->2) | 14.57 ns | 11.651 |
| `CALL+RETURN` (Lua 3->1) | 14.74 ns | 11.790 |
| `NAMECALL` (__index) | 14.92 ns | 11.937 |
| `FASTCALL1` (math.sin) | 18.82 ns | 15.053 |
| `NEWTABLE` | 19.05 ns | 15.240 |
| `CALL` (C select) | 19.91 ns | 15.927 |
| `NEWCLOSURE` | 22.42 ns | 17.929 |
| `CALL+RETURN` (vararg local p,q=...) | 22.50 ns | 17.993 |
| `CALL+RETURN` (vararg ...) | 22.86 ns | 18.286 |
| `GETTABLEKS` (__index) | 23.33 ns | 18.661 |
| `FASTCALL3` (string.sub(s,1,2)) | 25.54 ns | 20.430 |
| `CALL` (C next) | 26.40 ns | 21.116 |
| `DUPTABLE` | 29.68 ns | 23.743 |
| `NAMECALL+CALL` (string :len) | 29.85 ns | 23.878 |
| `GETTABLEKS` (vector .Magnitude) | 34.08 ns | 27.255 |
| `DUPTABLE` (2 const) | 34.95 ns | 27.956 |
| `NAMECALL+CALL` (vector :Dot) | 35.19 ns | 28.145 |
| `CONCAT` (2 short) | 35.97 ns | 28.772 |
| `pairs() call + FORGPREP_NEXT` | 36.55 ns | 29.237 |
| `ipairs() call + FORGPREP_INEXT` | 36.56 ns | 29.243 |
| `CONCAT` (3 short) | 37.88 ns | 30.294 |
| `pcall(f0) total` | 42.37 ns | 33.887 |
| `POW` | 47.18 ns | 37.740 |
| `POW` (a^k, k=2 var) | 47.62 ns | 38.088 |
| `POWK` (^1.7 generic) | 48.43 ns | 38.736 |
| `POWK` (^4 generic) | 48.63 ns | 38.893 |
| `NAMECALL+CALL` (string :byte) | 49.57 ns | 39.649 |
| `POW` (dependent chain) | 54.48 ns | 43.573 |
| `NEWTABLE+SETLIST` ({a, b, c, d}) | 66.68 ns | 53.336 |
| `FASTCALL1` (tostring(a) number) | 75.64 ns | 60.497 |
| `FASTCALL1` (table.create) | 76.41 ns | 61.117 |
| `CONCAT` (14 parts, 35 chars) | 113.96 ns | 91.146 |

## Roblox API

Per operation on Instances outside the DataModel, in Edit mode, including the bytecode of the expression. Writes to parts in the Workspace cost more: physics, the spatial index, replication and change events react to them.
| Operation | DUR. (≤) | VM Cycles |
| :-- | --: | --: |
| `Enum.Material.Plastic` | 1.93 ns | 1.5 |
| `workspace (global)` | 2.74 ns | 2.2 |
| `cf.X` | 5.11 ns | 4.1 |
| `cf.LookVector` | 7.43 ns | 5.9 |
| `cf.Position` | 7.86 ns | 6.3 |
| `typeof(part)` | 18.57 ns | 14.9 |
| `cf * v` | 36.23 ns | 29.0 |
| `cf + v` | 42.41 ns | 33.9 |
| `cf:PointToObjectSpace(v)` | 50.59 ns | 40.5 |
| `cf * cf2` | 50.66 ns | 40.5 |
| `Color3.new` | 52.20 ns | 41.8 |
| `Color3.fromRGB` | 63.78 ns | 51.0 |
| `CFrame.new(a,2,3)` | 65.87 ns | 52.7 |
| `cf:Inverse()` | 80.81 ns | 64.6 |
| `cf:ToObjectSpace(cf2)` | 92.20 ns | 73.7 |
| `get Size` | 96.50 ns | 77.2 |
| `get Anchored` | 96.61 ns | 77.3 |
| `get Transparency` | 96.83 ns | 77.5 |
| `get Position` | 104.98 ns | 84.0 |
| `IsA BasePart` | 127.80 ns | 102.2 |
| `get Color` | 135.41 ns | 108.3 |
| `part.Position.X` | 135.43 ns | 108.3 |
| `get CFrame` | 142.87 ns | 114.3 |
| `get Parent` | 144.10 ns | 115.3 |
| `get Name` | 162.09 ns | 129.6 |
| `set Transparency` | 167.00 ns | 133.6 |
| `set Color` | 173.62 ns | 138.9 |
| `set CFrame` | 183.38 ns | 146.7 |
| `FindFirstChild miss` | 184.37 ns | 147.5 |
| `GetFullName` | 184.53 ns | 147.6 |
| `CFrame.Angles` | 191.29 ns | 153.0 |
| `GetAttribute` | 193.19 ns | 154.5 |
| `get child by name model.C5` | 206.30 ns | 165.0 |
| `set Position` | 214.15 ns | 171.3 |
| `cf:Lerp(cf2,0.5)` | 215.23 ns | 172.1 |
| `FindFirstChildOfClass` | 222.47 ns | 177.9 |
| `FindFirstChild hit` | 233.31 ns | 186.6 |
| `set Name` | 240.34 ns | 192.2 |
| `SetAttribute` | 327.89 ns | 262.3 |
| `GetService` | 390.08 ns | 312.0 |
| `get event part.Touched` | 448.07 ns | 358.4 |
| `GetChildren (11)` | 561.01 ns | 448.7 |
| `GetDescendants (11)` | 570.39 ns | 456.2 |
| `set Anchored` | 771.25 ns | 616.9 |
| `Instance.new Part` | 2614.87 ns | 2091.5 |
| `Clone part` | 19542.42 ns | 15630.8 |

## Building strings

What each step of building a string costs, fitted on 43 loops timed in Studio and already in the scale of real code (hence 1.117 ns per cycle). They add up: `'item' .. i` with a 2-digit number is one `..`, two pieces, one number and 8 bytes hashed (the number's 2 and the result's 6). Allocating the string, when it did not exist yet, comes on top.
| Step | Extra | VM Cycles |
| :-- | --: | --: |
| one `..` expression, however many pieces | 13.7 ns | 12.2 |
| each piece | 3.8 ns | 3.4 |
| hashing the result, per byte, when it is under 32 bytes | 1.6 ns | 1.5 |
| hashing a longer result, per 12 bytes (the last 20 to 31 go byte by byte) | 3.6 ns | 3.2 |
| a number among the pieces, before hashing it | 40.7 ns | 36.4 |
| a number that is not an integer, extra | 30.6 ns | 27.4 |
| one `string.format` or interpolated string | 49.0 ns | 43.9 |
| a number inserted with `{n}`, `%s` or `%*` | 20.8 ns | 18.7 |
| a value printed with `%d`, `%x`, `%c` | 116.7 ns | 104.5 |
| a value printed with `%f`, `%g`, `%e` | 394.6 ns | 353.3 |
| one `table.concat` | 26.4 ns | 23.6 |
| a number in the table, before hashing it | 47.4 ns | 42.4 |
| each string copied by `string.format` or `table.concat`, separators included | 5.7 ns | 5.1 |

## Runtime penalties

Costs the bytecode does not show. `lms` detects them while it runs the code.
| Event | Extra | VM Cycles |
| :-- | --: | --: |
| `__index` table, per level | 16.8 ns | 13.4 |
| `__index` on NAMECALL, first level | 6.3 ns | 5.0 |
| `__index` function (plus its body) | 11.9 ns | 9.5 |
| Vector3 member through its metatable (`.Magnitude`, `:Dot`) | 26.7 ns | 21.4 |
| numeric key outside the array part | 14.0 ns | 11.2 |
| mispredicted branch | 13.0 ns | 10.4 |
| subnormal float operand | 55.0 ns | 44.0 |
| Lua call inside a real loop (CALL + RETURN) | 19.0 ns | 15.2 |
| allocation, GC included | 1.39 ns per byte + 45 ns per extra block | |