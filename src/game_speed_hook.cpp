#include "game_speed_hook.hpp"

#include <Windows.h>
#include <TlHelp32.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace game_speed_hook {
namespace {

// Scarlett 1.0.2.1, see analysis/native-analysis-scarlett-1.0.2.1.md (SET_TIME_SCALE).
// Windows x64: timer in RCX, real frame delta in XMM1, time scale in XMM2, clamp flag in R9B.
// The function reads no other argument registers and clobbers RAX, RDX and XMM0-XMM4.
constexpr std::uintptr_t kUpdateTimer = 0x02226040;
constexpr std::array<std::uint8_t, 26> kEntryBytes{
    0x45, 0x84, 0xC9,                                // test r9b, r9b
    0x74, 0x51,                                      // je +0x56
    0xC5, 0xFA, 0x10, 0x1D, 0x73, 0x3E, 0xF3, 0x03,  // vmovss xmm3, [1/15 s]
    0x80, 0x3D, 0x6C, 0xDC, 0x22, 0x05, 0x00,        // cmp byte ptr [clamp mode], 0
    0xC5, 0xE2, 0x5D, 0xC1,                          // vminss xmm0, xmm3, xmm1
    0x74, 0x42,                                      // je +0x9C
};
// The first four instructions are replaced. Their RIP-relative operands, resolved:
constexpr std::size_t kPatchSize = 20;
constexpr std::uintptr_t kResume = kUpdateTimer + kPatchSize;  // vminss xmm0, xmm3, xmm1
constexpr std::uintptr_t kMaxStep = 0x06159EC0;                // float 1/15 s
constexpr std::uintptr_t kClampMode = 0x07453CC0;              // byte
constexpr std::uintptr_t kUnclampedPath = 0x02226096;
constexpr std::array<std::uint8_t, 6> kUnclampedBytes{
    0xC5, 0xEA, 0x59, 0xC1,  // vmulss xmm0, xmm2, xmm1
    0xEB, 0x17,              // jmp +0xB3
};
// The per-frame caller advancing the main game timer with the effective time scale (XMM8).
constexpr std::uintptr_t kGameTimerCall = 0x0222673B;
constexpr std::array<std::uint8_t, 35> kGameTimerCallBytes{
    0x8B, 0x05, 0xFF, 0x87, 0x99, 0x08,              // mov eax, [game timer]
    0x48, 0x8D, 0x0D, 0xF8, 0x87, 0x99, 0x08,        // lea rcx, [game timer]
    0xC5, 0xF8, 0x28, 0xCF,                          // vmovaps xmm1, xmm7
    0xC5, 0x78, 0x29, 0xC2,                          // vmovaps xmm2, xmm8
    0x41, 0xB1, 0x01,                                // mov r9b, 1
    0x89, 0x05, 0xEF, 0x87, 0x99, 0x08,              // mov [game timer + 8], eax
    0xE8, 0xE2, 0xF8, 0xFF, 0xFF,                    // call UpdateTimer
};
// Timers the game advances with its effective time scale. The rest run at real time.
constexpr std::array<std::uintptr_t, 4> kGameTimers{0x0AB5D010, 0x0ABBEF40, 0x074FA558, 0x0856C6B4};
// Substep count of the buoyancy solver for physics objects and parked boats (RVA 0x00852BC0,
// called only from 0x008534E6 with the kind byte in CL and the game step in XMM1). It is a leaf
// that follows the Windows x64 ABI, so its entry is replaced by a jump to buoyancy_substeps.
constexpr std::uintptr_t kBuoyancySubsteps = 0x02E6B490;
constexpr std::array<std::uint8_t, 98> kBuoyancySubstepsBytes{
    0x80, 0xF9, 0x02, 0x74, 0x57, 0x31, 0xC0, 0x84, 0xC9, 0x48, 0x8D, 0x0D, 0x90, 0xD8, 0x2F, 0x03,
    0xC4, 0xE2, 0x79, 0x18, 0x15, 0x97, 0x2B, 0x2F, 0x03, 0x0F, 0x94, 0xC0, 0xC1, 0xE0, 0x02, 0xC5,
    0xFA, 0x10, 0x04, 0x08, 0x48, 0x8D, 0x0D, 0x7D, 0xD8, 0x2F, 0x03, 0xC5, 0xF2, 0x59, 0x0C, 0x08,
    0xC5, 0xFA, 0x5D, 0xC1, 0xC5, 0xFA, 0x5F, 0x05, 0x0C, 0xBA, 0x15, 0x03, 0xC4, 0xE2, 0x79, 0x18,
    0x0D, 0x3B, 0xBA, 0x15, 0x03, 0xC5, 0xF8, 0x54, 0xC9, 0xC5, 0xF0, 0x56, 0xCA, 0xC5, 0xFA, 0x58,
    0xC1, 0xC4, 0xE3, 0x79, 0x0A, 0xC0, 0x0B, 0xC5, 0xFA, 0x2C, 0xC0, 0xC3, 0xB8, 0x01, 0x00, 0x00,
    0x00, 0xC3,
};
constexpr std::size_t kSubstepPatchSize = 14;  // jmp [rip] plus the address

using UpdateTimer = void (*)(std::uintptr_t, float, float, std::uint8_t);
std::uintptr_t g_base{};
std::uint8_t* g_trampoline{};         // The original limit: real-time timers and factor 1.
std::uint8_t* g_scaled_trampoline{};  // The limit times the factor: game timers above 1x.
constexpr std::size_t kScaledTrampolineOffset = 0x80;
std::array<std::uint8_t, kPatchSize> g_saved{};
std::array<std::uint8_t, kSubstepPatchSize> g_saved_substeps{};
bool g_hook_enabled{};
const char* g_last_error = "";
std::atomic<bool> g_available{};
std::atomic<float> g_factor{1.0f};
// Read by the scaled trampoline as a plain float, so it must be one.
std::atomic<float> g_scaled_max_step{1.0f / 15.0f};
static_assert(std::atomic<float>::is_always_lock_free && sizeof(std::atomic<float>) == sizeof(float));
std::atomic<float> g_substep_scale{1.0f};
std::atomic<unsigned> g_active_calls{};
std::atomic<std::uint64_t> g_raised_substeps{};

template <std::size_t N>
bool matches(std::uintptr_t address, const std::array<std::uint8_t, N>& expected) noexcept {
    std::array<std::uint8_t, N> bytes{};
    SIZE_T length{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        bytes.data(), bytes.size(), &length) && length == bytes.size() && bytes == expected;
}

bool signatures_match(std::uintptr_t base) noexcept {
    return matches(base + kUpdateTimer, kEntryBytes) && matches(base + kUnclampedPath, kUnclampedBytes) &&
        matches(base + kGameTimerCall, kGameTimerCallBytes) && matches(base + kBuoyancySubsteps, kBuoyancySubstepsBytes);
}

int hooked_buoyancy_substeps(std::uint8_t kind, float step) {
    g_active_calls.fetch_add(1, std::memory_order_acq_rel);
    const auto scale = g_substep_scale.load(std::memory_order_acquire);
    const auto count = buoyancy_substeps(kind, step, scale);
    if (scale > 1.0f && count > buoyancy_substeps(kind, step, 1.0f))
        g_raised_substeps.fetch_add(1, std::memory_order_relaxed);
    g_active_calls.fetch_sub(1, std::memory_order_acq_rel);
    return count;
}

void hooked_update_timer(std::uintptr_t timer, float delta, float scale, std::uint8_t clamp) {
    g_active_calls.fetch_add(1, std::memory_order_acq_rel);
    auto* trampoline = g_trampoline;
    const auto factor = g_factor.load(std::memory_order_acquire);
    if (factor > 1.0f) {
        for (const auto rva : kGameTimers) {
            if (timer != g_base + rva) continue;
            // With the clamp flag the game limits the scaled step to 1/15 s, which at 20 FPS
            // would turn 2x into 1.33x. The scaled trampoline raises that limit by the same
            // factor, so the speed holds down to 15 FPS, where the game itself slows down.
            scale *= factor;
            trampoline = g_scaled_trampoline;
            break;
        }
    }
    reinterpret_cast<UpdateTimer>(trampoline)(timer, delta, scale, clamp);
    g_active_calls.fetch_sub(1, std::memory_order_acq_rel);
}

template <std::size_t N>
std::size_t put(std::uint8_t* out, std::size_t at, const std::array<std::uint8_t, N>& bytes) noexcept {
    std::memcpy(out + at, bytes.data(), N);
    return at + N;
}

std::size_t put_address(std::uint8_t* out, std::size_t at, std::uintptr_t value) noexcept {
    std::memcpy(out + at, &value, sizeof(value));
    return at + sizeof(value);
}

std::size_t put_jump(std::uint8_t* out, std::size_t at, std::uintptr_t target) noexcept {
    at = put(out, at, std::array<std::uint8_t, 6>{0xFF, 0x25, 0, 0, 0, 0});  // jmp [rip]
    return put_address(out, at, target);
}

// The replaced instructions with absolute operands, then a jump back. RAX is free here:
// the original overwrites it on every path before returning. `max_step` is the float the
// function uses both to limit the real delta and, with the clamp flag, the scaled step.
std::size_t build_trampoline(std::uint8_t* out, std::uintptr_t base, std::uintptr_t max_step) noexcept {
    auto at = put(out, 0, std::array<std::uint8_t, 5>{0x45, 0x84, 0xC9, 0x75, 0x0E});  // test r9b, r9b; jnz +14
    at = put_jump(out, at, base + kUnclampedPath);
    at = put(out, at, std::array<std::uint8_t, 2>{0x48, 0xB8});                          // mov rax, imm64
    at = put_address(out, at, max_step);
    at = put(out, at, std::array<std::uint8_t, 4>{0xC5, 0xFA, 0x10, 0x18});              // vmovss xmm3, [rax]
    at = put(out, at, std::array<std::uint8_t, 2>{0x48, 0xB8});                          // mov rax, imm64
    at = put_address(out, at, base + kClampMode);
    at = put(out, at, std::array<std::uint8_t, 3>{0x80, 0x38, 0x00});                    // cmp byte ptr [rax], 0
    return put_jump(out, at, base + kResume);                                            // flags carry over
}

enum class PatchResult { Written, Busy, Failed };

// Writes code while every other thread is suspended, refusing when one of them stopped
// inside (begin, end): its next instruction would be torn by the new bytes.
PatchResult write_code_once(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) noexcept {
    std::vector<DWORD> ids;
    std::vector<HANDLE> suspended;
    try {
        const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return PatchResult::Failed;
        THREADENTRY32 entry{sizeof(entry)};
        const auto self_process = GetCurrentProcessId();
        const auto self_thread = GetCurrentThreadId();
        for (auto more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
            if (entry.th32OwnerProcessID == self_process && entry.th32ThreadID != self_thread) ids.push_back(entry.th32ThreadID);
        CloseHandle(snapshot);
        suspended.reserve(ids.size());
    } catch (...) {
        return PatchResult::Failed;
    }
    // No allocation or locks below while threads are suspended.
    bool busy = false;
    for (const auto id : ids) {
        const auto thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
        if (!thread) continue;
        if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
            CloseHandle(thread);
            continue;
        }
        suspended.push_back(thread);
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &context) && context.Rip > address && context.Rip < address + size) busy = true;
    }
    auto result = busy ? PatchResult::Busy : PatchResult::Failed;
    DWORD protection{};
    if (!busy && VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &protection)) {
        std::memcpy(reinterpret_cast<void*>(address), bytes, size);
        VirtualProtect(reinterpret_cast<void*>(address), size, protection, &protection);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), size);
        result = PatchResult::Written;
    }
    for (const auto thread : suspended) {
        ResumeThread(thread);
        CloseHandle(thread);
    }
    return result;
}

