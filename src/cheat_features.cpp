#include "cheat_features.hpp"

#include "fault_guard.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "process_memory.hpp"
#include "scan_backoff.hpp"

#include <Windows.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <unordered_set>
#include <vector>

namespace cheat_features {

namespace {

// Update-resilient byte patterns in .text (verified on Scarlett 1.0.2.1).
constexpr const char* kGcCheckPattern =
    "48 8B 05 ?? ?? ?? ?? 48 89 1E 48 8D 88 FF FF 1F 00 48 39 D8 0F 96 C0 48 39 D9 0F 93 C1 "
    "20 C1 80 F9 01 75 ?? 48 2B 35 ?? ?? ?? ??";
// Matches IsUnlockFlagSet2 (0x006132B0 on 1.0.2.1), the C++ UI clone of IsUnlockFlagSet.
constexpr const char* kIsUnlockFlagSet2Pattern =
    "53 48 83 EC 20 83 79 04 00 44 89 C3 7E 0E E8 ?? ?? ?? ?? 48 85 C0 74 0C 84 18 EB 03 F6 C3 06 0F 95 C0";

constexpr std::uint32_t kCheatsProgramHash = 0xC3607FD5u;
constexpr std::uint64_t kT829TypeHash = 0xB2EFF05ED38301C4ull;
constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;

// Natives used by f_09c959 / f_09ca8d / unlock checks.
constexpr std::uint64_t kNativeIsUnlockEarned = 0x49FBF18A3B499F38ull;
constexpr std::uint64_t kNativeUnblockSave = 0xEB6E2CA502645108ull;
constexpr std::uint64_t kNativeSetChallengesDisabled = 0xFF8FFA4D56ABFA09ull;
constexpr std::uint64_t kNativeSetSessionBitflag = 0xB4856771BA4C94BCull;
constexpr std::uint64_t kNativeGetProfileSessionFlags = 0x2538D1A96F333EA8ull;
constexpr std::uint64_t kNativeSetProfileSessionFlags = 0xF307B174AC56920Dull;
constexpr std::uint64_t kNativeStampProfileTaint = 0xFB5814D79144F589ull;
constexpr std::uint32_t kCheatSaveBlockToken = 0x27AEA10Du;
constexpr std::uint32_t kCheatSessionBitIndex = 22u;

// Program / TypeRecord layout offsets (1.0.2.1).
constexpr std::size_t kProgramNameHashOffset = 0x10;
constexpr std::size_t kTypeRecordHashOffset = 0x10;
constexpr std::size_t kTypeRecordProgramOffset = 0x50;

// c3607fd5:T829 live object offset (obj + 0x08 + VM_offset).
constexpr std::size_t kObjFlagsOffset = 0x08 + 600;

// Profile manager taint offsets (resolved dynamically from 0xFB5814D79144F589).
constexpr std::size_t kProfileMgrTaintFlagOffset = 0x200C;
constexpr std::size_t kProfileMgrTaintFrameOffset = 0x2010;

using IsUnlockFlagSetFn = bool (*)(void*, std::uint32_t, std::uint8_t);

std::atomic<std::uintptr_t> g_young_space_global{};
std::atomic<std::uintptr_t> g_old_space_global{};
std::atomic<std::uintptr_t> g_profile_mgr_global{};
std::atomic<std::uintptr_t> g_unlock_fn_addr{};
std::atomic<std::uintptr_t> g_unlock_fn2_addr{};
// Address of the game's unlock manager pointer (the global IsUnlockFlagSet's caller loads), decoded
// from the code beside the hooked function at prepare time; 0 when the code did not look as expected.
std::atomic<std::uintptr_t> g_unlock_mgr_global{};
// What prepare() received.
std::atomic<std::uintptr_t> g_image_base{};
std::atomic<std::uintptr_t> g_text_start{};
std::atomic<std::uintptr_t> g_text_end{};
// One unlock hash answered "earned" while a tool is being given (0 = none), and how often it answered.
std::atomic<std::uint32_t> g_forced_unlock{};
std::atomic<std::uint32_t> g_forced_hits{};

std::atomic<bool> g_heap_available{};
std::atomic<bool> g_unlock_hook_available{};

// IsUnlockFlagSet / IsUnlockFlagSet2 hook state (installed/removed by menu thread or shutdown).
std::atomic<IsUnlockFlagSetFn> g_original_unlock_fn{};
std::atomic<IsUnlockFlagSetFn> g_original_unlock_fn2{};
std::atomic<unsigned> g_active_hook_calls{};
std::atomic<bool> g_hook_install_requested{};
std::atomic<bool> g_hook_installed{};
bool g_hook2_installed{};

std::atomic<bool> g_toggles[static_cast<std::size_t>(Toggle::Count)]{};
std::atomic<bool> g_cleanup_requested{};
std::atomic<bool> g_force_tick{};

// Game-script-thread-only cached state.
std::uintptr_t g_cached_type_record{};
std::uintptr_t g_manager_obj{};
bool g_managed_penalty_guard{};
bool g_managed_story_override{};
bool g_managed_unlock_all{};
ULONGLONG g_last_tick_ms{};
scan_backoff::State g_scan; // heap-scan retry timing; reset on a hit, a toggle change (forced tick) and shutdown

template <typename T>
bool safe_read(std::uintptr_t address, T& out) noexcept {
    return game_memory::read(address, out);
}

template <typename T>
bool safe_write(std::uintptr_t address, const T& value) noexcept {
    return game_memory::write(address, value);
}

struct ReadableRangeCache {
    std::uintptr_t ok_start{};
    std::uintptr_t ok_end{};
    std::uintptr_t bad_start{};
    std::uintptr_t bad_end{};

