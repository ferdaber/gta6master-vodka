#include "fitness_features.hpp"

#include "fault_guard.hpp"
#include "script_call.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "process_memory.hpp"
#include "scan_backoff.hpp"

#include <Windows.h>
#include <MinHook.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace fitness_features {

namespace {

// Update-resilient byte patterns in .text (verified on Scarlett 1.0.2.1).
// kGcCheck locates both P_YOUNG_SPACE (+3) and P_OLD_SPACE (+39) globals.
constexpr const char* kGcCheckPattern =
    "48 8B 05 ?? ?? ?? ?? 48 89 1E 48 8D 88 FF FF 1F 00 48 39 D8 0F 96 C0 48 39 D9 0F 93 C1 "
    "20 C1 80 F9 01 75 ?? 48 2B 35 ?? ?? ?? ??";
constexpr std::uint64_t kGetSkillTuningHash = 0x55413AD8FBD994C2ull;
constexpr std::uint64_t kHasUnlockTagHash = 0xD0D3FDB70A5FEE95ull;
constexpr std::uint32_t kLuciaStrengthUnlockTag = 0x8BC45883u;
constexpr std::uint32_t kGamemodesProgramHash = 0x17CA1D94u;
constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;

// Controller vtable slots (17ca1d94:T2973 Lucia / T4469 Jason).
constexpr std::uint16_t kSlotAddStrengthPoints = 26;
constexpr std::uint16_t kSlotAddCardioPoints = 27;
constexpr std::uint16_t kSlotAddFocusPoints = 28;

// Controller & save_data raw object offsets (obj + 8 + VM offset).
constexpr std::size_t kCtrlScopeOffset = 0x14;
constexpr std::size_t kCtrlSaveDataOffset = 0x50;
constexpr std::size_t kCtrlNowTsOffset = 0x60;
constexpr std::size_t kCtrlLuciaBonusFlagOffset = 0x6B; // VM +99
constexpr std::size_t kCtrlLastMealOffset = 0x78;       // VM +112
constexpr std::size_t kCtrlLastSleepOffset = 0x7C;      // VM +116
constexpr std::size_t kCtrlIsHungryOffset = 0x80;       // VM +120
constexpr std::size_t kCtrlIsTiredOffset = 0x81;        // VM +121

constexpr std::size_t kSaveCharHashOffset = 0x08;
constexpr std::size_t kSaveWeightLevelOffset = 0x10;
constexpr std::size_t kSaveStrengthLevelOffset = 0x1C;
constexpr std::size_t kSaveStrengthPipsOffset = 0x24;
constexpr std::size_t kSaveCardioLevelOffset = 0x28;
constexpr std::size_t kSaveCardioPipsOffset = 0x30;
constexpr std::size_t kSaveFocusLevelOffset = 0x34;
constexpr std::size_t kSaveTimersListOffset = 0x70;

constexpr std::size_t kListItemsOffset = 0x08;
constexpr std::size_t kListCountOffset = 0x10;
constexpr std::size_t kArrayElemSizeOffset = 0x10;
constexpr std::size_t kArrayDataOffset = 0x28;

constexpr std::size_t kTypeRecordHashOffset = 0x10;
constexpr std::size_t kTypeRecordProgramOffset = 0x50;
constexpr std::size_t kTypeRecordVtableOffset = 0x58;
constexpr std::size_t kTypeRecordVtableCountOffset = 0x7E;
constexpr std::size_t kProgramNameHashOffset = 0x10;

struct CharacterSpec {
    const char* name;
    std::uint64_t ctrl_type_hash;
    std::uint64_t save_type_hash;
    std::uint32_t char_hash;
    std::uint32_t stat_scope;
};

constexpr CharacterSpec kCharacters[2]{
    {"Lucia", 0x7A68885AE5FD191Aull, 0x212ADFF2C2AE31BEull, 0xD058819Fu, 0xB3634B85u},
    {"Jason", 0xB7B283EC17D6708Bull, 0xA18D039024CD9591ull, 0x072B3FF4u, 0x25350E5Cu},
};

struct CharacterPointers {
    std::uintptr_t ctrl{};
    std::uintptr_t save{};
};

struct NativeCallFrame {
    std::uint64_t* arguments;
    void* return_value;
    std::int32_t argument_count;
    std::uint32_t reserved;
};

using NativeHandlerFn = void (*)(NativeCallFrame*);

// Resolved engine targets.
std::atomic<std::uintptr_t> g_young_space_global{};
std::atomic<std::uintptr_t> g_old_space_global{};
std::atomic<std::uintptr_t> g_tuning_handler_addr{};

std::atomic<bool> g_heap_available{};
std::atomic<bool> g_multiplier_available{};

// GetSkillTuning hook state (installed/removed by menu thread or shutdown).
std::atomic<NativeHandlerFn> g_original_tuning_handler{};
std::atomic<unsigned> g_active_hook_calls{};
std::atomic<bool> g_hook_install_requested{};
bool g_hook_installed{};

std::atomic<int> g_multipliers[3]{1, 1, 1};
std::atomic<bool> g_toggles[static_cast<std::size_t>(Toggle::Count)]{};

thread_local bool t_bypass_tuning_hook = false;

// Script-thread-only cached object pointers and throttles.
CharacterPointers g_chars[2]{};
ULONGLONG g_last_tick_ms{};
scan_backoff::State g_scan; // heap-scan retry timing: reset when both are found, on a force and when a need starts
bool g_was_needed{};        // tick(): the characters were needed on the previous tick
constexpr ULONGLONG kPageOpenMs = 2000; // the page counts as open this long after the menu last asked
std::atomic<ULONGLONG> g_asked_ms{};    // menu thread: when character_snapshot() was last called

// Snapshot shared with the menu thread.
std::mutex g_snapshot_mutex;
CharacterSnapshot g_snapshots[2]{};

template <typename T>
bool safe_read(std::uintptr_t address, T& out) noexcept {
    return game_memory::read(address, out);
}

template <typename T>
bool safe_write(std::uintptr_t address, const T& value) noexcept {
    return game_memory::write(address, value);
}

bool resolve_rip_relative(std::uintptr_t instruction, std::size_t disp_offset,
                          std::size_t insn_size, std::uintptr_t& out) noexcept {
    std::int32_t disp{};
    if (!safe_read(instruction + disp_offset, disp)) return false;
    out = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(instruction + insn_size) + disp);
    return true;
}

