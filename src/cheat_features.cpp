#include "cheat_features.hpp"

#include "fault_guard.hpp"
#include "fitness_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

namespace cheat_features {

namespace {

// Update-resilient byte patterns in .text (verified on Scarlett 1.0.2.1).
constexpr const char* kGcCheckPattern =
    "48 8B 05 ?? ?? ?? ?? 48 89 1E 48 8D 88 FF FF 1F 00 48 39 D8 0F 96 C0 48 39 D9 0F 93 C1 "
    "20 C1 80 F9 01 75 ?? 48 2B 35 ?? ?? ?? ??";
constexpr const char* kScriptCallPattern =
    "41 57 41 56 41 54 56 57 55 53 48 83 EC 30 48 8B 41 08 48 89 CE "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "4C 89 CB 44 89 C5 49 89 D6 44 8B B8 48 03 00 00";

constexpr std::uint32_t kCheatsProgramHash = 0xC3607FD5u;
constexpr std::uint64_t kT829TypeHash = 0xB2EFF05ED38301C4ull;
constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;

// Script method offsets inside cb466d0841607aec_c3607fd5 (verified on 1.0.2.1).
constexpr std::uint32_t kMethodSetPenalties = 0x09C959u;
constexpr std::uint32_t kMethodSetActive = 0x0975A2u;
constexpr std::uint32_t kMethodPopulateUnlocks = 0x044B98u;
constexpr std::uint32_t kMethodInitUnlockToasts = 0x0695DBu;

// Natives used by f_09c959 / f_09ca8d to apply/clear cheat session penalties.
constexpr std::uint64_t kNativeUnblockSave = 0xEB6E2CA502645108ull;
constexpr std::uint64_t kNativeSetChallengesDisabled = 0xFF8FFA4D56ABFA09ull;
constexpr std::uint64_t kNativeSetSessionBitflag = 0xB4856771BA4C94BCull;
constexpr std::uint64_t kNativeGetProfileSessionFlags = 0x2538D1A96F333EA8ull;
constexpr std::uint64_t kNativeSetProfileSessionFlags = 0xF307B174AC56920Dull;
constexpr std::uint64_t kNativeStampProfileTaint = 0xFB5814D79144F589ull;
constexpr std::uint32_t kCheatSaveBlockToken = 0x27AEA10Du;
constexpr std::uint32_t kCheatSessionBitIndex = 22u;

// Program / TypeRecord / Thread layout offsets (1.0.2.1).
constexpr std::size_t kProgramNameHashOffset = 0x10;
constexpr std::size_t kProgramTypeCountOffset = 0x28;
constexpr std::size_t kProgramTypesPtrOffset = 0x30;
constexpr std::size_t kProgramImportCountOffset = 0x144;
constexpr std::size_t kProgramImportTableOffset = 0x148;
constexpr std::size_t kImportEntryStride = 24;
constexpr std::size_t kTypeRecordStride = 0x88;
constexpr std::size_t kTypeRecordHashOffset = 0x10;
constexpr std::size_t kTypeRecordProgramOffset = 0x50;
constexpr std::size_t kTypeRecordVtableOffset = 0x58;
constexpr std::size_t kTypeRecordVtableCountOffset = 0x7E;

// c3607fd5:T829 live object offsets (obj + 0x08 + VM_offset).
constexpr std::size_t kObjListenerInitOffset = 0x08 + 129;
constexpr std::size_t kObjFlagsOffset = 0x08 + 600;

// Profile manager taint offsets (resolved dynamically from 0xFB5814D79144F589).
constexpr std::size_t kProfileMgrTaintFlagOffset = 0x200C;
constexpr std::size_t kProfileMgrTaintFrameOffset = 0x2010;

constexpr std::size_t kThreadStateOffset = 0x10;
constexpr std::uint8_t kThreadStateRunning = 1;
constexpr std::uint8_t kThreadStateDone = 2;

struct ScriptFnRef {
    std::uint32_t offset;
    std::uint32_t pad;
    std::uint64_t program;
};

using ScriptCallFn = void (*)(void*, ScriptFnRef*, std::uint32_t, const std::uint64_t*, std::uint64_t*, std::uint32_t);

std::atomic<std::uintptr_t> g_young_space_global{};
std::atomic<std::uintptr_t> g_old_space_global{};
std::atomic<std::uintptr_t> g_script_call_addr{};
std::atomic<std::uintptr_t> g_profile_mgr_global{};

std::atomic<bool> g_heap_available{};
std::atomic<bool> g_script_call_available{};
std::atomic<bool> g_vm_suspect{};

std::atomic<bool> g_toggles[static_cast<std::size_t>(Toggle::Count)]{};
std::atomic<bool> g_cleanup_requested{};
std::atomic<bool> g_force_tick{};

// Game-script-thread-only cached state.
std::uintptr_t g_cached_type_record{};
std::uintptr_t g_cached_program{};
std::uintptr_t g_cached_vtable{};
std::uint16_t g_cached_vtable_count{};
std::uintptr_t g_manager_obj{};
bool g_managed_penalty_guard{};
bool g_managed_story_override{};
bool g_managed_unlock_all{};
ULONGLONG g_last_tick_ms{};
ULONGLONG g_last_scan_ms{};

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

const char* toggle_name(Toggle toggle) noexcept {
    switch (toggle) {
        case Toggle::KeepSavingAndProgress: return "KeepSavingAndProgress";
        case Toggle::UnlockBeforeStoryEnd: return "UnlockBeforeStoryEnd";
        case Toggle::UnlockAll: return "UnlockAll";
        default: return "Unknown";
    }
}

bool resolve_t829_type_record(std::uintptr_t thread) noexcept {
    if (!thread) return false;
    std::uintptr_t root{};
    if (!safe_read(thread + 0x20, root) || root < 0x10000) return false;

    std::uintptr_t cheats_prog{};
    std::uint32_t root_hash{};
    if (!safe_read(root + kProgramNameHashOffset, root_hash)) return false;
    if (root_hash == kCheatsProgramHash) {
        cheats_prog = root;
    } else {
        std::uint32_t import_count{};
        std::uintptr_t import_table{};
        if (!safe_read(root + kProgramImportCountOffset, import_count) ||
            !safe_read(root + kProgramImportTableOffset, import_table) ||
            import_count == 0 || import_count > 512 || import_table < 0x10000) {
            return false;
        }
        for (std::uint32_t i = 0; i < import_count; ++i) {
            const std::uintptr_t entry = import_table + static_cast<std::size_t>(i) * kImportEntryStride;
            std::uint32_t hash{};
            std::uintptr_t ptr{};
            if (!safe_read(entry + 8, hash) || hash != kCheatsProgramHash) continue;
            if (!safe_read(entry, ptr) || ptr < 0x10000) continue;
            std::uint32_t verify_hash{};
            if (safe_read(ptr + kProgramNameHashOffset, verify_hash) && verify_hash == kCheatsProgramHash) {
                cheats_prog = ptr;
                break;
            }
        }
    }
    if (!cheats_prog) return false;

    std::uint32_t ntypes{};
    std::uintptr_t types_ptr{};
    if (!safe_read(cheats_prog + kProgramTypeCountOffset, ntypes) ||
        !safe_read(cheats_prog + kProgramTypesPtrOffset, types_ptr) ||
        ntypes == 0 || ntypes > 65536 || types_ptr < 0x10000) {
        return false;
    }

    for (std::uint32_t t = 0; t < ntypes; ++t) {
        const std::uintptr_t rec = types_ptr + static_cast<std::size_t>(t) * kTypeRecordStride;
        std::uint64_t thash{};
        if (safe_read(rec + kTypeRecordHashOffset, thash) && thash == kT829TypeHash) {
            std::uintptr_t prog{}, vt{};
            std::uint16_t vcnt{};
            if (!safe_read(rec + kTypeRecordProgramOffset, prog) ||
                !safe_read(rec + kTypeRecordVtableOffset, vt) ||
                !safe_read(rec + kTypeRecordVtableCountOffset, vcnt) ||
                prog != cheats_prog) {
                return false;
            }
            g_cached_type_record = rec;
            g_cached_program = prog;
            g_cached_vtable = vt;
            g_cached_vtable_count = vcnt;
            return true;
        }
    }
    return false;
}

bool validate_manager_obj(std::uintptr_t obj) noexcept {
    if (obj < 0x10000 || (obj & 7u) != 0 || !g_cached_type_record) return false;
    std::uint64_t header{};
    return safe_read(obj, header) &&
        static_cast<std::uintptr_t>(header & kHeaderMask) == g_cached_type_record;
}

void scan_heap_space(std::uintptr_t space_global, std::size_t& budget) {
    if (!space_global || g_manager_obj || !g_cached_type_record) return;
    std::uintptr_t base_ptr{};
    if (!safe_read(space_global, base_ptr) || base_ptr < 0x10000) return;

    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(base_ptr), &mbi, sizeof(mbi))) return;
    const void* alloc_base = mbi.AllocationBase;