bool write_code(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) noexcept {
    for (int attempt = 0; attempt < 50; ++attempt) {
        switch (write_code_once(address, bytes, size)) {
        case PatchResult::Written: return true;
        case PatchResult::Failed:
            g_last_error = "the code could not be written";
            return false;
        case PatchResult::Busy: Sleep(1); break;
        }
    }
    g_last_error = "a game thread kept running the patched code";
    return false;
}

bool install() noexcept {
    const auto target = g_base + kUpdateTimer;
    if (!signatures_match(g_base)) {
        g_last_error = "the frame timer code no longer matches";
        return false;
    }
    if (!g_trampoline) {
        auto* memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        DWORD protection{};
        if (!memory) {
            g_last_error = "no memory for the trampoline";
            return false;
        }
        build_trampoline(memory, g_base, g_base + kMaxStep);
        static_assert(kScaledTrampolineOffset >= 64);
        build_trampoline(memory + kScaledTrampolineOffset, g_base, reinterpret_cast<std::uintptr_t>(&g_scaled_max_step));
        if (!VirtualProtect(memory, 0x1000, PAGE_EXECUTE_READ, &protection)) {
            VirtualFree(memory, 0, MEM_RELEASE);
            g_last_error = "the trampoline could not be made executable";
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), memory, 0x1000);
        g_trampoline = memory;
        g_scaled_trampoline = memory + kScaledTrampolineOffset;
    }
    // The substep count first: game steps above 1/15 s must never reach the buoyancy solver
    // with the game's own substep limit.
    const auto substeps = g_base + kBuoyancySubsteps;
    std::memcpy(g_saved_substeps.data(), reinterpret_cast<const void*>(substeps), kSubstepPatchSize);
    std::array<std::uint8_t, kSubstepPatchSize> substep_patch{};
    put_jump(substep_patch.data(), 0, reinterpret_cast<std::uintptr_t>(&hooked_buoyancy_substeps));
    if (!write_code(substeps, substep_patch.data(), substep_patch.size())) return false;
    std::memcpy(g_saved.data(), reinterpret_cast<const void*>(target), kPatchSize);
    std::array<std::uint8_t, kPatchSize> patch{};
    patch.fill(0xCC);
    put_jump(patch.data(), 0, reinterpret_cast<std::uintptr_t>(&hooked_update_timer));
    if (!write_code(target, patch.data(), patch.size())) {
        const auto* reason = g_last_error;
        write_code(substeps, g_saved_substeps.data(), g_saved_substeps.size());
        g_last_error = reason;
        return false;
    }
    g_hook_enabled = true;
    return true;
}

} // namespace