int multiplier_for_skill_enum(std::uint32_t skill_enum) noexcept {
    switch (skill_enum) {
        case 0: return g_multipliers[static_cast<std::size_t>(Skill::Cardio)].load(std::memory_order_acquire);
        case 1: return g_multipliers[static_cast<std::size_t>(Skill::Strength)].load(std::memory_order_acquire);
        case 3: return g_multipliers[static_cast<std::size_t>(Skill::Focus)].load(std::memory_order_acquire);
        default: return 1;
    }
}

void hooked_get_skill_tuning(NativeCallFrame* frame) {
    g_active_hook_calls.fetch_add(1, std::memory_order_acq_rel);
    const auto original = g_original_tuning_handler.load(std::memory_order_acquire);
    if (original) original(frame);

    if (!t_bypass_tuning_hook && frame) {
        thread_local alignas(8) std::uint8_t scaled_tuning[24]{};
        auto* buf = scaled_tuning;
        fault_guard::guarded([frame, buf] {
            if (frame->argument_count < 4 || !frame->arguments || !frame->return_value) return;
            const auto skill_enum = static_cast<std::uint32_t>(frame->arguments[1]);
            const int mult = multiplier_for_skill_enum(skill_enum);
            if (mult <= 1) return;

            const auto tuning_ptr = *reinterpret_cast<const std::uintptr_t*>(frame->return_value);
            if (tuning_ptr < 0x10000) return;

            std::memcpy(buf, reinterpret_cast<const void*>(tuning_ptr), 24);
            std::int32_t req{};
            std::memcpy(&req, buf + 8, sizeof(req));
            if (req <= 0) return;

            const std::int32_t new_req = scale_tuning_requirement(req, mult);
            std::memcpy(buf + 8, &new_req, sizeof(new_req));
            *reinterpret_cast<std::uintptr_t*>(frame->return_value) =
                reinterpret_cast<std::uintptr_t>(buf);
        });
    }

    g_active_hook_calls.fetch_sub(1, std::memory_order_acq_rel);
}

