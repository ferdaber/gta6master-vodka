#include "money_limits.hpp"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
            return 1; \
        } \
    } while (false)

namespace {

using money_limits::Row;

// The money item's rows that matter here, as the game has them.
const std::vector<Row> kGame{
    {20000, 0xF8248DC6, 0}, {5000, 0x5A709045, 0}, {15000, 0x006854CF, 0}, {85000, 0x81CC2559, 0},
    {400000, 0x9E5F7B71, 0}, {1500000, 0x33AFF5CF, 0}, {100000, 0x3F3827B5, 0}, {-1, 0x8CB0EE3F, 0},
    {5000, 0x937A1270, 0}, {95000, 0x788D0627, 0}, {400000, 0xA4373F43, 0}, {500000, 0x8D339A67, 0},
    {1000000, 0x3AFC3978, 0}, {-1, 0xCE548CF5, 0},
};

bool same(const std::vector<Row>& a, const std::vector<Row>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Row)) == 0;
}

// A catalog laid out like the game's, with the money item between two others.
bool finds_rows() {
    constexpr std::size_t kItem = 0x68;
    auto rows = kGame;
    const std::uint32_t hashes[]{0x00000001, 0x10000000, money_limits::kMoneyItem, 0xF0000000};
    alignas(8) std::uint8_t items[std::size(hashes) * kItem]{};
    alignas(8) std::uint8_t catalog[0x68]{};
    const auto put = [](std::uint8_t* at, auto value) { std::memcpy(at, &value, sizeof(value)); };
    for (std::size_t i = 0; i < std::size(hashes); ++i) {
        put(items + i * kItem, hashes[i]);
        put(items + i * kItem + 0x10, hashes[i]);
    }
    auto* const money = items + 2 * kItem;
    put(money + 0x48, rows.data());
    put(money + 0x50, static_cast<std::uint16_t>(rows.size()));
    const auto at = reinterpret_cast<std::uintptr_t>(catalog);

    // Not loaded: no catalog, no items yet, or an empty list.
    if (!money_limits::find_rows(0).empty() || !money_limits::find_rows(at).empty()) return false;
    put(catalog + 0x58, static_cast<std::uint8_t*>(items));
    if (!money_limits::find_rows(at).empty()) return false;

    // Found wherever it is in the list: first, in the middle and last.
    const auto found = [&](std::size_t first, std::size_t count) {
        put(catalog + 0x58, items + first * kItem);
        put(catalog + 0x60, static_cast<std::uint16_t>(count));
        const auto result = money_limits::find_rows(at);
        return result.data() == rows.data() && result.size() == rows.size();
    };
    if (!found(0, 4) || !found(0, 3) || !found(1, 3) || !found(2, 2) || !found(2, 1)) return false;
    // Not in the list: every item before it, or every item after it.
    if (found(0, 2) || found(3, 1)) return false;

    // An item whose own hash differs, or without rows yet.
    put(money + 0x10, std::uint32_t{0});
    if (found(0, 4)) return false;
    put(money + 0x10, money_limits::kMoneyItem);
    put(money + 0x48, std::uintptr_t{0});
    return !found(0, 4) && money_limits::find_rows(at).empty();
}

int run() {
    CHECK(finds_rows());
    constexpr int kAll = static_cast<int>(std::size(money_limits::kRules));
    auto rows = kGame;

    // Switched off on an untouched game: nothing is written.
    auto result = money_limits::apply(rows, false);
    CHECK(result.changed == 0 && result.held == kAll && !result.pocket_raised && same(rows, kGame));

    result = money_limits::apply(rows, true);
    CHECK(result.changed == kAll && result.held == kAll && result.pocket_raised);
    CHECK(rows[0].limit == 999999999);
    for (int i = 1; i <= 6; ++i) CHECK(rows[i].limit == 250000000);
    // The savings, the tier they share with BuckMe and what has no limit stay as they are.
    for (std::size_t i = 7; i < rows.size(); ++i) CHECK(rows[i].limit == kGame[i].limit);

    // Again, as every second: nothing left to write.
    result = money_limits::apply(rows, true);
    CHECK(result.changed == 0 && result.held == kAll && result.pocket_raised);

    result = money_limits::apply(rows, false);
    CHECK(result.changed == kAll && result.held == kAll && !result.pocket_raised && same(rows, kGame));

    // A limit somebody else changed is neither raised nor put back. The pocket's own row decides what it can hold.
    rows[0].limit = 123456;
    result = money_limits::apply(rows, true);
    CHECK(result.held == kAll - 1 && !result.pocket_raised && rows[0].limit == 123456);
    result = money_limits::apply(rows, false);
    CHECK(result.held == kAll - 1 && rows[0].limit == 123456);

    rows = kGame;
    rows[1].limit = 123456;
    result = money_limits::apply(rows, true);
    CHECK(result.held == kAll - 1 && result.pocket_raised);

    result = money_limits::apply({}, true);
    CHECK(result.held == 0 && !result.pocket_raised);

    // Often until the limits hold, then once a second. Faults: often at first, then slowly, but never given up.
    using money_limits::next_pass_ms;
    CHECK(next_pass_ms(false, 0) == 50 && next_pass_ms(true, 0) == 1000);
    for (const bool raised : {false, true}) {
        CHECK(next_pass_ms(raised, 1) == 50);
        CHECK(next_pass_ms(raised, money_limits::kFaultsBeforeSlowPace - 1) == 50);
        CHECK(next_pass_ms(raised, money_limits::kFaultsBeforeSlowPace) == 1000);
        CHECK(next_pass_ms(raised, 100000) == 1000);
    }
    std::puts("money limits: ok");
    return 0;
}

} // namespace

int main() { return run(); }