    std::vector<std::uint8_t> buffer;
    for (auto addr = reinterpret_cast<std::uintptr_t>(alloc_base);
         VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) &&
         mbi.AllocationBase == alloc_base && budget > 0;) {
        const auto region_base = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto region_size = mbi.RegionSize;
        if (region_size == 0 || region_base + region_size <= addr) break;

        if (mbi.State == MEM_COMMIT &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0) {
            const std::size_t to_read = (std::min)(region_size, budget);
            budget -= to_read;
            constexpr std::size_t kChunk = 64 * 1024;
            buffer.resize(kChunk);
            for (std::size_t off = 0; off < to_read && !g_manager_obj; off += kChunk) {
                const std::size_t len = (std::min)(kChunk, to_read - off);
                if (process_memory::read(region_base + off,
                        {reinterpret_cast<char*>(buffer.data()), len}))
                    continue;
                for (std::size_t pos = 0; pos + 8 <= len; pos += 8) {
                    std::uint64_t qword{};
                    std::memcpy(&qword, buffer.data() + pos, sizeof(qword));
                    if (static_cast<std::uintptr_t>(qword & kHeaderMask) == g_cached_type_record) {
                        const std::uintptr_t candidate = region_base + off + pos;
                        if (validate_manager_obj(candidate)) {
                            g_manager_obj = candidate;
                            char msg[128];
                            std::snprintf(msg, sizeof(msg),
                                "Cheats: located T829 manager=0x%llX.",
                                static_cast<unsigned long long>(candidate));
                            gta6master_log::write(msg);
                            return;
                        }
                    }
                }
            }
        }
        addr = region_base + region_size;
    }
}