bool validate_character_pair(int character, std::uintptr_t ctrl, std::uintptr_t& out_save) noexcept {
    if (character < 0 || character > 1 || ctrl < 0x10000 || (ctrl & 7u) != 0) return false;
    const auto& spec = kCharacters[character];

    std::uint64_t ctrl_header{};
    std::uint32_t scope{};
    std::uintptr_t save{};
    if (!safe_read(ctrl, ctrl_header) || !safe_read(ctrl + kCtrlScopeOffset, scope) ||
        scope != spec.stat_scope || !safe_read(ctrl + kCtrlSaveDataOffset, save))
        return false;

    const auto ctrl_rec = static_cast<std::uintptr_t>(ctrl_header & kHeaderMask);
    std::uint64_t ctrl_hash{};
    if (!safe_read(ctrl_rec + kTypeRecordHashOffset, ctrl_hash) || ctrl_hash != spec.ctrl_type_hash)
        return false;

    std::uint64_t save_header{};
    std::uint32_t char_hash{};
    if (!safe_read(save, save_header) || !safe_read(save + kSaveCharHashOffset, char_hash) ||
        char_hash != spec.char_hash)
        return false;

    const auto save_rec = static_cast<std::uintptr_t>(save_header & kHeaderMask);
    std::uint64_t save_hash{};
    if (!safe_read(save_rec + kTypeRecordHashOffset, save_hash) || save_hash != spec.save_type_hash)
        return false;

    out_save = save;
    return true;
}

void scan_heap_space(std::uintptr_t space_global, std::size_t& budget) {
    if (!space_global || (g_chars[0].ctrl && g_chars[1].ctrl)) return;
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
            for (std::size_t off = 0; off < to_read && !(g_chars[0].ctrl && g_chars[1].ctrl); off += kChunk) {
                const std::size_t len = (std::min)(kChunk, to_read - off);
                if (!game_memory::read(region_base + off, buffer.data(), len)) continue;
                // ctrl is 8-byte aligned; ctrl + 0x14 (stat_scope) sits at 8k + 4.
                for (std::size_t pos = 4; pos + 4 <= len; pos += 8) {
                    std::uint32_t word{};
                    std::memcpy(&word, buffer.data() + pos, sizeof(word));
                    for (int ch = 0; ch < 2; ++ch) {
                        if (g_chars[ch].ctrl || word != kCharacters[ch].stat_scope) continue;
                        const std::uintptr_t hit_addr = region_base + off + pos;
                        if (hit_addr < kCtrlScopeOffset) continue;
                        const std::uintptr_t candidate = hit_addr - kCtrlScopeOffset;
                        std::uintptr_t save{};
                        if (validate_character_pair(ch, candidate, save)) {
                            g_chars[ch] = {candidate, save};
                            char msg[160];
                            std::snprintf(msg, sizeof(msg),
                                "Fitness: located %s controller=0x%llX save=0x%llX.",
                                kCharacters[ch].name,
                                static_cast<unsigned long long>(candidate),
                                static_cast<unsigned long long>(save));
                            gta6master_log::write(msg);
                        }
                    }
                }
            }
        }
        addr = region_base + region_size;
    }
}

void ensure_characters_located(bool force_scan, bool allow_scan = true) {
    if (!g_heap_available.load(std::memory_order_acquire)) return;
    for (int ch = 0; ch < 2; ++ch) {
        if (g_chars[ch].ctrl) {
            std::uintptr_t save{};
            if (!validate_character_pair(ch, g_chars[ch].ctrl, save)) {
                g_chars[ch] = {};
            } else {
                g_chars[ch].save = save;
            }
        }
    }
    if (g_chars[0].ctrl && g_chars[1].ctrl) return;

    const ULONGLONG now = GetTickCount64();
    if (!force_scan && (!allow_scan || !scan_backoff::due(g_scan, now))) return;

    std::size_t budget = 128u * 1024u * 1024u;
    scan_heap_space(g_old_space_global.load(std::memory_order_acquire), budget);
    scan_heap_space(g_young_space_global.load(std::memory_order_acquire), budget);
    if (g_chars[0].ctrl && g_chars[1].ctrl) scan_backoff::reset(g_scan);
    else scan_backoff::missed(g_scan, now);
}

