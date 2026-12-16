#!/usr/bin/env bash
# Builds lms. Needs git, CMake 3.16+, Ninja and a C++17 compiler (Windows: MSYS2 ucrt64 gcc).
# Arguments go to CMake, such as -DCMAKE_EXE_LINKER_FLAGS=-static.
# LUAU_SRC: a luau-lang/luau checkout. Cloned into .luau at LUAU_TAG when missing, and moved to LUAU_TAG when it is a checkout of another version.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
LUAU_TAG="0.750"
LUAU_SRC="${LUAU_SRC:-$HERE/.luau}"
if [ ! -d "$LUAU_SRC" ]; then
	git clone --depth 1 --branch "$LUAU_TAG" https://github.com/luau-lang/luau.git "$LUAU_SRC"
elif [ -d "$LUAU_SRC/.git" ] && [ "$(git -C "$LUAU_SRC" describe --tags 2>/dev/null)" != "$LUAU_TAG" ]; then
	git -C "$LUAU_SRC" fetch --depth 1 origin tag "$LUAU_TAG"
	git -C "$LUAU_SRC" checkout --quiet "$LUAU_TAG"
fi
case "$(uname -s)" in
	MINGW*|MSYS*) export PATH="/c/msys64/ucrt64/bin:/c/Tools/cmake/bin:$PATH" ;;
esac
cmake -S "$HERE" -B "$HERE/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLMS_LUAU_SOURCE="$LUAU_SRC" "$@"
cmake --build "$HERE/build" --target lms
echo "built $HERE/build/lms"
