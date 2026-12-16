#pragma once

#include <cstdint>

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

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool toggle_enabled(Toggle toggle) noexcept;
bool set_toggle(Toggle toggle, bool value) noexcept;

void tick();
void shutdown();

} // namespace cheat_features