    bool ensure_readable(std::uintptr_t addr, std::size_t size) noexcept {
        if (addr < 0x10000 || (addr >> 47) != 0) return false;
        const std::uintptr_t end = addr + size;
        if (end < addr) return false;
        if (addr >= ok_start && end <= ok_end) return true;
        if (addr >= bad_start && end <= bad_end) return false;

        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
        const auto rstart = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto rend = rstart + mbi.RegionSize;
        const bool readable = mbi.State == MEM_COMMIT &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                            PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
        if (readable) {
            ok_start = rstart;
            ok_end = rend;
            return end <= rend;
        }
        bad_start = rstart;
        bad_end = rend;
        return false;
    }

    template <typename T>
    bool read(std::uintptr_t addr, T& out) noexcept {
        if (!ensure_readable(addr, sizeof(T))) return false;
        std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
        return true;
    }
};

bool resolve_rip_relative(std::uintptr_t instruction, std::size_t disp_offset,
                          std::size_t insn_size, std::uintptr_t& out) noexcept {
    std::int32_t disp{};
    if (!safe_read(instruction + disp_offset, disp)) return false;
    out = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(instruction + insn_size) + disp);
    return true;
}

std::uintptr_t resolve_profile_mgr_global(std::uintptr_t handler_addr,
                                          std::uintptr_t text_start,
                                          std::uintptr_t text_end) noexcept {
    if (!handler_addr || handler_addr < text_start || handler_addr + 48 > text_end) return 0;
    std::uint8_t code[48]{};
    if (process_memory::read(handler_addr, {reinterpret_cast<char*>(code), sizeof(code)})) return 0;

    for (std::size_t i = 0; i + 5 <= sizeof(code); ++i) {
        if (code[i] != 0xE8) continue;
        std::int32_t rel{};
        std::memcpy(&rel, code + i + 1, sizeof(rel));
        const auto callee = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(handler_addr + i + 5) + rel);
        if (callee < text_start || callee + 7 > text_end) continue;

        std::uint8_t entry[7]{};
        if (process_memory::read(callee, {reinterpret_cast<char*>(entry), sizeof(entry)})) continue;
        // 48 8B 0D <disp32> -> mov rcx, qword ptr [rip + disp32]
        if (entry[0] == 0x48 && entry[1] == 0x8B && entry[2] == 0x0D) {
            std::uintptr_t global_addr{};
            if (resolve_rip_relative(callee, 3, 7, global_addr)) return global_addr;
        }
    }
    return 0;
}