void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    if (!image_base || text_start > image_base + kUpdateTimer ||
        text_end < image_base + kGameTimerCall + kGameTimerCallBytes.size() ||
        text_end < image_base + kBuoyancySubsteps + kBuoyancySubstepsBytes.size() ||
        !signatures_match(image_base)) return;
    g_base = image_base;
    g_available.store(true, std::memory_order_release);
}

bool available() noexcept { return g_available.load(std::memory_order_acquire); }
float factor() noexcept { return g_factor.load(std::memory_order_acquire); }
const char* last_error() noexcept { return g_last_error; }
std::uint64_t raised_substeps() noexcept { return g_raised_substeps.load(std::memory_order_relaxed); }

int buoyancy_substeps(std::uint8_t kind, float step, float cap_scale) noexcept {
    // The game's rule: kind 2 never substeps; kind 0 runs at 120 Hz with at most 4 substeps,
    // the others at 60 Hz with at most 2, so a step up to its own 1/15 s limit gets substeps
    // of at most 1/30 s. Rounded half away from zero; NaN and tiny steps give 1.
    if (kind == 2) return 1;
    const auto rate = kind == 0 ? 120.0f : 60.0f;
    const auto cap = (kind == 0 ? 4.0f : 2.0f) * (cap_scale > 1.0f ? cap_scale : 1.0f);
    auto count = step * rate;
    if (!(count > 1.0f)) return 1;
    if (count > cap) count = cap;
    return static_cast<int>(std::round(count));
}

