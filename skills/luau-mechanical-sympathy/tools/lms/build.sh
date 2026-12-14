#!/usr/bin/env bash
# Builds lms. Needs git, CMake 3.16+, Ninja and a C++17 compiler (Windows: MSYS2 ucrt64 gcc).
# LUAU_SRC: a luau-lang/luau checkout at tag 0.743. Cloned into .luau when missing.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
LUAU_SRC="${LUAU_SRC:-$HERE/.luau}"
if [ ! -d "$LUAU_SRC" ]; then
  git clone --depth 1 --branch 0.743 https://github.com/luau-lang/luau.git "$LUAU_SRC"
fi
case "$(uname -s)" in
  MINGW*|MSYS*) export PATH="/c/msys64/ucrt64/bin:/c/Tools/cmake/bin:$PATH" ;;
esac
cmake -S "$HERE" -B "$HERE/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLMS_LUAU_SOURCE="$LUAU_SRC"
cmake --build "$HERE/build" --target lms
echo "built $HERE/build/lms"
