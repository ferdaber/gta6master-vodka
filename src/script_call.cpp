#include "script_call.hpp"

#include "carried.hpp"
#include "fault_guard.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"

#include <atomic>
#include <cstdio>
#include <span>

namespace script_call {

namespace {

// Locates script_call(thread, &{u32 off, u64 prog}, argc, args, ret, retc).
// The 9-byte wildcard covers gs:[0x58], which runners may rewrite into a TLS thunk call; the
// 13-byte wildcard in the domain and lock functions covers `mov eax,[rip+x]` + that load.
constexpr const char* kScriptCallPattern =
    "41 57 41 56 41 54 56 57 55 53 48 83 EC 30 48 8B 41 08 48 89 CE "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "4C 89 CB 44 89 C5 49 89 D6 44 8B B8 48 03 00 00";

// enter (RVA 0x00066080): first 24 bytes, unique in the retail image.
constexpr const char* kEnterPattern = "41 57 41 56 41 54 56 57 53 48 83 EC 28 4C 8D 7C 24 24 49 89 CE 44 89 CB";
// exit (RVA 0x00065FD0): the 9-byte gs:[0x58] load is wildcarded like in script_call's pattern.
constexpr const char* kExitPattern =
    "41 56 56 57 55 53 48 83 EC 20 ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 71 10 48 89 CF 4C 8B 30 "
    "49 8B 86 78 14 00 00 80 78 11 00 74";
// set domain (RVA 0x00644B10): void(i32 saved[2], i32 domain)
constexpr const char* kSetDomainPattern =
    "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 38 89 D7 8B 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 89 CE 48 8B 04 C2 80 B8 08 00 00 00 00 75 05";
// restore domain (RVA 0x00644920): void(i32 saved[2])
constexpr const char* kRestoreDomainPattern =
    "41 57 41 56 41 54 56 57 53 48 83 EC 28 8B 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "8B 39 48 89 CE 48 8B 04 C2 80 B8 08 00 00 00 00 75 05";
// VM lock (RVA 0x00644EF0): void(). Its first 0x30 bytes also match a second function.
constexpr const char* kLockPattern =
    "41 57 41 56 41 54 56 57 53 48 83 EC 28 8B 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 8B 04 C1 80 B8 08 00 00 00 00 74 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 00 4C 8B B0 70 14 00 00 EB 2F E8";
// VM unlock (RVA 0x00645130): void(). Its first 0x50 bytes also match a second function.
constexpr const char* kUnlockPattern =
    "41 57 41 56 56 57 55 53 48 83 EC 28 8B 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 8B 04 C1 80 B8 08 00 00 00 00 74 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 00 48 8B B0 70 14 00 00 EB 2B E8 "
    "?? ?? ?? ?? 8B 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 14 C1 48 8B 01 80 BA 08 00 00 00 00 48 8B B0 "
    "70 14 00 00 74 6C";

std::atomic<std::uintptr_t> g_call{};
std::atomic<std::uintptr_t> g_enter{};
std::atomic<std::uintptr_t> g_exit{};
std::atomic<std::uintptr_t> g_set_domain{};
std::atomic<std::uintptr_t> g_restore_domain{};
std::atomic<std::uintptr_t> g_lock{};
std::atomic<std::uintptr_t> g_unlock{};
std::atomic<bool> g_available{};
std::atomic<bool> g_suspect{};
std::atomic<bool> g_logged_first{};

void latch_suspect() noexcept {
    g_suspect.store(true, std::memory_order_release);
    carried::set(Carried::ScriptCallSuspect);
}

std::uintptr_t find_unique(std::span<const std::uint8_t> text, std::uintptr_t text_start, const char* text_pattern,
                           const char* name) noexcept {
    const auto pattern = process_memory::parse_pattern(text_pattern);
    if (!pattern) return 0;
    const auto match = process_memory::find_matches(text, *pattern);
    if (match.count != 1) {
        char line[128];
        std::snprintf(line, sizeof(line), "script_call: the %s pattern matched %zu times (need exactly 1).", name,
                      match.count);
        gta6master_log::write(line);
        return 0;
    }
    return text_start + match.first;
}

const char* stage_name(Stage stage) noexcept {
    switch (stage) {
    case Stage::None: return "-";
    case Stage::Domain: return "set domain";
    case Stage::Lock: return "vm lock";
    case Stage::Args: return "arguments";
    case Stage::Enter: return "enter";
    case Stage::Call: return "call";
    case Stage::After: return "after-call";
    case Stage::Exit: return "exit";
    case Stage::Unlock: return "vm unlock";
    case Stage::Restore: return "restore domain";
    case Stage::Body: return "scope body";
    }
    return "?";
}

}  // namespace

void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    g_available.store(false, std::memory_order_release);
    g_suspect.store(false, std::memory_order_release);
    g_logged_first.store(false, std::memory_order_release);
    for (auto* a : {&g_call, &g_enter, &g_exit, &g_set_domain, &g_restore_domain, &g_lock, &g_unlock})
        a->store(0, std::memory_order_release);
    if (text_end <= text_start) return;
    if (!native_invoker::script_tls_known()) {
        gta6master_log::write("script_call: unavailable, the game's TLS access site was not recognised (see the "
                              "'Script TLS access' line).");
        return;
    }
    const auto text_span = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text_start), text_end - text_start);
    const auto call = find_unique(text_span, text_start, kScriptCallPattern, "script_call");
    const auto enter = find_unique(text_span, text_start, kEnterPattern, "script context enter");
    const auto exit = find_unique(text_span, text_start, kExitPattern, "script context exit");
    const auto set_domain = find_unique(text_span, text_start, kSetDomainPattern, "set script domain");
    const auto restore_domain = find_unique(text_span, text_start, kRestoreDomainPattern, "restore script domain");
    const auto lock = find_unique(text_span, text_start, kLockPattern, "script VM lock");
    const auto unlock = find_unique(text_span, text_start, kUnlockPattern, "script VM unlock");
    if (!call || !enter || !exit || !set_domain || !restore_domain || !lock || !unlock) return;
    g_call.store(call, std::memory_order_release);
    g_enter.store(enter, std::memory_order_release);
    g_exit.store(exit, std::memory_order_release);
    g_set_domain.store(set_domain, std::memory_order_release);
    g_restore_domain.store(restore_domain, std::memory_order_release);
    g_lock.store(lock, std::memory_order_release);
    g_unlock.store(unlock, std::memory_order_release);
    g_available.store(true, std::memory_order_release);
}