bool maintain_character_timers(std::uintptr_t save, const TimerMaintenance& maintenance) noexcept {
    std::uintptr_t list_ptr{};
    if (!safe_read(save + kSaveTimersListOffset, list_ptr) || list_ptr < 0x10000) return false;
    std::uintptr_t items_ptr{};
    std::int32_t count{};
    if (!safe_read(list_ptr + kListItemsOffset, items_ptr) ||
        !safe_read(list_ptr + kListCountOffset, count) ||
        items_ptr < 0x10000 || count <= 0 || count > 32)
        return false;
    std::uint32_t elem_size{};
    if (!safe_read(items_ptr + kArrayElemSizeOffset, elem_size) || elem_size != sizeof(TimerEntry))
        return false;

    std::array<TimerEntry, 32> entries{};
    const std::size_t byte_len = static_cast<std::size_t>(count) * sizeof(TimerEntry);
    if (!game_memory::read(items_ptr + kArrayDataOffset, entries.data(), byte_len)) return false;

    const auto result = apply_timer_maintenance(entries.data(), static_cast<std::size_t>(count), maintenance);
    if (!result.changed) return true;

    if (!game_memory::write(items_ptr + kArrayDataOffset, entries.data(), byte_len)) return false;
    if (result.new_count != static_cast<std::size_t>(count)) {
        const auto new_count = static_cast<std::int32_t>(result.new_count);
        if (!safe_write(list_ptr + kListCountOffset, new_count)) return false;
    }
    return true;
}

void refresh_snapshots() {
    CharacterSnapshot local[2]{};
    for (int ch = 0; ch < 2; ++ch) {
        if (!g_chars[ch].ctrl || !g_chars[ch].save) continue;
        const auto ctrl = g_chars[ch].ctrl;
        const auto save = g_chars[ch].save;
        std::int32_t str_lvl{}, str_pips{}, car_lvl{}, car_pips{}, foc_lvl{}, weight_lvl{};
        if (!safe_read(save + kSaveStrengthLevelOffset, str_lvl) ||
            !safe_read(save + kSaveStrengthPipsOffset, str_pips) ||
            !safe_read(save + kSaveCardioLevelOffset, car_lvl) ||
            !safe_read(save + kSaveCardioPipsOffset, car_pips) ||
            !safe_read(save + kSaveFocusLevelOffset, foc_lvl) ||
            !safe_read(save + kSaveWeightLevelOffset, weight_lvl))
            continue;

        int str_max = 3;
        if (ch == 0) {
            std::uint8_t bonus_flag{};
            const bool unlocked_flag = (safe_read(ctrl + kCtrlLuciaBonusFlagOffset, bonus_flag) && bonus_flag != 0) ||
                str_lvl > 3;
            bool unlocked_tag = false;
            if (!unlocked_flag && weight_lvl <= 0 && native_invoker::find_handler(kHasUnlockTagHash)) {
                unlocked_tag = native_invoker::invoke<bool>(kHasUnlockTagHash, kLuciaStrengthUnlockTag);
            }
            if (unlocked_flag || unlocked_tag) str_max = 4;
        }

        local[ch] = {true, str_lvl, str_max, str_pips, car_lvl, car_pips, foc_lvl};
    }

    std::lock_guard lock(g_snapshot_mutex);
    g_snapshots[0] = local[0];
    g_snapshots[1] = local[1];
}

struct SkillTuningInfo {
    bool found{};
    std::int32_t req{};
    std::int32_t cap_flag{};
};

SkillTuningInfo query_unscaled_tuning(std::uint32_t char_hash, std::int32_t skill_enum, std::int32_t level) noexcept {
    SkillTuningInfo out{};
    if (!native_invoker::find_handler(kGetSkillTuningHash)) return out;
    t_bypass_tuning_hook = true;
    std::uint32_t found_flag = 0;
    const auto ptr = native_invoker::invoke<std::uintptr_t>(
        kGetSkillTuningHash, char_hash, skill_enum, level, &found_flag);
    t_bypass_tuning_hook = false;

    if (!found_flag || ptr < 0x10000) return out;
    std::int32_t req{}, cap_flag{};
    if (!safe_read(ptr + 8, req) || !safe_read(ptr + 20, cap_flag)) return out;
    out.found = true;
    out.req = req;
    out.cap_flag = cap_flag;
    return out;
}

const char* skill_name(Skill skill) noexcept {
    switch (skill) {
        case Skill::Strength: return "Strength";
        case Skill::Cardio: return "Cardio";
        case Skill::Focus: return "Focus";
    }
    return "Unknown";
}

const char* toggle_name(Toggle toggle) noexcept {
    switch (toggle) {
        case Toggle::DisableStrengthDecay: return "disable_strength_decay";
        case Toggle::DisableCardioDecay: return "disable_cardio_decay";
        case Toggle::DisableHunger: return "disable_hunger";
        case Toggle::DisableTiredness: return "disable_tiredness";
        case Toggle::DisableStrengthCooldown: return "disable_strength_cooldown";
        case Toggle::DisableCardioCooldown: return "disable_cardio_cooldown";
        case Toggle::Count: break;
    }
    return "unknown";
}

} // namespace

