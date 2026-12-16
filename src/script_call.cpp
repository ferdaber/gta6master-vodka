#include "script_call.hpp"

#include "fault_guard.hpp"
#include "logger.hpp"
#include "process_memory.hpp"

#include <atomic>
#include <cstdio>
#include <span>

namespace script_call {

namespace {

// Locates script_call(thread, &{u32 off, u64 prog}, argc, args, ret, retc).
// The 9-byte wildcard covers gs:[0x58], which runners may rewrite into a TLS thunk call.
constexpr const char* kScriptCallPattern =
    "41 57 41 56 41 54 56 57 55 53 48 83 EC 30 48 8B 41 08 48 89 CE "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "4C 89 CB 44 89 C5 49 89 D6 44 8B B8 48 03 00 00";

constexpr std::size_t kThreadStateOffset = 0x10;
constexpr std::uint8_t kThreadStateRunning = 1;
constexpr std::uint8_t kThreadStateDone = 2;

struct ScriptFnRef {
    std::uint32_t offset;
    std::uint32_t pad;
    std::uint64_t program;
};
using ScriptCallFn = void (*)(void*, ScriptFnRef*, std::uint32_t, const std::uint64_t*, std::uint64_t*, std::uint32_t);

std::atomic<std::uintptr_t> g_address{};
std::atomic<bool> g_available{};
std::atomic<bool> g_suspect{};

template <typename T>
bool safe_read(std::uintptr_t address, T& out) noexcept {
    return address >= 0x10000 &&
        !process_memory::read(address, {reinterpret_cast<char*>(&out), sizeof(T)});
}

template <typename T>
bool safe_write(std::uintptr_t address, const T& value) noexcept {
    return address >= 0x10000 &&
        !process_memory::write(address, {reinterpret_cast<const char*>(&value), sizeof(T)});
}

} // namespace

void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    g_available.store(false, std::memory_order_release);
    g_suspect.store(false, std::memory_order_release);
    g_address.store(0, std::memory_order_release);
    if (text_end <= text_start) return;
    const auto text_span = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text_start), text_end - text_start);
    if (const auto pattern = process_memory::parse_pattern(kScriptCallPattern)) {
        const auto match = process_memory::find_matches(text_span, *pattern);
        if (match.count == 1) {
            g_address.store(text_start + match.first, std::memory_order_release);
            g_available.store(true, std::memory_order_release);
        }
    }
}

bool available() noexcept { return g_available.load(std::memory_order_acquire); }
bool suspect() noexcept { return g_suspect.load(std::memory_order_acquire); }
bool usable() noexcept { return available() && !suspect(); }

Result invoke(std::uintptr_t thread, std::uint32_t code_offset, std::uint64_t program,
              std::uint32_t argc, const std::uint64_t* args, const char* caller) noexcept {
    const auto address = g_address.load(std::memory_order_acquire);
    if (!address || g_suspect.load(std::memory_order_acquire)) return Result::Unavailable;
    if (!thread) return Result::NoThread;

    std::uint8_t saved_state{};
    if (!safe_read(thread + kThreadStateOffset, saved_state)) return Result::BadThreadState;

    std::uint64_t return_buffer[4]{};
    ScriptFnRef function{code_offset, 0, program};
    std::uint8_t after_state = 0;
    std::uint32_t fault_code = 0;
    const bool ok = fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<std::uint8_t*>(thread + kThreadStateOffset) = kThreadStateRunning;
        reinterpret_cast<ScriptCallFn>(address)(
            reinterpret_cast<void*>(thread), &function, argc, args, return_buffer, 0);
        after_state = *reinterpret_cast<std::uint8_t*>(thread + kThreadStateOffset);
    }, [&] {
        safe_write(thread + kThreadStateOffset, saved_state);
    }, &fault_code);

    if (ok && after_state == kThreadStateDone) return Result::Ok;
    g_suspect.store(true, std::memory_order_release);
    char message[224];
    std::snprintf(message, sizeof(message),
        "%s: script_call did not return cleanly (ok=%d, fault=0x%08X, state=%u, offset=0x%06X); "
        "disabling script_call for this session.",
        caller ? caller : "script_call", ok ? 1 : 0, fault_code, static_cast<unsigned>(after_state), code_offset);
    gta6master_log::write(message);
    return ok ? Result::NotFinished : Result::Faulted;
}

const char* describe(Result result) noexcept {
    switch (result) {
    case Result::Ok: return "ok";
    case Result::Unavailable: return "script_call is unavailable or latched off";
    case Result::NoThread: return "no running script thread";
    case Result::BadThreadState: return "the script thread state could not be read";
    case Result::Faulted: return "the call faulted";
    case Result::NotFinished: return "the call did not finish";
    }
    return "unknown";
}

} // namespace script_call
