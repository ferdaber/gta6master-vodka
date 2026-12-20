#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace cheat_features {

enum class Toggle {
    KeepSavingAndProgress = 0,
    UnlockBeforeStoryEnd = 1,
    UnlockAll = 2,
    Count = 3,
};

// c3607fd5:T829 flags bitfield (VM +600 / live obj +0x260).
inline constexpr std::uint32_t kFlagActive = 0x00000002u;
inline constexpr std::uint32_t kFlagPenaltiesApplied = 0x00000008u;
inline constexpr std::uint32_t kFlagWarningToastShown = 0x00000010u;
inline constexpr std::uint32_t kFlagBypassStoryGate = 0x00000080u;
inline constexpr std::uint32_t kFlagBypassChallengeGate = 0x00000100u;
inline constexpr std::uint32_t kT829Slot8InitOffset = 0x09B068u;

inline constexpr std::uint32_t kStoryCompleteUnlockHash = 0xCA39875Fu;

// IsUnlockFlagSet mask 2 is the "earned" bit (native 0x49FBF18A3B499F38 always passes 2).
inline constexpr std::uint8_t kUnlockMaskEarned = 2;

// Sorted 61-entry table of built-in cheat challenge unlock hashes from c3607fd5:f_043b04.
inline constexpr std::uint32_t kCheatUnlockHashes[]{
    0x008ED056u, 0x04D370A8u, 0x0E0AC767u, 0x139E9B12u, 0x17F89863u, 0x19129EC4u,
    0x1DBF68A3u, 0x1E0527B4u, 0x2429A411u, 0x26404EC9u, 0x2891BFCCu, 0x298F1645u,
    0x2F1E4968u, 0x3ADB11E6u, 0x469E81ECu, 0x474DB6D9u, 0x56BB6E7Cu, 0x5B080184u,
    0x5B9E0288u, 0x64957D65u, 0x65F55E03u, 0x6A5DE5C5u, 0x6C8E9CD4u, 0x6CD2A519u,
    0x6F326B08u, 0x7EC5C8FFu, 0x7F287FC1u, 0x8053CBF3u, 0x813BB5B8u, 0x853F816Fu,
    0x8D026B8Au, 0x90676C42u, 0x91E96F1Eu, 0x92817186u, 0x980126F2u, 0x9B194B6Fu,
    0x9CD9EBEFu, 0x9DEE5781u, 0xA43F93F2u, 0xA7AD0FDAu, 0xA8D04890u, 0xAA4633E9u,
    0xAFBB1143u, 0xB4D6E48Eu, 0xB5FE376Fu, 0xB92C5887u, 0xBB1B89C4u, 0xBB75EDDFu,
    0xBB7EEDEDu, 0xC6D9590Bu, 0xC8EBD173u, 0xD0A22D4Cu, 0xD32171B5u, 0xD5998D92u,
    0xD6B40416u, 0xE117791Cu, 0xE13DE1D8u, 0xF0623E2Au, 0xF1BBDA66u, 0xF57F51BFu,
    0xFDE0F9EEu,
};

// A temporary per-hash override for one tool's give: only `forced` (when not 0), only the "earned"
// question (mask 2). Independent of the toggles below.
[[nodiscard]] constexpr bool should_force_unlock(std::uint32_t hash, std::uint32_t forced, std::uint8_t mask) noexcept {
    return forced != 0 && hash == forced && mask == kUnlockMaskEarned;
}

[[nodiscard]] inline bool should_override_unlock(
    std::uint32_t hash, bool unlock_before_story, bool unlock_all) noexcept {
    if ((unlock_before_story || unlock_all) && hash == kStoryCompleteUnlockHash) return true;
    if (unlock_all && std::binary_search(std::begin(kCheatUnlockHashes), std::end(kCheatUnlockHashes), hash))
        return true;
    return false;
}