void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    g_heap_available.store(false, std::memory_order_release);
    g_multiplier_available.store(false, std::memory_order_release);
    g_young_space_global.store(0, std::memory_order_release);
    g_old_space_global.store(0, std::memory_order_release);
    g_tuning_handler_addr.store(0, std::memory_order_release);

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

    if (const auto handler = native_invoker::find_handler(kGetSkillTuningHash)) {
        const auto addr = reinterpret_cast<std::uintptr_t>(handler);
        if (addr >= text_start && addr + 16 <= text_end) {
            g_tuning_handler_addr.store(addr, std::memory_order_release);
            g_multiplier_available.store(true, std::memory_order_release);
            // If a saved multiplier > 1x was loaded before the game became ready, arm hook installation.
            for (const auto& m : g_multipliers) {
                if (m.load(std::memory_order_acquire) > 1) {
                    g_hook_install_requested.store(true, std::memory_order_release);
                    break;
                }
            }
        }
    }

    char msg[160];
    std::snprintf(msg, sizeof(msg),
        "Fitness runtime prepared: heap=%s, script_call=%s, multiplier_hook=%s.",
        g_heap_available.load() ? "ok" : "unavailable",
        script_call::available() ? "ok" : "unavailable",
        g_multiplier_available.load() ? "ok" : "unavailable");
    gta6master_log::write(msg);
}

bool multiplier_available() noexcept {
    return native_invoker::ready() && g_multiplier_available.load(std::memory_order_acquire);
}

int multiplier(Skill skill) noexcept {
    return g_multipliers[static_cast<std::size_t>(skill)].load(std::memory_order_acquire);
}

bool set_multiplier(Skill skill, int value) noexcept {
    if (!valid_multiplier(value)) return false;
    g_multipliers[static_cast<std::size_t>(skill)].store(value, std::memory_order_release);
    if (value > 1 && g_multiplier_available.load(std::memory_order_acquire)) {
        g_hook_install_requested.store(true, std::memory_order_release);
    }
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Fitness %s gain multiplier set to %dx.", skill_name(skill), value);
    gta6master_log::write(msg);
    return true;
}

bool apply_hook_request() noexcept {
    if (!g_hook_install_requested.exchange(false, std::memory_order_acq_rel)) return true;
    if (g_hook_installed) return true;
    if (!g_multiplier_available.load(std::memory_order_acquire)) return false;
    const auto target_addr = g_tuning_handler_addr.load(std::memory_order_acquire);
    if (!target_addr) return false;

    void* original{};
    auto* target = reinterpret_cast<void*>(target_addr);
    if (MH_CreateHook(target, reinterpret_cast<void*>(&hooked_get_skill_tuning), &original) != MH_OK) {
        gta6master_log::write("Fitness: could not create GetSkillTuning hook; gain multipliers disabled.");
        g_multiplier_available.store(false, std::memory_order_release);
        for (auto& m : g_multipliers) m.store(1, std::memory_order_release);
        return false;
    }
    g_original_tuning_handler.store(reinterpret_cast<NativeHandlerFn>(original), std::memory_order_release);
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original_tuning_handler.store(nullptr, std::memory_order_release);
        gta6master_log::write("Fitness: could not enable GetSkillTuning hook; gain multipliers disabled.");
        g_multiplier_available.store(false, std::memory_order_release);
        for (auto& m : g_multipliers) m.store(1, std::memory_order_release);
        return false;
    }
    g_hook_installed = true;
    gta6master_log::write("Fitness: GetSkillTuning hook enabled.");
    return true;
}

bool disable_hook() noexcept {
    g_multiplier_available.store(false, std::memory_order_release);
    g_hook_install_requested.store(false, std::memory_order_release);
    for (auto& m : g_multipliers) m.store(1, std::memory_order_release);
    const auto target_addr = g_tuning_handler_addr.load(std::memory_order_acquire);
    return !g_hook_installed || !target_addr ||
        MH_DisableHook(reinterpret_cast<void*>(target_addr)) == MH_OK;
}

bool idle() noexcept {
    return g_active_hook_calls.load(std::memory_order_acquire) == 0;
}