std::uintptr_t resolve_is_unlock_flag_set(std::uintptr_t handler_addr,
                                          std::uintptr_t text_start,
                                          std::uintptr_t text_end,
                                          std::uintptr_t* mgr_global = nullptr) noexcept {
    if (!handler_addr || handler_addr < text_start || handler_addr + 56 > text_end) return 0;
    std::uint8_t hcode[56]{};
    if (process_memory::read(handler_addr, {reinterpret_cast<char*>(hcode), sizeof(hcode)})) return 0;

    // 8B 08 8B 50 08 E8 <rel32> -> mov ecx, [rax]; mov edx, [rax+8]; call inner_unlock
    std::uintptr_t inner{};
    for (std::size_t i = 0; i + 10 <= sizeof(hcode); ++i) {
        if (hcode[i] == 0x8B && hcode[i + 1] == 0x08 &&
            hcode[i + 2] == 0x8B && hcode[i + 3] == 0x50 && hcode[i + 4] == 0x08 &&
            hcode[i + 5] == 0xE8) {
            std::int32_t rel{};
            std::memcpy(&rel, hcode + i + 6, sizeof(rel));
            inner = static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(handler_addr + i + 10) + rel);
            break;
        }
    }
    if (inner < text_start || inner + 64 > text_end) return 0;

    std::uint8_t icode[64]{};
    if (process_memory::read(inner, {reinterpret_cast<char*>(icode), sizeof(icode)})) return 0;

    // 56 57 48 83 EC 28 48 8B 3D <disp32> -> push rsi; push rdi; sub rsp,28h; mov rdi,[rip+disp32]
    // The global is the unlock manager pointer the native passes as IsUnlockFlagSet's first argument.
    if (mgr_global && icode[0] == 0x56 && icode[1] == 0x57 && icode[2] == 0x48 && icode[3] == 0x83 &&
        icode[4] == 0xEC && icode[5] == 0x28 && icode[6] == 0x48 && icode[7] == 0x8B && icode[8] == 0x3D) {
        std::int32_t disp{};
        std::memcpy(&disp, icode + 9, sizeof(disp));
        *mgr_global = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(inner + 13) + disp);
    }

    // 41 B0 02 48 83 C4 28 5F 5E E9 <rel32> -> mov r8b, 2; epilogue; jmp IsUnlockFlagSet
    for (std::size_t i = 0; i + 14 <= sizeof(icode); ++i) {
        if (icode[i] == 0x41 && icode[i + 1] == 0xB0 && icode[i + 2] == 0x02 &&
            icode[i + 3] == 0x48 && icode[i + 4] == 0x83 && icode[i + 5] == 0xC4 &&
            icode[i + 6] == 0x28 && icode[i + 7] == 0x5F && icode[i + 8] == 0x5E &&
            icode[i + 9] == 0xE9) {
            std::int32_t rel{};
            std::memcpy(&rel, icode + i + 10, sizeof(rel));
            const auto target = static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(inner + i + 14) + rel);
            if (target >= text_start && target + 16 <= text_end) return target;
            return 0;
        }
    }
    return 0;
}

bool hooked_is_unlock_flag_set_impl(void* mgr, std::uint32_t hash, std::uint8_t mask,
                                     const std::atomic<IsUnlockFlagSetFn>& orig_fn) {
    g_active_hook_calls.fetch_add(1, std::memory_order_acq_rel);
    bool result = false;
    if (should_force_unlock(hash, g_forced_unlock.load(std::memory_order_acquire), mask)) {
        result = true;
        g_forced_hits.fetch_add(1, std::memory_order_relaxed);
    } else if (should_override_unlock(hash,
            toggle_enabled(Toggle::UnlockBeforeStoryEnd),
            toggle_enabled(Toggle::UnlockAll))) {
        result = true;
    } else if (const auto original = orig_fn.load(std::memory_order_acquire)) {
        result = original(mgr, hash, mask);
    }
    g_active_hook_calls.fetch_sub(1, std::memory_order_acq_rel);
    return result;
}

bool hooked_is_unlock_flag_set(void* mgr, std::uint32_t hash, std::uint8_t mask) {
    return hooked_is_unlock_flag_set_impl(mgr, hash, mask, g_original_unlock_fn);
}

bool hooked_is_unlock_flag_set2(void* mgr, std::uint32_t hash, std::uint8_t mask) {
    return hooked_is_unlock_flag_set_impl(mgr, hash, mask, g_original_unlock_fn2);
}

const char* toggle_name(Toggle toggle) noexcept {
    switch (toggle) {
        case Toggle::KeepSavingAndProgress: return "KeepSavingAndProgress";
        case Toggle::UnlockBeforeStoryEnd: return "UnlockBeforeStoryEnd";
        case Toggle::UnlockAll: return "UnlockAll";
        default: return "Unknown";
    }
}

bool validate_t829_type_record(std::uintptr_t rec, ReadableRangeCache& cache) noexcept {
    if (rec < 0x10000 || (rec & 7u) != 0 || (rec >> 47) != 0) return false;
    std::uint64_t thash{};
    if (!cache.read(rec + kTypeRecordHashOffset, thash) || thash != kT829TypeHash) return false;

    std::uintptr_t prog{};
    std::uint32_t prog_hash{};
    if (!cache.read(rec + kTypeRecordProgramOffset, prog) || prog < 0x10000 ||
        !cache.read(prog + kProgramNameHashOffset, prog_hash) || prog_hash != kCheatsProgramHash) {
        return false;
    }

    g_cached_type_record = rec;
    return true;
}