// Computes the updated T829 flags value while preserving unrelated engine bits
// and only clearing bits that this module previously set.
[[nodiscard]] inline std::uint32_t compute_target_flags(
    std::uint32_t current_flags,
    bool keep_saving,
    bool unlock_before_story,
    bool unlock_all,
    bool managed_penalty_guard,
    bool managed_story_override,
    bool managed_unlock_all) noexcept {
    std::uint32_t flags = current_flags;

    if (keep_saving) {
        flags |= (kFlagPenaltiesApplied | kFlagWarningToastShown);
    } else if (managed_penalty_guard) {
        flags &= ~kFlagPenaltiesApplied;
    }

    if (unlock_before_story || unlock_all) {
        flags |= kFlagBypassStoryGate;
    } else if (managed_story_override) {
        flags &= ~kFlagBypassStoryGate;
    }

    if (unlock_all) {
        flags |= kFlagBypassChallengeGate;
    } else if (managed_unlock_all) {
        flags &= ~kFlagBypassChallengeGate;
    }

    return flags;
}

[[nodiscard]] inline bool is_valid_t829_vtable(std::uint32_t slot8_offset) noexcept {
    return slot8_offset == kT829Slot8InitOffset;
}

// Runtime lifecycle.
void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept;

// IsUnlockFlagSet hook (menu thread owns install/remove via apply_hook_request / shutdown).
bool apply_hook_request() noexcept;
bool disable_hook() noexcept;
[[nodiscard]] bool idle() noexcept;
bool remove_hook() noexcept;

// True once the menu thread has installed the IsUnlockFlagSet hook (any thread).
[[nodiscard]] bool unlock_hook_installed() noexcept;

// Temporary override of IsUnlockFlagSet(mgr, hash, 2) for ONE hash (0 clears it). Any thread. Asks the
// menu thread to install the hook when it is not installed yet. Used only while a tool is being given;
// nothing is persisted. forced_unlock_hits counts the answers given.
bool force_unlock(std::uint32_t hash) noexcept;
[[nodiscard]] std::uint32_t forced_unlock_hits() noexcept;
// Game script thread. Reads the unlock table (guarded copies, no lock): is `hash` registered?
// `readable` is false when the table could not be read.
// When registered, `entry` is the address of the entry's flags byte (0 when the pointer could not be
// read) and `flags` its value when `flags_readable`. No allocation, no logging (usable inside a scope).
struct UnlockEntry {
    bool readable{};
    bool registered{};
    std::uintptr_t entry{};
    bool flags_readable{};
    std::uint8_t flags{};
};
UnlockEntry read_unlock_entry(std::uint32_t hash) noexcept;

// What prepare() received, and the unlock manager pointer's address decoded from the code beside the
// IsUnlockFlagSet native (0 when unknown). Any thread.
[[nodiscard]] std::uintptr_t image_base() noexcept;
[[nodiscard]] std::uintptr_t text_start() noexcept;
[[nodiscard]] std::uintptr_t text_end() noexcept;
[[nodiscard]] std::uintptr_t unlock_manager_global() noexcept;

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool toggle_enabled(Toggle toggle) noexcept;
bool set_toggle(Toggle toggle, bool value) noexcept;

// The located and validated cheat manager (c3607fd5:T829), for calling the game's own cheat handlers.
struct Manager {
    std::uintptr_t object{};   // Object start; VM field +N is at object + 8 + N.
    std::uintptr_t program{};  // Program object of c3607fd5, as script_call wants it.
    std::uint32_t flags{};     // VM +600 at the time of the call.
};
// Game script thread only. Revalidates the cached manager on every call (object header must still
// name the T829 type record of program c3607fd5) and scans the heap when none is cached. Returns
// false, with `failure` naming the step, when the manager cannot be used.
bool locate_manager(Manager& out, const char*& failure, bool force_scan) noexcept;
// The same checks on the cached manager only: never scans, never allocates. For use while the
// script VM lock is held (script_call's argument callback), where the GC cannot move the object.
bool revalidate_manager(Manager& out, const char*& failure) noexcept;

void tick();
void shutdown();

} // namespace cheat_features