bool available() noexcept { return g_available.load(std::memory_order_acquire); }
bool suspect() noexcept {
    return g_suspect.load(std::memory_order_acquire) || carried::get(Carried::ScriptCallSuspect);
}
bool usable() noexcept { return available() && !suspect(); }

Result invoke(std::uintptr_t context, const Request& request, const char* caller) noexcept {
    if (!usable()) return Result::Unavailable;
    core::Engine engine;
    engine.enter = reinterpret_cast<core::EnterFn>(g_enter.load(std::memory_order_acquire));
    engine.call = reinterpret_cast<core::CallFn>(g_call.load(std::memory_order_acquire));
    engine.exit = reinterpret_cast<core::ExitFn>(g_exit.load(std::memory_order_acquire));
    engine.set_domain = reinterpret_cast<core::SetDomainFn>(g_set_domain.load(std::memory_order_acquire));
    engine.restore_domain = reinterpret_cast<core::RestoreDomainFn>(g_restore_domain.load(std::memory_order_acquire));
    engine.lock = reinterpret_cast<core::LockFn>(g_lock.load(std::memory_order_acquire));
    engine.unlock = reinterpret_cast<core::UnlockFn>(g_unlock.load(std::memory_order_acquire));
    // The game's TLS block of THIS thread, through the game's own access site (not gs:[0x58][0]).
    engine.tls = reinterpret_cast<volatile std::uint8_t*>(native_invoker::script_tls_block());
    const auto out = core::run(engine, context, request);
    const char* who = caller ? caller : "script_call";
    char message[512];
    if (out.result == Result::Ok) {
        if (!g_logged_first.exchange(true, std::memory_order_acq_rel)) {
            std::snprintf(message, sizeof(message),
                "%s: first script_call through the domain/lock/enter sequence succeeded (context=0x%llX, thread=0x%llX, "
                "tls block=0x%llX, domain %d (was %d), heap=0x%llX idx=%d, vm lock depth %d -> %d, lock counter %d -> %d, "
                "unlocks=%d, cleanup verified=%s).",
                who, static_cast<unsigned long long>(context), static_cast<unsigned long long>(out.thread),
                static_cast<unsigned long long>(out.tls), core::kStoryDomain, out.domain_before, static_cast<unsigned long long>(out.heap), out.heap_index,
                out.lock_before, out.lock_after, out.enter_before, out.enter_after, out.unlocks,
                out.cleanup_verified ? "yes" : "no");
            gta6master_log::write(message);
        }
        return out.result;
    }
    std::snprintf(message, sizeof(message),
        "%s: script_call %s: %s (stage=%s, fault=0x%08X, thread state=%u, context=0x%llX, thread=0x%llX, "
        "tls block=0x%llX, domain was %d, heap=0x%llX idx=%d, vm lock depth %d -> %d, lock counter %d -> %d, unlocks=%d, "
        "cleanup verified=%s)%s%s%s",
        who, out.result == Result::Refused ? "refused" : "failed", describe(out.result), stage_name(out.stage),
        out.fault_code, static_cast<unsigned>(out.state), static_cast<unsigned long long>(context),
        static_cast<unsigned long long>(out.thread), static_cast<unsigned long long>(out.tls), out.domain_before,
        static_cast<unsigned long long>(out.heap), out.heap_index, out.lock_before, out.lock_after, out.enter_before, out.enter_after, out.unlocks,
        out.cleanup_verified ? "yes" : "no", out.refusal ? ": " : "", out.refusal ? out.refusal : "",
        out.latch ? "; exit was not called where the call failed; disabling script_call for this session." : ".");
    gta6master_log::write(message);
    if (out.latch) latch_suspect();
    return out.result;
}

