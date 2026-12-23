#pragma once

#include <cstdint>

// Save during missions (Progress tab, "Saving"): turns "Save Game" in the game's Pause menu back on
// while a mission or another activity blocks it.
//
// Spec: re-kit/reports/save-during-missions-re-report.md. The game script 17ca1d94:T205 keeps a mask of
// reasons why manual saving is blocked and passes "mask is 0" to one Native, only when that changes.
// The Native sets the flag the Pause menu reads. While the switch is on, the trainer reads the mask and
// gives the Native the answer the game would give without the kReasonLocked bit, so every other reason
// still blocks saving. Nothing in the script object is written, and no save is made by the trainer.
namespace mission_save {

inline constexpr std::uint32_t kProgramHash = 0x17CA1D94u;             // gamemodes
inline constexpr std::uint64_t kGateTypeHash = 0x082E8F59048B8531ull;  // 17ca1d94:T205
// i32 reason mask, VM field +28 (a field +N is at object + 8 + N).
inline constexpr std::uintptr_t kGateReasons = 8 + 28;

inline constexpr std::uint64_t kSetManualSaveAllowed = 0xC23D59A3EE379366ull;  // (bool)
inline constexpr std::uint64_t kIsManualSaveAllowed = 0x6803B06A9E424E19ull;   // () -> bool

// "manualsave" is blocked by a game-state tag: missions, other activities, active cheats.
inline constexpr std::uint32_t kReasonLocked = 0x4;
// The bits the game's script uses (2: the game mode, 4: locked, 8: polled, looks like combat).
inline constexpr std::uint32_t kKnownReasons = 0x2 | kReasonLocked | 0x8;

[[nodiscard]] constexpr bool plausible(std::uint32_t reasons) noexcept { return (reasons & ~kKnownReasons) == 0; }

// The answer for the Pause menu: the game's own, or with the switch on, the same without the lock.
[[nodiscard]] constexpr bool allowed(std::uint32_t reasons, bool enabled) noexcept {
    return (enabled ? reasons & ~kReasonLocked : reasons) == 0;
}

// Which of the gate objects on the heap is the live one? A finished session can leave a dead one behind
// until the GC runs. One alone is taken. Among several, the live one is the only one that agrees with the
// flag the game set; that holds only while the trainer has not changed the flag (`overridden`).
// Returns the index, or -1 when it cannot be told.
[[nodiscard]] constexpr int pick_gate(const std::uint32_t* reasons, int count, bool flag, bool overridden) noexcept {
    if (count == 1) return plausible(reasons[0]) ? 0 : -1;
    if (overridden) return -1;
    int found = -1;
    for (int i = 0; i < count; ++i) {
        if (!plausible(reasons[i]) || allowed(reasons[i], false) != flag) continue;
        if (found >= 0) return -1;
        found = i;
    }
    return found;
}

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace mission_save
