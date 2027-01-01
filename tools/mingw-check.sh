#!/usr/bin/env bash
# Cross-compile gta6master with MinGW-w64 on Linux and optionally run the unit tests under
# Wine.
#
#   tools/mingw-check.sh            configure and build into build-mingw/
#   tools/mingw-check.sh --smoke    also run the unit tests under Wine
#
# GCC has no __try/__except. src/fault_guard.cpp gives MinGW builds the same SEH fault handling
# as MSVC builds (an assembly trampoline handled by __C_specific_handler), and
# gta6master_fault_guard_test checks it. Wine is not Windows: confirm on Windows before play.
#
# Needs: cmake, x86_64-w64-mingw32-gcc/g++, and for --smoke: wine.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${GTA6MASTER_MINGW_BUILD:-$root/build-mingw}"
smoke=0
for argument in "$@"; do
    case "$argument" in
        --smoke) smoke=1 ;;
        -h|--help) sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown argument: $argument" >&2; exit 2 ;;
    esac
done

cmake -S "$root" -B "$build" \
    -DCMAKE_TOOLCHAIN_FILE="$root/tools/mingw/toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON >/dev/null
cmake --build "$build" -j "$(nproc)"
# The MinGW runtime is linked statically (tools/mingw/fixups.cmake). The injected DLL cannot
# rely on runtime DLLs beside it, so fail if any binary still imports one. Remove copies left
# by older builds so the Wine test run cannot pick them up.
rm -f "$build"/bin/libwinpthread-1.dll "$build"/bin/libgcc_s_*.dll "$build"/bin/libstdc++-6.dll
for binary in "$build"/bin/*.exe "$build"/bin/*.dll; do
    # Capture first: grep -q closing the pipe early would trip pipefail via SIGPIPE.
    imports="$(x86_64-w64-mingw32-objdump -p "$binary")"
    for runtime in libwinpthread-1.dll libgcc_s_seh-1.dll libstdc++-6.dll; do
        if [[ "$imports" == *"DLL Name: $runtime"* ]]; then
            echo "$(basename "$binary") imports $runtime; the MinGW runtime must be linked statically" >&2
            exit 1
        fi
    done
done
echo "Build OK: $build/bin"
[[ $smoke -eq 1 ]] || exit 0

bin="$build/bin"
export WINEPREFIX="$build/wineprefix" WINEDEBUG=-all
failures=0
fail() { echo "FAIL: $*" >&2; failures=$((failures + 1)); }
cleanup() { wineserver -k >/dev/null 2>&1 || true; }
trap cleanup EXIT

# A fresh prefix per run keeps old scripts and logs out of the result.
rm -rf "$WINEPREFIX"
wineboot -i >/dev/null 2>&1

for test in gta6master_native_context_test gta6master_game_speed_hook_test gta6master_fault_guard_test gta6master_hotkeys_test; do
    if wine "$bin/$test.exe" >/dev/null 2>&1; then echo "PASS: $test"
    else fail "$test (exit $?)"; fi
done

if [[ $failures -gt 0 ]]; then
    echo "$failures unit test(s) failed." >&2
    exit 1
fi
echo "All unit tests passed."
