#!/bin/sh
# Builds the recompiled game on Linux -> build-linux/pop-re. Needs a C compiler, CMake, python3, SDL3 (3.4 or later) and gen/ (tools/recompile.py).
# BUILD_DIR selects the build folder, CMAKE_PREFIX_PATH an SDL3 that is not in the system.
set -e
cd "$(dirname "$0")/.."
B="${BUILD_DIR:-build-linux}"
python3 tools/make_lang.py          # lang/*.txt -> src/ui/lang_data.c
cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release
cmake --build "$B" -j "$(nproc 2>/dev/null || echo 4)"