Result invoke_scope(const core::ScopeRequest& request, const char* caller) noexcept {
    if (!usable()) return Result::Unavailable;
    core::Engine engine;
    engine.set_domain = reinterpret_cast<core::SetDomainFn>(g_set_domain.load(std::memory_order_acquire));
    engine.restore_domain = reinterpret_cast<core::RestoreDomainFn>(g_restore_domain.load(std::memory_order_acquire));
    engine.lock = reinterpret_cast<core::LockFn>(g_lock.load(std::memory_order_acquire));
    engine.unlock = reinterpret_cast<core::UnlockFn>(g_unlock.load(std::memory_order_acquire));
    if (request.context) {
        engine.enter = reinterpret_cast<core::EnterFn>(g_enter.load(std::memory_order_acquire));
        engine.exit = reinterpret_cast<core::ExitFn>(g_exit.load(std::memory_order_acquire));
    }
    engine.tls = reinterpret_cast<volatile std::uint8_t*>(native_invoker::script_tls_block());
    const auto out = core::run_scope(engine, request);
    const char* who = caller ? caller : "script_call";
    char message[512];
    if (out.result == Result::Ok) {
        static std::atomic<bool> logged{};
        if (!logged.exchange(true, std::memory_order_acq_rel)) {
            std::snprintf(message, sizeof(message),
                "%s: first scope (domain %d + vm lock%s) succeeded (context=0x%llX, thread=0x%llX, tls block=0x%llX, "
                "domain was %d, heap=0x%llX idx=%d, vm lock depth %d -> %d, unlocks=%d, cleanup verified=%s).",
                who, core::kStoryDomain, request.context ? " + borrowed thread" : ", no thread",
                static_cast<unsigned long long>(request.context), static_cast<unsigned long long>(out.thread),
                static_cast<unsigned long long>(out.tls), out.domain_before,
                static_cast<unsigned long long>(out.heap), out.heap_index, out.lock_before, out.lock_after,
                out.unlocks, out.cleanup_verified ? "yes" : "no");
            gta6master_log::write(message);
        }
        return out.result;
    }
    // A fault in the body is the caller's to handle (it disables that one Native); the scope itself was
    // undone. Anything else that latched, or any cleanup that did not verify, turns script_call off.
    const bool latch = !out.cleanup_verified || (out.latch && out.result != Result::BodyFaulted);
    std::snprintf(message, sizeof(message),
        "%s: scope failed: %s (stage=%s, fault=0x%08X, context=0x%llX, thread=0x%llX, tls block=0x%llX, domain was %d, "
        "heap=0x%llX idx=%d, vm lock depth %d -> %d, unlocks=%d, cleanup verified=%s)%s",
        who, describe(out.result), stage_name(out.stage), out.fault_code, static_cast<unsigned long long>(request.context),
        static_cast<unsigned long long>(out.thread), static_cast<unsigned long long>(out.tls),
        out.domain_before, static_cast<unsigned long long>(out.heap), out.heap_index, out.lock_before, out.lock_after,
        out.unlocks, out.cleanup_verified ? "yes" : "no",
        latch ? "; disabling script_call for this session." : ".");
    gta6master_log::write(message);
    if (latch) latch_suspect();
    return out.result;
}

const char* describe(Result result) noexcept {
    switch (result) {
    case Result::Ok: return "ok";
    case Result::Unavailable: return "script_call is unavailable or latched off";
    case Result::NoContext: return "no script context";
    case Result::NoTls: return "the game's script thread-local block could not be found";
    case Result::BodyFaulted: return "the scope's callback faulted";
    case Result::BadTls: return "the thread-local block does not look like the game's (domain, heap or counts)";
    case Result::SlotBusy: return "a script thread is already active";
    case Result::SetDomainFaulted: return "selecting the script domain faulted";
    case Result::NoHeap: return "the story script domain has no heap on this thread";
    case Result::BadHeap: return "the story script heap does not have the expected index";
    case Result::LockFaulted: return "taking the script VM lock faulted";
    case Result::Refused: return "the arguments were refused";
    case Result::ArgsFaulted: return "resolving the arguments faulted";
    case Result::EnterFaulted: return "entering the script context faulted";
    case Result::NoThread: return "the script context gave no thread";
    case Result::BadThreadState: return "the script thread state could not be read";
    case Result::CallFaulted: return "the call faulted";
    case Result::NotFinished: return "the call did not finish";
    case Result::AfterFaulted: return "the after-call step faulted";
    case Result::ExitFaulted: return "leaving the script context faulted";
    case Result::SlotNotRestored: return "the active script slot was not restored";
    case Result::UnlockFaulted: return "releasing the script VM lock faulted";
    case Result::RestoreFaulted: return "restoring the script domain faulted";
    case Result::CleanupNotVerified: return "the script domain, lock or slot state was not restored";
    }
    return "unknown";
}

}  // namespace script_call