bool remove_hook() noexcept {
    const auto target_addr = g_tuning_handler_addr.load(std::memory_order_acquire);
    if (g_hook_installed && target_addr &&
        MH_RemoveHook(reinterpret_cast<void*>(target_addr)) != MH_OK)
        return false;
    g_hook_installed = false;
    g_original_tuning_handler.store(nullptr, std::memory_order_release);
    g_tuning_handler_addr.store(0, std::memory_order_release);
    return true;
}

bool toggles_available() noexcept {
    return native_invoker::ready() && g_heap_available.load(std::memory_order_acquire);
}

bool toggle_enabled(Toggle toggle) noexcept {
    const auto index = static_cast<std::size_t>(toggle);
    return index < std::size(g_toggles) && g_toggles[index].load(std::memory_order_acquire);
}

bool set_toggle(Toggle toggle, bool value) noexcept {
    const auto index = static_cast<std::size_t>(toggle);
    if (index >= std::size(g_toggles)) return false;
    if (value && !toggles_available()) return false;
    g_toggles[index].store(value, std::memory_order_release);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Fitness toggle %s %s.", toggle_name(toggle),
        value ? "enabled" : "disabled");
    gta6master_log::write(msg);
    return true;
}

CharacterSnapshot character_snapshot(int character) noexcept {
    if (character < 0 || character > 1) return {};
    g_asked_ms.store(GetTickCount64(), std::memory_order_release); // tells tick() the page is open
    std::lock_guard lock(g_snapshot_mutex);
    return g_snapshots[character];
}

bool level_up_available() noexcept {
    return native_invoker::ready() &&
        g_heap_available.load(std::memory_order_acquire) &&
        script_call::usable() &&
        native_invoker::find_handler(kGetSkillTuningHash) != nullptr;
}

