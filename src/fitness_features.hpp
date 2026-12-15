#pragma once

#include <cstddef>
#include <cstdint>

namespace fitness_features {

enum class Skill {
    Strength = 0,
    Cardio = 1,
    Focus = 2,
};

enum class Toggle {
    DisableStrengthDecay = 0,
    DisableCardioDecay = 1,
    DisableHunger = 2,
    DisableTiredness = 3,
    DisableStrengthCooldown = 4,
    DisableCardioCooldown = 5,
    Count = 6,
};

constexpr int kMultipliers[]{1, 2, 4, 8, 16};
constexpr std::size_t kMultiplierCount = sizeof(kMultipliers) / sizeof(kMultipliers[0]);

struct CharacterSnapshot {
    bool found{};
    int strength_level{};
    int strength_max{3};
    int strength_pips{};
    int cardio_level{};
    int cardio_pips{};
    int focus_level{};
};

struct TimerEntry {
    std::int32_t timestamp{};
    std::int32_t id{};
};

struct TimerMaintenance {
    bool strip_cardio_decay{};
    bool strip_strength_decay{};
    bool strip_strength_cooldown{};
    bool strip_cardio_cooldown{};
    bool refresh_meal{};
    bool refresh_sleep{};
    std::int32_t now_ts{};
};

struct TimerEditResult {
    std::size_t new_count{};
    bool changed{};
};

// Pure helpers (unit-tested offline).
[[nodiscard]] inline bool valid_multiplier(int value) noexcept {
    for (int allowed : kMultipliers)
        if (value == allowed) return true;
    return false;
}

[[nodiscard]] inline int sanitize_multiplier(int value) noexcept {
    return valid_multiplier(value) ? value : 1;
}

[[nodiscard]] inline int multiplier_index(int value) noexcept {
    for (std::size_t i = 0; i < kMultiplierCount; ++i)
        if (kMultipliers[i] == value) return static_cast<int>(i);
    return 0;
}

[[nodiscard]] inline std::int32_t scale_tuning_requirement(std::int32_t requirement, int multiplier) noexcept {
    if (requirement <= 0 || multiplier <= 1) return requirement;
    const std::int32_t scaled = requirement / multiplier;
    return scaled > 0 ? scaled : 1;
}

[[nodiscard]] inline TimerEditResult apply_timer_maintenance(TimerEntry* entries, std::size_t count,
                                                             const TimerMaintenance& maintenance) noexcept {
    if (!entries || count == 0) return {0, false};
    std::size_t write = 0;
    bool changed = false;
    for (std::size_t read = 0; read < count; ++read) {
        TimerEntry entry = entries[read];
        const bool drop =
            (maintenance.strip_cardio_decay && entry.id == 0) ||
            (maintenance.strip_strength_decay && entry.id == 1) ||
            (maintenance.strip_strength_cooldown && entry.id == 3) ||
            (maintenance.strip_cardio_cooldown && entry.id == 4);
        if (drop) {
            changed = true;
            continue;
        }
        if (maintenance.refresh_meal && entry.id == 8 && entry.timestamp != maintenance.now_ts) {
            entry.timestamp = maintenance.now_ts;
            changed = true;
        } else if (maintenance.refresh_sleep && entry.id == 9 && entry.timestamp != maintenance.now_ts) {
            entry.timestamp = maintenance.now_ts;
            changed = true;
        }
        if (write != read || changed) entries[write] = entry;
        ++write;
    }
    for (std::size_t i = write; i < count; ++i) {
        entries[i] = {};
    }
    return {write, changed};
}

[[nodiscard]] inline bool read_vtable_method_offset(const void* vtable, std::uint16_t slot_count,
                                                    std::uint16_t slot, std::uint32_t& code_offset) noexcept {
    if (!vtable || slot >= slot_count) return false;
    struct VtableEntry {
        std::uint32_t offset;
        std::uint32_t flags;
    };
    const auto* entries = static_cast<const VtableEntry*>(vtable);
    const auto entry = entries[slot];
    if (entry.flags == 0xFFu || entry.offset == 0) return false;
    code_offset = entry.offset;
    return true;
}

// Runtime lifecycle.
void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept;

// Gain multiplier hook (menu thread owns hook install via apply_hook_request; shutdown tears it down).
[[nodiscard]] bool multiplier_available() noexcept;
[[nodiscard]] int multiplier(Skill skill) noexcept;
bool set_multiplier(Skill skill, int value) noexcept;
bool apply_hook_request() noexcept;
bool disable_hook() noexcept;
[[nodiscard]] bool idle() noexcept;
bool remove_hook() noexcept;

// Decay, needs and cooldown toggles (applied to both Lucia and Jason on the game script thread).
[[nodiscard]] bool toggles_available() noexcept;
[[nodiscard]] bool toggle_enabled(Toggle toggle) noexcept;
bool set_toggle(Toggle toggle, bool value) noexcept;

// Live readout and +1 level actions (character: 0 = Lucia, 1 = Jason).
[[nodiscard]] CharacterSnapshot character_snapshot(int character) noexcept;
[[nodiscard]] bool level_up_available() noexcept;
bool increase_level(int character, Skill skill);

void tick();
void shutdown();

} // namespace fitness_features
