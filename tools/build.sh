#!/bin/sh
# Builds the recompiled game on Windows (Git Bash, VS 2022 Build Tools). BUILD_DIR selects the build folder, GEN_DIR the translated code.
set -e
cd "$(dirname "$0")/.."
B="${BUILD_DIR:-build}"
[ -f tools/make_lang.py ] && py -3 tools/make_lang.py   # lang/*.txt -> src/ui/lang_data.c
CM="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
[ -f "$B/CMakeCache.txt" ] || "$CM" -S . -B "$B" -G "Visual Studio 17 2022" -A x64 ${GEN_DIR:+-DGEN_DIR="$(cygpath -m "$(cd "$GEN_DIR" && pwd)")"}
"$CM" --build "$B" --config Release -- -m -v:m -nologo
