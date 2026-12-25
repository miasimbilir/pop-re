#!/bin/sh
# All tests. Usage: sh tests/run.sh [quick|full]   (default: quick, about 6 minutes per release after the first build; full: many more random cases)
#   BUILD=<folder>    build folder (default build-tests)      GEN_DIR=<folder>  translated code to test (default gen)
#   SKIP_BUILD=1          use the programs of the last run: then several releases can be tested at the same time
#   VERSIONS="v10 v14"   releases of the game (default: every one that is translated)
# 1 interpreter against the host processor   2 interpreter rules   3 block table and instruction forms of the translated code
# 4 translated code against the interpreter from random states     5 the whole game on both engines with the same input
# Parts 3-5 need the game in original/ (tools/versions.py) and translated code. Exit code 0 = everything passed.
cd "$(dirname "$0")/.." || exit 2
B="${BUILD:-build-tests}"
GEN="${GEN_DIR:-gen}"
case "${1:-quick}" in
    full)  NATIVE=400; FUZZ=100; MONKEY=6 ;;
    quick) NATIVE=40; FUZZ=8; MONKEY=1 ;;
    *) echo "usage: sh tests/run.sh [quick|full]"; exit 2 ;;
esac
CM="/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
mkdir -p "$B"
FAILED=""
build() {   # platform, folder
    "$CM" -S tests -B "$B/$2" -G "Visual Studio 17 2022" -A "$1" -DGEN_DIR="$(cygpath -m "$(cd "$GEN" && pwd)")" > "$B/$2.log" 2>&1 &&
    "$CM" --build "$B/$2" --config Release -- -m -v:m -nologo >> "$B/$2.log" 2>&1 && return
    echo "BUILD FAILED ($2):"; grep -E "error|Error" "$B/$2.log" | head -20
    FAILED="$FAILED build-$2"
}
check() {   # name, command ...
    name=$1; shift
    echo "== $name"
    "$@" || { echo "FAILED: $name"; FAILED="$FAILED $name"; }
}
[ -n "$SKIP_BUILD" ] || { build Win32 x86; build x64 x64; }
X86="$B/x86/Release"; X64="$B/x64/Release"
[ -x "$X86/cpu_native.exe" ] && check native "$X86/cpu_native.exe" $NATIVE 1 "$B/covered.txt"
[ -x "$X64/cpu_rules.exe" ] && check rules "$X64/cpu_rules.exe" speed
GAME="$(py -3 -c "import sys; sys.path.insert(0, 'tools'); import versions; print(versions.exe_of('v10')); print(versions.exe_of('v11'))" | tr -d '\r')"
[ -x "$X64/fixes_test.exe" ] && check fixes "$X64/fixes_test.exe" "$(echo "$GAME" | head -1)" "$(echo "$GAME" | tail -1)"
for V in ${VERSIONS:-v10 v11 v13 v14}; do
    EXE="$(py -3 -c "import sys; sys.path.insert(0, 'tools'); import versions; print(versions.exe_of('$V'))" | tr -d '\r')"
    if [ ! -f "$EXE" ] || [ ! -f "$GEN/$V/tables.c" ]; then echo "== $V: no game or no translated code, skipped"; continue; fi
    check "$V-tables" py -3 tests/forms.py --version $V --gen "$GEN" --tables
    check "$V-forms" py -3 tests/forms.py --version $V --gen "$GEN" --covered "$B/covered.txt"
    [ -x "$X64/engine_fuzz.exe" ] && check "$V-fuzz" "$X64/engine_fuzz.exe" $V "$EXE" $FUZZ
    if [ -x "$X64/pop-re.exe" ]; then
        COMPARE="py -3 tests/compare_engines.py --version $V --bisect --exe $X64/pop-re.exe --trace-exe $X64/poptrace.exe --out $B/compare/$V"
        check "$V-game" $COMPARE
        check "$V-monkey" $COMPARE --monkey $MONKEY
    fi
done
[ -z "$FAILED" ] && echo "ALL TESTS PASSED" && exit 0
echo "FAILED:$FAILED"
exit 1
