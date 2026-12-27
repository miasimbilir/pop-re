#!/bin/sh
# Builds the recompiled game on macOS -> build-macos/pop-re. Needs the Xcode command line tools, CMake, python3, SDL3 (3.4 or later) and gen/
# (tools/recompile.py).
#   SDL3_SRC=<folder>      SDL3 source code: builds SDL3 first, so that the program runs on macOS 11 and later (a Homebrew SDL3 needs the
#                          macOS version it was built on)
#   ARCHS="arm64;x86_64"   universal program (default: only this computer's processor)
#   BUILD_DIR selects the build folder, CFLAGS adds compiler options.
set -e
cd "$(dirname "$0")/.."
B="${BUILD_DIR:-build-macos}"
ARCHS="${ARCHS:-$(uname -m)}"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
if [ -n "$SDL3_SRC" ]; then
  PREFIX="$PWD/build-macos-sdl/install"
  cmake -S "$SDL3_SRC" -B build-macos-sdl -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 "-DCMAKE_OSX_ARCHITECTURES=$ARCHS" \
    "-DCMAKE_INSTALL_PREFIX=$PREFIX" -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
  cmake --build build-macos-sdl --target install -j "$JOBS"
  SDL3_ARG="-DSDL3_DIR=$PREFIX/lib/cmake/SDL3"      # also replaces another SDL3 remembered from an earlier build
fi
python3 tools/make_lang.py          # lang/*.txt -> src/ui/lang_data.c
cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 "-DCMAKE_OSX_ARCHITECTURES=$ARCHS" ${SDL3_ARG:+"$SDL3_ARG"}
cmake --build "$B" -j "$JOBS"