bool increase_level(int character, Skill skill) {
    if (!level_up_available() || character < 0 || character > 1) return false;
    return game_features::queue_action(i18n::Text::ActionQueued, [character, skill]() -> i18n::Text {
        ensure_characters_located(true);
        const auto ctrl = g_chars[character].ctrl;
        const auto save = g_chars[character].save;
        if (!ctrl || !save) {
            gta6master_log::write("Fitness level-up failed: character controller not found (not in Story Mode).");
            return i18n::Text::LocalPlayerNotReady;
        }

        // Resolve program pointer and Add*Points vtable method dynamically from live TypeRecord.
        std::uint64_t ctrl_header{};
        if (!safe_read(ctrl, ctrl_header)) return i18n::Text::ProgressFailed;
        const auto ctrl_rec = static_cast<std::uintptr_t>(ctrl_header & kHeaderMask);
        std::uintptr_t program{}, vtable{};
        std::uint16_t vtable_count{};
        std::uint32_t prog_hash{};
        if (!safe_read(ctrl_rec + kTypeRecordProgramOffset, program) ||
            !safe_read(ctrl_rec + kTypeRecordVtableOffset, vtable) ||
            !safe_read(ctrl_rec + kTypeRecordVtableCountOffset, vtable_count) ||
            !safe_read(program + kProgramNameHashOffset, prog_hash) ||
            prog_hash != kGamemodesProgramHash) {
            gta6master_log::write("Fitness level-up failed: could not validate controller TypeRecord or program.");
            return i18n::Text::ProgressFailed;
        }

        std::uint16_t slot = kSlotAddStrengthPoints;
        std::int32_t skill_enum = 1;
        std::size_t lvl_off = kSaveStrengthLevelOffset;
        std::size_t pips_off = kSaveStrengthPipsOffset;
        std::uint32_t argc = 3;
        bool has_pips = true;
        if (skill == Skill::Cardio) {
            slot = kSlotAddCardioPoints;
            skill_enum = 0;
            lvl_off = kSaveCardioLevelOffset;
            pips_off = kSaveCardioPipsOffset;
            argc = 2;
        } else if (skill == Skill::Focus) {
            slot = kSlotAddFocusPoints;
            skill_enum = 3;
            lvl_off = kSaveFocusLevelOffset;
            pips_off = 0;
            argc = 2;
            has_pips = false;
        }

        std::uint32_t code_off{};
        bool vtable_ok = false;
        fault_guard::guarded([&] {
            vtable_ok = read_vtable_method_offset(
                reinterpret_cast<const void*>(vtable), vtable_count, slot, code_off);
        });
        if (!vtable_ok) {
            gta6master_log::write("Fitness level-up failed: could not resolve Add*Points vtable entry.");
            return i18n::Text::ProgressFailed;
        }

        std::int32_t cur_lvl{}, cur_pips{}, weight_lvl{};
        if (!safe_read(save + lvl_off, cur_lvl) ||
            !safe_read(save + kSaveWeightLevelOffset, weight_lvl) ||
            (has_pips && !safe_read(save + pips_off, cur_pips)))
            return i18n::Text::ProgressFailed;

        const auto tuning = query_unscaled_tuning(kCharacters[character].char_hash, skill_enum, cur_lvl);
        if (!tuning.found || tuning.req <= 0) {
            refresh_snapshots();
            return i18n::Text::FitnessAlreadyMax;
        }
        if (tuning.cap_flag >= 2) {
            bool allow_lucia_extra = false;
            if (character == 0 && skill == Skill::Strength) {
                std::uint8_t bonus_flag{};
                const bool cached = safe_read(ctrl + kCtrlLuciaBonusFlagOffset, bonus_flag) && bonus_flag != 0;
                const bool tag_active = weight_lvl <= 0 &&
                    native_invoker::find_handler(kHasUnlockTagHash) &&
                    native_invoker::invoke<bool>(kHasUnlockTagHash, kLuciaStrengthUnlockTag);
                allow_lucia_extra = (cached || tag_active) && cur_lvl < 4;
            }
            if (!allow_lucia_extra) {
                refresh_snapshots();
                return i18n::Text::FitnessAlreadyMax;
            }
        }

        const auto context = native_invoker::find_script_context_for_programs({kGamemodesProgramHash});
        if (!context.context) {
            gta6master_log::write("Fitness level-up failed: no running script context for the gamemodes program.");
            return i18n::Text::LocalPlayerNotReady;
        }

        TimerMaintenance clear_cd{};
        clear_cd.strip_strength_cooldown = (skill == Skill::Strength);
        clear_cd.strip_cardio_cooldown = (skill == Skill::Cardio);

        const int passes = has_pips ? std::clamp(3 - cur_pips, 1, 3) : 1;
        // Pass 2x req (clamped internally to req) so 0.75x hunger/fatigue penalty cannot leave a pass short.
        constexpr auto kMaxInt32 = (std::numeric_limits<std::int32_t>::max)();
        const std::int32_t pts = tuning.req <= (kMaxInt32 / 2) ? tuning.req * 2 : kMaxInt32;

        // The controller and save objects live on the script GC heap and can move while the VM lock
        // is not held. Everything used across a call is resolved again right before it: the call's
        // arguments inside the lock (script_call's fill callback), the save pointer for the timer
        // maintenance and the level read from the validated cache.
        auto live_save = [&]() -> std::uintptr_t {
            ensure_characters_located(false);
            return g_chars[character].save;
        };

        for (int pass = 0; pass < passes; ++pass) {
            if (clear_cd.strip_strength_cooldown || clear_cd.strip_cardio_cooldown) {
                if (const auto fresh = live_save()) maintain_character_timers(fresh, clear_cd);
            }
            auto fill = [&](script_call::CallSpec& spec) noexcept -> bool {
                const auto live = g_chars[character].ctrl;
                std::uintptr_t live_save_ptr{};
                if (!validate_character_pair(character, live, live_save_ptr)) {
                    spec.refusal = "the character controller moved or is no longer valid";
                    return false;
                }
                std::uint64_t header{};
                std::uintptr_t rec{}, live_program{}, live_vtable{};
                std::uint16_t live_count{};
                std::uint32_t live_hash{};
                std::uint32_t live_code{};
                if (!safe_read(live, header)) { spec.refusal = "the controller header could not be read"; return false; }
                rec = static_cast<std::uintptr_t>(header & kHeaderMask);
                if (!safe_read(rec + kTypeRecordProgramOffset, live_program) ||
                    !safe_read(rec + kTypeRecordVtableOffset, live_vtable) ||
                    !safe_read(rec + kTypeRecordVtableCountOffset, live_count) ||
                    !safe_read(live_program + kProgramNameHashOffset, live_hash) || live_hash != kGamemodesProgramHash) {
                    spec.refusal = "the controller type record or program could not be validated";
                    return false;
                }
                if (!read_vtable_method_offset(reinterpret_cast<const void*>(live_vtable), live_count, slot, live_code) ||
                    live_code != code_off) {
                    spec.refusal = "the Add*Points vtable entry changed";
                    return false;
                }
                spec.code_offset = code_off;
                spec.program = live_program;
                spec.argc = argc;
                spec.args[0] = live;
                spec.args[1] = static_cast<std::uint32_t>(pts);
                spec.args[2] = 0;
                return true;
            };
            if (script_call::invoke(context.context, "Fitness", fill) != script_call::Result::Ok) {
                refresh_snapshots();
                return i18n::Text::ProgressFailed;
            }
        }

        // Remove any cooldown timer imposed by our own cheat level-up passes.
        if (clear_cd.strip_strength_cooldown || clear_cd.strip_cardio_cooldown) {
            if (const auto fresh = live_save()) maintain_character_timers(fresh, clear_cd);
        }

        std::int32_t after_lvl = cur_lvl;
        if (const auto fresh = live_save()) safe_read(fresh + lvl_off, after_lvl);
        refresh_snapshots();

        char msg[160];
        std::snprintf(msg, sizeof(msg),
            "Fitness level-up (%s %s): stored %d -> %d (%d pass(es), req=%d).",
            kCharacters[character].name, skill_name(skill), cur_lvl, after_lvl, passes, tuning.req);
        gta6master_log::write(msg);

        if (after_lvl > cur_lvl) return i18n::Text::FitnessLevelApplied;
        return i18n::Text::FitnessAlreadyMax;
    });
}

