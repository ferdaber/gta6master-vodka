#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

// The game's limits for money, as its item catalog holds them: the money item has one row per slot money can lie
// in, and the pocket and every BuckMe tier are such slots. No game dependency (tests/money_limits.cpp).
namespace money_limits {

inline constexpr std::uint32_t kMoneyItem = 0x7C407083u;  // joaat("currency_cash")

struct Row {
    std::int64_t limit;  // -1: none
    std::uint32_t slot, unused;
};
static_assert(sizeof(Row) == 16);

struct Rule {
    std::uint32_t slot;
    std::int64_t game, raised;
};
// The limits of the tiers an account has add up. Four raised ones hold the most the trainer pays in (999,999,999) and,
// with a full pocket, stay below 2^31, for scripts that count in 32 bits. All six together would not.
inline constexpr std::int64_t kPocketRaised = 999999999, kTierRaised = 250000000;
inline constexpr std::uint32_t kPocketSlot = 0xF8248DC6;
inline constexpr Rule kRules[]{
    {kPocketSlot, 20000, kPocketRaised},
    {0x5A709045, 5000, kTierRaised},
    {0x006854CF, 15000, kTierRaised},
    {0x81CC2559, 85000, kTierRaised},
    {0x3F3827B5, 100000, kTierRaised},
    {0x9E5F7B71, 400000, kTierRaised},
    {0x33AFF5CF, 1500000, kTierRaised},
    // Not 0x937A1270 (5,000): BuckMe shares it with the family savings, whose $2,000,000 are a goal of the story.
};

// The money item's rows in the catalog at `catalog`, empty while it isn't loaded. Reads (and returns) game memory
// directly, so call it, and use the rows, under fault_guard: the game may be loading the catalog.
[[nodiscard]] inline std::span<Row> find_rows(std::uintptr_t catalog) noexcept {
    // Sorted by hash: u32 hash, then at +8 the item itself (+8 hash, +0x40 rows, +0x48 u16 row count).
    constexpr std::size_t kItemSize = 0x68;
    const auto pointer = [](std::uintptr_t at) { return *reinterpret_cast<const std::uintptr_t*>(at); };
    const auto number = [](std::uintptr_t at) { return *reinterpret_cast<const std::uint16_t*>(at); };
    const auto hash = [](std::uintptr_t at) { return *reinterpret_cast<const std::uint32_t*>(at); };
    if (!catalog) return {};
    const auto items = pointer(catalog + 0x58);
    const std::size_t count = number(catalog + 0x60);
    if (!items) return {};
    std::size_t low = 0, high = count;
    while (low < high) {
        const auto middle = (low + high) / 2;
        if (hash(items + middle * kItemSize) < kMoneyItem) low = middle + 1;
        else high = middle;
    }
    if (low == count || hash(items + low * kItemSize) != kMoneyItem) return {};
    const auto item = items + low * kItemSize + 8;
    const auto rows = pointer(item + 0x40);
    if (hash(item + 8) != kMoneyItem || !rows) return {};
    return {reinterpret_cast<Row*>(rows), number(item + 0x48)};
}

struct Result {
    int changed{};  // rows written now
    int held{};     // rows that have the wanted limit, those included
    bool pocket_raised{};
};
// Writes the raised limits, or the game's own. A row with any other value is somebody else's and stays as it is.
inline Result apply(std::span<Row> rows, bool raise) noexcept {
    Result result;
    for (auto& row : rows)
        for (const auto& rule : kRules) {
            if (row.slot != rule.slot) continue;
            const auto wanted = raise ? rule.raised : rule.game;
            if (row.limit == (raise ? rule.game : rule.raised)) {
                row.limit = wanted;
                ++result.changed;
            }
            if (row.limit == wanted) ++result.held;
            if (row.slot == kPocketSlot) result.pocket_raised = row.limit == rule.raised;
        }
    return result;
}

// Faults in a row after which a half-loaded catalog is no longer the likely cause.
inline constexpr int kFaultsBeforeSlowPace = 20;
// How long to wait before the next pass. `raised`: the limits hold. Otherwise often, because the save's money is loaded
// right after the catalog.
constexpr std::uint64_t next_pass_ms(bool raised, int faults) noexcept {
    if (faults) return faults < kFaultsBeforeSlowPace ? 50 : 1000;
    return raised ? 1000 : 50;
}

}  // namespace money_limits