bool validate_manager_obj(std::uintptr_t obj) noexcept {
    if (obj < 0x10000 || (obj & 7u) != 0 || !g_cached_type_record) return false;
    std::uint64_t header{};
    return safe_read(obj, header) &&
        static_cast<std::uintptr_t>(header & kHeaderMask) == g_cached_type_record;
}

void scan_heap_space(std::uintptr_t space_global, std::size_t& budget,
                     std::unordered_set<std::uintptr_t>& checked_recs,
                     ReadableRangeCache& cache) {
    if (!space_global || g_manager_obj) return;
    std::uintptr_t base_ptr{};
    if (!safe_read(space_global, base_ptr) || base_ptr < 0x10000) return;

    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(base_ptr), &mbi, sizeof(mbi))) return;
    const void* alloc_base = mbi.AllocationBase;

    // Collect committed RW regions in this GC space so TypeRecord pointers inside the heap can be skipped.
    std::vector<std::pair<std::uintptr_t, std::size_t>> regions;
    std::uintptr_t heap_min = static_cast<std::uintptr_t>(-1);
    std::uintptr_t heap_max = 0;
    for (auto addr = reinterpret_cast<std::uintptr_t>(alloc_base);
         VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) &&
         mbi.AllocationBase == alloc_base;) {
        const auto region_base = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto region_size = mbi.RegionSize;
        if (region_size == 0 || region_base + region_size <= addr) break;
        if (mbi.State == MEM_COMMIT &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0) {
            regions.emplace_back(region_base, region_size);
            if (region_base < heap_min) heap_min = region_base;
            if (region_base + region_size > heap_max) heap_max = region_base + region_size;
        }
        addr = region_base + region_size;
    }

    std::vector<std::uint8_t> buffer;
    constexpr std::size_t kChunk = 64 * 1024;
    buffer.resize(kChunk);

    for (const auto& [region_base, region_size] : regions) {
        if (budget == 0 || g_manager_obj) break;
        const std::size_t to_read = (std::min)(region_size, budget);
        budget -= to_read;
        for (std::size_t off = 0; off < to_read && !g_manager_obj; off += kChunk) {
            const std::size_t len = (std::min)(kChunk, to_read - off);
            if (!game_memory::read(region_base + off, buffer.data(), len)) continue;
            for (std::size_t pos = 0; pos + 8 <= len; pos += 8) {
                std::uint64_t qword{};
                std::memcpy(&qword, buffer.data() + pos, sizeof(qword));
                const auto rec = static_cast<std::uintptr_t>(qword & kHeaderMask);
                if (rec < 0x10000 || (rec & 7u) != 0 || (rec >> 47) != 0) continue;
                if (rec >= heap_min && rec < heap_max) continue;

                if (g_cached_type_record != 0) {
                    if (rec != g_cached_type_record) continue;
                } else {
                    if (!checked_recs.insert(rec).second) continue;
                    if (!validate_t829_type_record(rec, cache)) continue;
                }

                const std::uintptr_t candidate = region_base + off + pos;
                if (validate_manager_obj(candidate)) {
                    g_manager_obj = candidate;
                    std::uint32_t init_flags{};
                    safe_read(candidate + kObjFlagsOffset, init_flags);
                    char msg[128];
                    std::snprintf(msg, sizeof(msg),
                        "Cheats: located T829 manager=0x%llX rec=0x%llX flags=0x%X.",
                        static_cast<unsigned long long>(candidate),
                        static_cast<unsigned long long>(g_cached_type_record),
                        init_flags);
                    gta6master_log::write(msg);
                    return;
                }
            }
        }
    }
}

bool ensure_manager_located(bool force_scan) {
    if (!g_heap_available.load(std::memory_order_acquire)) return false;

    if (g_manager_obj && validate_manager_obj(g_manager_obj)) return true;
    g_manager_obj = 0;
    g_cached_type_record = 0;  // loading a save loads the program again, with a new type record

    const ULONGLONG now = GetTickCount64();
    if (!force_scan && !scan_backoff::due(g_scan, now)) return false;

    std::unordered_set<std::uintptr_t> checked_recs;
    checked_recs.reserve(2048);
    ReadableRangeCache cache{};
    std::size_t budget = 128u * 1024u * 1024u;
    scan_heap_space(g_old_space_global.load(std::memory_order_acquire), budget, checked_recs, cache);
    scan_heap_space(g_young_space_global.load(std::memory_order_acquire), budget, checked_recs, cache);
    if (g_manager_obj != 0) {
        scan_backoff::reset(g_scan);
        return true;
    }
    scan_backoff::missed(g_scan, now);
    return false;
}