bool set_factor(float value) noexcept {
    if (!std::isfinite(value) || value <= 1.0f) {
        g_factor.store(1.0f, std::memory_order_release);
        g_substep_scale.store(1.0f, std::memory_order_release);
        return true;
    }
    if (!available()) {
        g_last_error = "the frame timer code did not match at startup";
        return false;
    }
    if (!g_hook_enabled && !install()) return false;
    float max_step{};
    std::memcpy(&max_step, reinterpret_cast<const void*>(g_base + kMaxStep), sizeof(max_step));
    if (!std::isfinite(max_step) || max_step <= 0.0f) max_step = 1.0f / 15.0f;
    g_scaled_max_step.store(max_step * value, std::memory_order_release);
    // Before the larger steps start: up to `value` times the game's limit, so the buoyancy
    // solver may take up to ceil(value) times as many substeps and keeps their 1x size.
    g_substep_scale.store(std::ceil(value), std::memory_order_release);
    g_factor.store(value, std::memory_order_release);
    return true;
}

bool disable_hook() noexcept {
    g_factor.store(1.0f, std::memory_order_release);
    g_available.store(false, std::memory_order_release);
    if (!g_hook_enabled) return true;
    if (!write_code(g_base + kUpdateTimer, g_saved.data(), g_saved.size())) return false;
    g_substep_scale.store(1.0f, std::memory_order_release);
    if (!write_code(g_base + kBuoyancySubsteps, g_saved_substeps.data(), g_saved_substeps.size())) return false;
    g_hook_enabled = false;
    return true;
}

bool idle() noexcept { return g_active_calls.load(std::memory_order_acquire) == 0; }

bool remove_hook() noexcept {
    if (g_hook_enabled) return false;
    if (g_trampoline) VirtualFree(g_trampoline, 0, MEM_RELEASE);
    g_trampoline = nullptr;
    g_scaled_trampoline = nullptr;
    g_base = 0;
    return true;
}

} // namespace game_speed_hook