void tick() {
    if (!g_heap_available.load(std::memory_order_acquire)) return;
    const ULONGLONG now = GetTickCount64();
    if (g_last_tick_ms != 0 && now - g_last_tick_ms < 500) return;
    g_last_tick_ms = now;

    const bool no_str_decay = toggle_enabled(Toggle::DisableStrengthDecay);
    const bool no_car_decay = toggle_enabled(Toggle::DisableCardioDecay);
    const bool no_hunger = toggle_enabled(Toggle::DisableHunger);
    const bool no_tired = toggle_enabled(Toggle::DisableTiredness);
    const bool no_str_cd = toggle_enabled(Toggle::DisableStrengthCooldown);
    const bool no_car_cd = toggle_enabled(Toggle::DisableCardioCooldown);
    const bool any_toggle = no_str_decay || no_car_decay || no_hunger || no_tired || no_str_cd || no_car_cd;

    // Scan the heap only when something needs the characters: a timer toggle, or the page asked for a
    // snapshot lately. Checking the pointers already found and refreshing the snapshots stay cheap.
    const auto asked = g_asked_ms.load(std::memory_order_acquire);
    const bool needed = any_toggle || (asked != 0 && now - asked < kPageOpenMs);
    if (needed && !g_was_needed) scan_backoff::reset(g_scan); // newly needed: scan at once
    g_was_needed = needed;
    ensure_characters_located(false, needed);
    refresh_snapshots();

    if (!any_toggle) return;

    for (int ch = 0; ch < 2; ++ch) {
        const auto ctrl = g_chars[ch].ctrl;
        const auto save = g_chars[ch].save;
        if (!ctrl || !save) continue;

        std::int32_t now_ts{};
        if (!safe_read(ctrl + kCtrlNowTsOffset, now_ts)) continue;

        if (no_hunger && now_ts > 0) {
            safe_write(ctrl + kCtrlLastMealOffset, now_ts);
            const std::uint8_t zero = 0;
            safe_write(ctrl + kCtrlIsHungryOffset, zero);
        }
        if (no_tired && now_ts > 0) {
            safe_write(ctrl + kCtrlLastSleepOffset, now_ts);
            const std::uint8_t zero = 0;
            safe_write(ctrl + kCtrlIsTiredOffset, zero);
        }

        TimerMaintenance m{};
        m.strip_cardio_decay = no_car_decay;
        m.strip_strength_decay = no_str_decay;
        m.strip_strength_cooldown = no_str_cd;
        m.strip_cardio_cooldown = no_car_cd;
        m.refresh_meal = no_hunger && now_ts > 0;
        m.refresh_sleep = no_tired && now_ts > 0;
        m.now_ts = now_ts;
        maintain_character_timers(save, m);
    }
}

void shutdown() {
    for (auto& t : g_toggles) t.store(false, std::memory_order_release);
    for (auto& m : g_multipliers) m.store(1, std::memory_order_release);
    g_chars[0] = {};
    g_chars[1] = {};
    g_last_tick_ms = 0;
    scan_backoff::reset(g_scan);
    g_was_needed = false;
    g_asked_ms.store(0, std::memory_order_release);
    std::lock_guard lock(g_snapshot_mutex);
    g_snapshots[0] = {};
    g_snapshots[1] = {};
}

} // namespace fitness_features