void clear_profile_taint() noexcept {
    const auto mgr_global = g_profile_mgr_global.load(std::memory_order_acquire);
    if (!mgr_global) return;
    std::uintptr_t mgr{};
    if (!safe_read(mgr_global, mgr) || mgr < 0x10000) return;
    const std::uint8_t zero_u8 = 0;
    const std::uint32_t zero_u32 = 0;
    safe_write(mgr + kProfileMgrTaintFlagOffset, zero_u8);
    safe_write(mgr + kProfileMgrTaintFrameOffset, zero_u32);
}

bool profile_taint_set() noexcept {
    const auto mgr_global = g_profile_mgr_global.load(std::memory_order_acquire);
    if (!mgr_global) return false;
    std::uintptr_t mgr{};
    std::uint8_t tainted{};
    return safe_read(mgr_global, mgr) && mgr >= 0x10000 &&
        safe_read(mgr + kProfileMgrTaintFlagOffset, tainted) && tainted != 0;
}

void undo_session_penalties() noexcept {
    if (native_invoker::find_handler(kNativeUnblockSave)) {
        native_invoker::invoke<void>(kNativeUnblockSave, kCheatSaveBlockToken);
    }
    if (native_invoker::find_handler(kNativeSetChallengesDisabled)) {
        native_invoker::invoke<void>(kNativeSetChallengesDisabled, false);
    }
    if (native_invoker::find_handler(kNativeSetSessionBitflag)) {
        native_invoker::invoke<void>(kNativeSetSessionBitflag, kCheatSessionBitIndex, false);
    }
    if (native_invoker::find_handler(kNativeGetProfileSessionFlags) &&
        native_invoker::find_handler(kNativeSetProfileSessionFlags)) {
        const auto cur = native_invoker::invoke<std::uint32_t>(kNativeGetProfileSessionFlags);
        if ((cur & 0x08u) != 0) {
            native_invoker::invoke<void>(kNativeSetProfileSessionFlags, cur & ~0x08u);
        }
    }
    clear_profile_taint();
}

} // namespace

void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    g_heap_available.store(false, std::memory_order_release);
    g_unlock_hook_available.store(false, std::memory_order_release);
    g_young_space_global.store(0, std::memory_order_release);
    g_old_space_global.store(0, std::memory_order_release);
    g_profile_mgr_global.store(0, std::memory_order_release);
    g_unlock_fn_addr.store(0, std::memory_order_release);
    g_unlock_fn2_addr.store(0, std::memory_order_release);
    g_unlock_mgr_global.store(0, std::memory_order_release);
    g_image_base.store(image_base, std::memory_order_release);
    g_text_start.store(text_start, std::memory_order_release);
    g_text_end.store(text_end, std::memory_order_release);

    if (!image_base || text_end <= text_start) return;
    const auto text_span = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text_start), text_end - text_start);

    if (const auto gc_pat = process_memory::parse_pattern(kGcCheckPattern)) {
        const auto m = process_memory::find_matches(text_span, *gc_pat);
        if (m.count == 1) {
            const std::uintptr_t match = text_start + m.first;
            std::uintptr_t young{}, old{};
            if (resolve_rip_relative(match, 3, 7, young) && resolve_rip_relative(match, 39, 43, old)) {
                g_young_space_global.store(young, std::memory_order_release);
                g_old_space_global.store(old, std::memory_order_release);
                g_heap_available.store(true, std::memory_order_release);
            }
        }
    }

    if (const auto unlock_handler = native_invoker::find_handler(kNativeIsUnlockEarned)) {
        std::uintptr_t mgr_global{};
        const auto target = resolve_is_unlock_flag_set(
            reinterpret_cast<std::uintptr_t>(unlock_handler), text_start, text_end, &mgr_global);
        if (target) {
            g_unlock_fn_addr.store(target, std::memory_order_release);
            g_unlock_mgr_global.store(mgr_global, std::memory_order_release);
            g_unlock_hook_available.store(true, std::memory_order_release);
            if (toggle_enabled(Toggle::UnlockBeforeStoryEnd) || toggle_enabled(Toggle::UnlockAll)) {
                g_hook_install_requested.store(true, std::memory_order_release);
            }
        }
    }

    if (const auto unlock2_pat = process_memory::parse_pattern(kIsUnlockFlagSet2Pattern)) {
        const auto m = process_memory::find_matches(text_span, *unlock2_pat);
        if (m.count == 1) {
            g_unlock_fn2_addr.store(text_start + m.first, std::memory_order_release);
        }
    }

    if (const auto taint_handler = native_invoker::find_handler(kNativeStampProfileTaint)) {
        g_profile_mgr_global.store(
            resolve_profile_mgr_global(reinterpret_cast<std::uintptr_t>(taint_handler), text_start, text_end),
            std::memory_order_release);
    }

    char msg[224];
    std::snprintf(msg, sizeof(msg),
        "Cheats runtime prepared: heap=%s, unlock_hook=%s, unlock_hook2=%s, profile_mgr=%s, unlock_mgr=%s.",
        g_heap_available.load() ? "ok" : "unavailable",
        g_unlock_hook_available.load() ? "ok" : "unavailable",
        g_unlock_fn2_addr.load() ? "ok" : "unavailable",
        g_profile_mgr_global.load() ? "ok" : "unavailable",
        g_unlock_mgr_global.load() ? "ok" : "unavailable");
    gta6master_log::write(msg);
}

