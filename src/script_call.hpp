#pragma once

#include "script_call_core.hpp"

#include <cstdint>
#include <type_traits>

// The engine's script_call: runs one function of a loaded script program inside a script
// CONTEXT. Shared by fitness_features (controller Add*Points methods) and builtin_cheats (the
// game's own cheat handlers). Everything here runs on the game script thread.
//
// Story contexts own no thread, and our hook runs with no script domain selected (domain 4, no
// heap). Like the engine (RVA 0x03DE0990, 0x008E92A0) each call selects the story domain, takes
// the VM lock, borrows a thread with the enter function, runs script_call on it, gives the thread
// back with the exit function, unlocks and restores the old domain; see script_call_core.hpp.
namespace script_call {

// Finds script_call, the context enter and exit, and the domain and VM lock functions in .text by
// byte pattern. Each must match exactly once or the feature is unavailable. Called from
// native_invoker::initialize.
void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept;

// True when all six patterns matched exactly once and no earlier call failed.
[[nodiscard]] bool available() noexcept;
// True after a call faulted, did not finish or could not be cleaned up: script_call stays off for
// the session.
[[nodiscard]] bool suspect() noexcept;
[[nodiscard]] bool usable() noexcept;

// One domain / lock / enter / call / exit round in `context` (a script context from
// native_invoker::find_script_context_for_programs). `request.fill` runs inside the lock and gives
// the function and arguments, so script heap addresses are resolved while the GC cannot move them;
// it may refuse. A fault, an unfinished call or an unverified cleanup latches suspect().
Result invoke(std::uintptr_t context, const Request& request, const char* caller) noexcept;

// Convenience for lambdas: `fill(CallSpec&) -> bool` (and optionally `after(bool finished)`). Both
// run under the fault guard inside the lock: no allocation, no logging, no exceptions.
template <typename Fill>
Result invoke(std::uintptr_t context, const char* caller, Fill& fill) noexcept {
    Request request;
    request.user = &fill;
    request.fill = [](void* user, CallSpec& spec) noexcept { return (*static_cast<Fill*>(user))(spec); };
    return invoke(context, request, caller);
}

template <typename Fill, typename After>
Result invoke(std::uintptr_t context, const char* caller, Fill& fill, After& after) noexcept {
    struct Hooks { Fill* fill; After* after; } hooks{&fill, &after};
    Request request;
    request.user = &hooks;
    request.fill = [](void* user, CallSpec& spec) noexcept { return (*static_cast<Hooks*>(user)->fill)(spec); };
    request.after = [](void* user, bool finished) noexcept { (*static_cast<Hooks*>(user)->after)(finished); };
    return invoke(context, request, caller);
}

[[nodiscard]] const char* describe(Result result) noexcept;

}  // namespace script_call
