#!/usr/bin/env bash
# Cross-compile gta6master with MinGW-w64 on Linux and optionally run the Lua smoke tests
# under Wine.
#
#   tools/mingw-check.sh            configure and build into build-mingw/
#   tools/mingw-check.sh --smoke    also run unit tests and the test-host Lua smoke under Wine
#
# GCC has no __try/__except. src/fault_guard.cpp gives MinGW builds the same SEH fault handling
# as MSVC builds (an assembly trampoline handled by __C_specific_handler), and
# gta6master_fault_guard_test checks it. Wine is not Windows: confirm on Windows before play.
#
# Needs: cmake, x86_64-w64-mingw32-gcc/g++, and for --smoke: wine and a display.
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
# by older builds so the Wine smoke run cannot pick them up.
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

# Wine sets its own LOCALAPPDATA and ignores the Linux environment variable.
local_app_data="$(winepath -u "$(wine cmd /c 'echo %LOCALAPPDATA%' 2>/dev/null | tr -d '\r')")"
scripts="$local_app_data/gta6master/scripts"
mkdir -p "$scripts"
cp "$root"/tests/*.lua "$root"/examples/*.lua "$scripts/"

(cd "$bin" && exec wine victory-gta6master-test-host.exe >/dev/null 2>&1) &
pid=""
for _ in $(seq 1 30); do
    pid="$(cd "$bin" && wine gta6master-cli.exe list 2>/dev/null |
        awk '/victory-gta6master-test-host\.exe/ { print $1; exit }')" || true
    [[ -n "$pid" ]] && break
    sleep 1
done
[[ -n "$pid" ]] || { fail "the test host window did not appear"; exit 1; }

(cd "$bin" && wine gta6master-cli.exe attach "$pid")
log="$local_app_data/gta6master/logs/gta6master-$pid.log"
expected=("Memory API smoke passed")
[[ -f "$root/tests/trainer.lua" ]] && expected+=("Trainer API smoke passed")
[[ -f "$root/tests/native_fault.lua" ]] && expected+=("Native fault smoke passed"
    "Native 0x7E57000000000002 faulted (0xC0000005); call skipped.")
for _ in $(seq 1 30); do
    done_count=0
    for line in "${expected[@]}"; do grep -qF "$line" "$log" 2>/dev/null && done_count=$((done_count + 1)); done
    [[ $done_count -eq ${#expected[@]} ]] && break
    sleep 1
done
for line in "${expected[@]}"; do
    if grep -qF "$line" "$log" 2>/dev/null; then echo "PASS: $line"; else fail "$line"; fi
done
for script in "$root"/tests/*.lua "$root"/examples/*.lua; do
    name="$(basename "$script")"
    if grep -qF "Loaded Lua script $name " "$log" 2>/dev/null; then echo "PASS: $name loads"
    else fail "$name did not load"; fi
done

(cd "$bin" && wine gta6master-cli.exe detach "$pid")
for _ in $(seq 1 10); do grep -qF "Native runtime stopped." "$log" && break; sleep 1; done
grep -qF "Native runtime stopped." "$log" || fail "the DLL did not shut down after detach"

if [[ $failures -gt 0 ]]; then
    echo "--- $log"; cat "$log" 2>/dev/null || true
    echo "$failures check(s) failed." >&2
    exit 1
fi
echo "All smoke checks passed."