bool apply_hook_request() noexcept {
    if (!g_hook_install_requested.exchange(false, std::memory_order_acq_rel)) return true;
    if (g_hook_installed && (!g_unlock_fn2_addr.load(std::memory_order_acquire) || g_hook2_installed))
        return true;
    if (!g_unlock_hook_available.load(std::memory_order_acquire)) return false;

    if (!g_hook_installed) {
        const auto target_addr = g_unlock_fn_addr.load(std::memory_order_acquire);
        if (!target_addr) return false;

        void* original{};
        auto* target = reinterpret_cast<void*>(target_addr);
        if (MH_CreateHook(target, reinterpret_cast<void*>(&hooked_is_unlock_flag_set), &original) != MH_OK) {
            gta6master_log::write("Cheats: could not create IsUnlockFlagSet hook.");
            g_unlock_hook_available.store(false, std::memory_order_release);
            return false;
        }
        g_original_unlock_fn.store(reinterpret_cast<IsUnlockFlagSetFn>(original), std::memory_order_release);
        if (MH_EnableHook(target) != MH_OK) {
            MH_RemoveHook(target);
            g_original_unlock_fn.store(nullptr, std::memory_order_release);
            gta6master_log::write("Cheats: could not enable IsUnlockFlagSet hook.");
            g_unlock_hook_available.store(false, std::memory_order_release);
            return false;
        }
        g_hook_installed = true;
        gta6master_log::write("Cheats: IsUnlockFlagSet hook enabled.");
    }

    if (!g_hook2_installed) {
        if (const auto target2_addr = g_unlock_fn2_addr.load(std::memory_order_acquire)) {
            void* original2{};
            auto* target2 = reinterpret_cast<void*>(target2_addr);
            if (MH_CreateHook(target2, reinterpret_cast<void*>(&hooked_is_unlock_flag_set2), &original2) == MH_OK) {
                g_original_unlock_fn2.store(reinterpret_cast<IsUnlockFlagSetFn>(original2), std::memory_order_release);
                if (MH_EnableHook(target2) == MH_OK) {
                    g_hook2_installed = true;
                    gta6master_log::write("Cheats: IsUnlockFlagSet2 hook enabled.");
                } else {
                    MH_RemoveHook(target2);
                    g_original_unlock_fn2.store(nullptr, std::memory_order_release);
                    gta6master_log::write("Cheats: could not enable IsUnlockFlagSet2 hook.");
                }
            } else {
                gta6master_log::write("Cheats: could not create IsUnlockFlagSet2 hook.");
            }
        }
    }
    return true;
}

bool disable_hook() noexcept {
    g_unlock_hook_available.store(false, std::memory_order_release);
    g_hook_install_requested.store(false, std::memory_order_release);
    const auto target_addr = g_unlock_fn_addr.load(std::memory_order_acquire);
    const auto target2_addr = g_unlock_fn2_addr.load(std::memory_order_acquire);
    const bool ok1 = !g_hook_installed || !target_addr ||
        MH_DisableHook(reinterpret_cast<void*>(target_addr)) == MH_OK;
    const bool ok2 = !g_hook2_installed || !target2_addr ||
        MH_DisableHook(reinterpret_cast<void*>(target2_addr)) == MH_OK;
    return ok1 && ok2;
}

bool idle() noexcept {
    return g_active_hook_calls.load(std::memory_order_acquire) == 0;
}