bool ensure_manager_located(std::uintptr_t& out_thread) {
    out_thread = 0;
    if (!g_heap_available.load(std::memory_order_acquire)) return false;

    out_thread = native_invoker::find_script_thread_for_program(kCheatsProgramHash);
    if (!out_thread) return false;

    if (!g_cached_type_record && !resolve_t829_type_record(out_thread)) return false;

    if (g_manager_obj && validate_manager_obj(g_manager_obj)) return true;
    g_manager_obj = 0;

    const ULONGLONG now = GetTickCount64();
    if (g_last_scan_ms != 0 && now - g_last_scan_ms < 3000) return false;
    g_last_scan_ms = now;

    std::size_t budget = 128u * 1024u * 1024u;
    scan_heap_space(g_old_space_global.load(std::memory_order_acquire), budget);
    scan_heap_space(g_young_space_global.load(std::memory_order_acquire), budget);
    return g_manager_obj != 0;
}

bool script_vtable_matches() noexcept {
    if (!g_script_call_available.load(std::memory_order_acquire) ||
        g_vm_suspect.load(std::memory_order_acquire) ||
        !g_cached_program || !g_cached_vtable) {
        return false;
    }
    std::uint32_t slot8_off{};
    bool ok = false;
    fault_guard::guarded([&] {
        ok = fitness_features::read_vtable_method_offset(
            reinterpret_cast<const void*>(g_cached_vtable), g_cached_vtable_count, 8, slot8_off);
    });
    return ok && is_valid_t829_vtable(slot8_off);
}

bool invoke_script_method(std::uintptr_t thread, std::uint32_t code_off,
                          std::uint32_t argc, const std::uint64_t* args) noexcept {
    const auto fn_addr = g_script_call_addr.load(std::memory_order_acquire);
    if (!fn_addr || !thread || !g_cached_program || g_vm_suspect.load(std::memory_order_acquire))
        return false;

    std::uint8_t state_before{};
    if (!safe_read(thread + kThreadStateOffset, state_before) || state_before == kThreadStateDone)
        return false;

    ScriptFnRef ref{code_off, 0, static_cast<std::uint64_t>(g_cached_program)};
    const auto call_fn = reinterpret_cast<ScriptCallFn>(fn_addr);
    const bool ok = fault_guard::guarded([&] {
        call_fn(reinterpret_cast<void*>(thread), &ref, argc, args, nullptr, 0);
    });
    if (!ok) {
        g_vm_suspect.store(true, std::memory_order_release);
        gta6master_log::write("Cheats: script_call faulted; script method calls disabled until restart.");
        return false;
    }

    if (state_before != kThreadStateRunning) {
        safe_write(thread + kThreadStateOffset, state_before);
    }
    return true;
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

void undo_session_penalties(std::uintptr_t thread, std::uintptr_t obj, std::uint32_t flags) noexcept {
    // If the game already set bit 0x08 (meaning f_09c959(true) registered f_09ca8d),
    // call f_09c959(obj, 0) so the script cleanly unregisters the per-tick callback.
    if ((flags & kFlagPenaltiesApplied) != 0 && !g_managed_penalty_guard && script_vtable_matches()) {
        const std::uint64_t args[2]{static_cast<std::uint64_t>(obj), 0ull};
        invoke_script_method(thread, kMethodSetPenalties, 2, args);
    }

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
    g_script_call_available.store(false, std::memory_order_release);
    g_vm_suspect.store(false, std::memory_order_release);
    g_young_space_global.store(0, std::memory_order_release);
    g_old_space_global.store(0, std::memory_order_release);
    g_script_call_addr.store(0, std::memory_order_release);
    g_profile_mgr_global.store(0, std::memory_order_release);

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

    if (const auto sc_pat = process_memory::parse_pattern(kScriptCallPattern)) {
        const auto m = process_memory::find_matches(text_span, *sc_pat);
        if (m.count == 1) {
            g_script_call_addr.store(text_start + m.first, std::memory_order_release);
            g_script_call_available.store(true, std::memory_order_release);
        }
    }

    if (const auto taint_handler = native_invoker::find_handler(kNativeStampProfileTaint)) {
        g_profile_mgr_global.store(
            resolve_profile_mgr_global(reinterpret_cast<std::uintptr_t>(taint_handler), text_start, text_end),
            std::memory_order_release);
    }

    char msg[160];
    std::snprintf(msg, sizeof(msg),
        "Cheats runtime prepared: heap=%s, script_call=%s, profile_mgr=%s.",
        g_heap_available.load() ? "ok" : "unavailable",
        g_script_call_available.load() ? "ok" : "unavailable",
        g_profile_mgr_global.load() ? "ok" : "unavailable");
    gta6master_log::write(msg);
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
    g_force_tick.store(true, std::memory_order_release);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Cheats toggle %s %s.", toggle_name(toggle),
        value ? "enabled" : "disabled");
    gta6master_log::write(msg);
    return true;
}

