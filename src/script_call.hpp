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
// the game process, reloads included.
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

// Runs `body` in the story domain with the VM lock held, for Natives that allocate script objects
// and so need the heap at TLS+0x1470 (null in our hook; see script_call_core.hpp, run_scope). With a
// `context` (from find_script_context_for_programs) a script thread of that context is also borrowed
// around the body, for Natives that register with the running script (DELETE_ENTITY, PAUSE_CLOCK).
// The body runs under the fault guard: copy what you need out of script heap data inside it, and do
// not allocate, log, load models or wait. `bool` bodies return false after a fault they handled
// themselves (the Native invoker reports one only through last_call_fault()). Returns Ok,
// BodyFaulted (the scope was still undone; the caller decides what to disable) or the reason the
// scope was not entered (nothing ran). Script thread only, never nested. A scope that could not be
// undone and verified latches suspect() like a call does.
Result invoke_scope(const core::ScopeRequest& request, const char* caller) noexcept;

template <typename Body>
Result invoke_scope(std::uintptr_t context, const char* caller, Body& body) noexcept {
    core::ScopeRequest request;
    request.user = &body;
    request.context = context;
    request.body = [](void* user) noexcept -> bool {
        if constexpr (std::is_void_v<decltype((*static_cast<Body*>(user))())>) {
            (*static_cast<Body*>(user))();
            return true;
        } else {
            return (*static_cast<Body*>(user))();
        }
    };
    return invoke_scope(request, caller);
}

template <typename Body>
Result invoke_scope(const char* caller, Body& body) noexcept {
    return invoke_scope(std::uintptr_t{0}, caller, body);
}

[[nodiscard]] const char* describe(Result result) noexcept;

}  // namespace script_call