bool remove_hook() noexcept {
    const auto target_addr = g_unlock_fn_addr.load(std::memory_order_acquire);
    if (g_hook_installed && target_addr &&
        MH_RemoveHook(reinterpret_cast<void*>(target_addr)) != MH_OK)
        return false;
    g_hook_installed = false;
    g_original_unlock_fn.store(nullptr, std::memory_order_release);
    g_unlock_fn_addr.store(0, std::memory_order_release);
    g_unlock_mgr_global.store(0, std::memory_order_release);

    const auto target2_addr = g_unlock_fn2_addr.load(std::memory_order_acquire);
    if (g_hook2_installed && target2_addr &&
        MH_RemoveHook(reinterpret_cast<void*>(target2_addr)) != MH_OK)
        return false;
    g_hook2_installed = false;
    g_original_unlock_fn2.store(nullptr, std::memory_order_release);
    g_unlock_fn2_addr.store(0, std::memory_order_release);
    return true;
}

bool available() noexcept {
    return native_invoker::ready() && g_heap_available.load(std::memory_order_acquire);
}

bool toggle_enabled(Toggle toggle) noexcept {
    const auto index = static_cast<std::size_t>(toggle);
    return index < std::size(g_toggles) && g_toggles[index].load(std::memory_order_acquire);
}

bool set_toggle(Toggle toggle, bool value) noexcept {
    const auto index = static_cast<std::size_t>(toggle);
    if (index >= std::size(g_toggles)) return false;
    if (value && !available()) return false;
    const bool prev = g_toggles[index].exchange(value, std::memory_order_acq_rel);
    if (toggle == Toggle::KeepSavingAndProgress && value && !prev) {
        g_cleanup_requested.store(true, std::memory_order_release);
    }
    if ((toggle == Toggle::UnlockBeforeStoryEnd || toggle == Toggle::UnlockAll) &&
        value && g_unlock_hook_available.load(std::memory_order_acquire)) {
        g_hook_install_requested.store(true, std::memory_order_release);
    }
    g_force_tick.store(true, std::memory_order_release);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Cheats toggle %s %s.", toggle_name(toggle),
        value ? "enabled" : "disabled");
    gta6master_log::write(msg);
    return true;
}

bool force_unlock(std::uint32_t hash) noexcept {
    if (hash != 0 && !available()) return false;
    g_forced_unlock.store(hash, std::memory_order_release);
    if (hash != 0 && g_unlock_hook_available.load(std::memory_order_acquire))
        g_hook_install_requested.store(true, std::memory_order_release);
    return true;
}

std::uint32_t forced_unlock_hits() noexcept { return g_forced_hits.load(std::memory_order_relaxed); }

bool unlock_hook_installed() noexcept { return g_hook_installed.load(std::memory_order_acquire); }

// Layout (0x0093E950): u32 capacity at +0, u32 count at +4, entries at [+8], 16 bytes each:
// u32 key at +0, pointer to the flag byte at +8. The script native answers false before reaching the
// hooked function when the hash has no entry, so a forced unlock only works for a registered hash.
UnlockEntry read_unlock_entry(std::uint32_t hash) noexcept {
    UnlockEntry entry;
    const auto mgr_global = g_unlock_mgr_global.load(std::memory_order_acquire);
    if (!mgr_global) return entry;
    std::uintptr_t mgr{};
    std::uint64_t head{};
    std::uint32_t capacity{};
    std::uintptr_t table{};
    if (!safe_read(mgr_global, mgr) || mgr < 0x10000 || !safe_read(mgr, head) || !safe_read(mgr, capacity) ||
        !safe_read(mgr + 8, table))
        return entry;
    if (table < 0x10000 || capacity == 0 || capacity > (1u << 20)) return entry;
    for (std::uint32_t i = 0; i < capacity; ++i) {
        std::uint32_t key{};
        if (!safe_read(table + std::uintptr_t{i} * 16, key)) return entry;
        if (key == hash) {
            entry.registered = true;
            std::uintptr_t flags_at{};
            if (safe_read(table + std::uintptr_t{i} * 16 + 8, flags_at) && flags_at >= 0x10000) {
                entry.entry = flags_at;
                entry.flags_readable = safe_read(flags_at, entry.flags);
            }
            break;
        }
    }
    entry.readable = true;
    return entry;
}

std::uintptr_t image_base() noexcept { return g_image_base.load(std::memory_order_acquire); }
std::uintptr_t text_start() noexcept { return g_text_start.load(std::memory_order_acquire); }
std::uintptr_t text_end() noexcept { return g_text_end.load(std::memory_order_acquire); }
std::uintptr_t unlock_manager_global() noexcept { return g_unlock_mgr_global.load(std::memory_order_acquire); }