void tick() {
    if (!g_heap_available.load(std::memory_order_acquire)) return;

    const bool keep_saving = toggle_enabled(Toggle::KeepSavingAndProgress);
    const bool unlock_before_story = toggle_enabled(Toggle::UnlockBeforeStoryEnd);
    const bool unlock_all = toggle_enabled(Toggle::UnlockAll);
    const bool any_enabled = keep_saving || unlock_before_story || unlock_all;
    const bool any_managed = g_managed_penalty_guard || g_managed_story_override || g_managed_unlock_all;
    if (!any_enabled && !any_managed) return;

    const ULONGLONG now = GetTickCount64();
    if (!g_force_tick.exchange(false, std::memory_order_acq_rel) &&
        g_last_tick_ms != 0 && now - g_last_tick_ms < 500) {
        return;
    }
    g_last_tick_ms = now;

    std::uintptr_t thread{};
    if (!ensure_manager_located(thread) || !g_manager_obj) return;

    std::uint32_t flags{};
    if (!safe_read(g_manager_obj + kObjFlagsOffset, flags)) return;

    if (keep_saving && (g_cleanup_requested.exchange(false, std::memory_order_acq_rel) || profile_taint_set())) {
        undo_session_penalties(thread, g_manager_obj, flags);
        if (!safe_read(g_manager_obj + kObjFlagsOffset, flags)) return;
    }

    const std::uint32_t target_flags = compute_target_flags(
        flags, keep_saving, unlock_before_story, unlock_all,
        g_managed_penalty_guard, g_managed_story_override, g_managed_unlock_all);

    if (target_flags != flags) {
        safe_write(g_manager_obj + kObjFlagsOffset, target_flags);
        flags = target_flags;
    }

    g_managed_penalty_guard = keep_saving;
    g_managed_story_override = unlock_before_story || unlock_all;
    g_managed_unlock_all = unlock_all;

    if ((unlock_before_story || unlock_all) && script_vtable_matches()) {
        if ((flags & kFlagActive) == 0) {
            const std::uint64_t args[2]{static_cast<std::uint64_t>(g_manager_obj), 1ull};
            invoke_script_method(thread, kMethodSetActive, 2, args);
        }
        std::uint8_t listener_init{};
        if (safe_read(g_manager_obj + kObjListenerInitOffset, listener_init) && listener_init == 0) {
            const std::uint64_t args_pop[2]{static_cast<std::uint64_t>(g_manager_obj), 1ull};
            invoke_script_method(thread, kMethodPopulateUnlocks, 2, args_pop);
            const std::uint64_t args_init[1]{static_cast<std::uint64_t>(g_manager_obj)};
            invoke_script_method(thread, kMethodInitUnlockToasts, 1, args_init);
        }
    }
}

void shutdown() {
    for (auto& t : g_toggles) t.store(false, std::memory_order_release);
    g_cleanup_requested.store(false, std::memory_order_release);
    g_force_tick.store(false, std::memory_order_release);
    g_cached_type_record = 0;
    g_cached_program = 0;
    g_cached_vtable = 0;
    g_cached_vtable_count = 0;
    g_manager_obj = 0;
    g_managed_penalty_guard = false;
    g_managed_story_override = false;
    g_managed_unlock_all = false;
    g_last_tick_ms = 0;
    g_last_scan_ms = 0;
}

} // namespace cheat_features