void tick() {
    if (!g_heap_available.load(std::memory_order_acquire)) return;

    const bool keep_saving = toggle_enabled(Toggle::KeepSavingAndProgress);
    const bool unlock_before_story = toggle_enabled(Toggle::UnlockBeforeStoryEnd);
    const bool unlock_all = toggle_enabled(Toggle::UnlockAll);
    const bool any_enabled = keep_saving || unlock_before_story || unlock_all;
    const bool any_managed = g_managed_penalty_guard || g_managed_story_override || g_managed_unlock_all;
    if (!any_enabled && !any_managed) return;

    const bool forced = g_force_tick.exchange(false, std::memory_order_acq_rel);
    const ULONGLONG now = GetTickCount64();
    if (!forced && g_last_tick_ms != 0 && now - g_last_tick_ms < 500) {
        return;
    }
    g_last_tick_ms = now;
    // set_toggle (menu thread) raises g_force_tick on every toggle change; clear the backoff here, on
    // the script thread, so a freshly switched-on cheat gets a prompt scan and a fresh retry schedule.
    if (forced) scan_backoff::reset(g_scan);

    if (keep_saving && (g_cleanup_requested.exchange(false, std::memory_order_acq_rel) || profile_taint_set())) {
        undo_session_penalties();
    }

    if (!ensure_manager_located(forced) || !g_manager_obj) return;

    std::uint32_t flags{};
    if (!safe_read(g_manager_obj + kObjFlagsOffset, flags)) return;

    const std::uint32_t target_flags = compute_target_flags(
        flags, keep_saving, unlock_before_story, unlock_all,
        g_managed_penalty_guard, g_managed_story_override, g_managed_unlock_all);

    if (target_flags != flags) {
        if (safe_write(g_manager_obj + kObjFlagsOffset, target_flags)) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Cheats: updated T829 flags 0x%X -> 0x%X.", flags, target_flags);
            gta6master_log::write(msg);
        }
    }

    g_managed_penalty_guard = keep_saving;
    g_managed_story_override = unlock_before_story || unlock_all;
    g_managed_unlock_all = unlock_all;
}

namespace {
// Reads the cached manager. Never scans and never allocates.
bool read_cached_manager(Manager& out, const char*& failure) noexcept {
    if (!g_manager_obj) {
        failure = "the cheat manager object was not found (not in Story Mode?)";
        return false;
    }
    if (!validate_manager_obj(g_manager_obj)) {
        failure = "the cached cheat manager no longer matches its type record";
        g_manager_obj = 0;
        return false;
    }
    std::uintptr_t program{};
    std::uint32_t program_hash{};
    if (!safe_read(g_cached_type_record + kTypeRecordProgramOffset, program) ||
        !safe_read(program + kProgramNameHashOffset, program_hash) || program_hash != kCheatsProgramHash) {
        failure = "the cheat manager's program is not c3607fd5";
        return false;
    }
    std::uint32_t flags{};
    if (!safe_read(g_manager_obj + kObjFlagsOffset, flags)) {
        failure = "the cheat manager flags could not be read";
        return false;
    }
    out = {g_manager_obj, program, flags};
    return true;
}
} // namespace

bool locate_manager(Manager& out, const char*& failure, bool force_scan) noexcept {
    out = {};
    failure = nullptr;
    if (!g_heap_available.load(std::memory_order_acquire)) {
        failure = "the GC heap globals were not found at startup";
        return false;
    }
    if (!ensure_manager_located(force_scan) || !g_manager_obj) {
        failure = "the cheat manager object was not found (not in Story Mode?)";
        return false;
    }
    return read_cached_manager(out, failure);
}

bool revalidate_manager(Manager& out, const char*& failure) noexcept {
    out = {};
    failure = nullptr;
    if (!g_heap_available.load(std::memory_order_acquire)) {
        failure = "the GC heap globals were not found at startup";
        return false;
    }
    return read_cached_manager(out, failure);
}

void shutdown() {
    for (auto& t : g_toggles) t.store(false, std::memory_order_release);
    g_cleanup_requested.store(false, std::memory_order_release);
    g_force_tick.store(false, std::memory_order_release);
    g_cached_type_record = 0;
    g_manager_obj = 0;
    g_managed_penalty_guard = false;
    g_managed_story_override = false;
    g_managed_unlock_all = false;
    g_last_tick_ms = 0;
    scan_backoff::reset(g_scan);
}

} // namespace cheat_features
