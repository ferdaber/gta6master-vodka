#include "favorites.hpp"

#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

using List = std::vector<int>;

int main() {
    // move: down, up, to the ends, clamping and no-ops.
    {
        List l{1, 2, 3, 4, 5};
        CHECK(favorites::move(l, 1, 3));
        CHECK((l == List{1, 3, 4, 2, 5}));
        CHECK(favorites::move(l, 3, 0));
        CHECK((l == List{2, 1, 3, 4, 5}));
        CHECK(favorites::move(l, 0, 4));
        CHECK((l == List{1, 3, 4, 5, 2}));
        CHECK(favorites::move(l, 4, 0));
        CHECK((l == List{2, 1, 3, 4, 5}));
        CHECK(favorites::move(l, 2, 99)); // clamped to the last position
        CHECK((l == List{2, 1, 4, 5, 3}));
        CHECK(!favorites::move(l, 2, 2));
        CHECK(!favorites::move(l, 4, 99)); // already last
        CHECK(!favorites::move(l, 5, 0));  // outside the list
        CHECK((l == List{2, 1, 4, 5, 3}));
        // Up and down by one, as the arrow buttons do.
        CHECK(favorites::move(l, 1, 0));
        CHECK((l == List{1, 2, 4, 5, 3}));
        CHECK(favorites::move(l, 3, 4));
        CHECK((l == List{1, 2, 4, 3, 5}));
        List empty;
        CHECK(!favorites::move(empty, 0, 0));
        List one{7};
        CHECK(!favorites::move(one, 0, 3));
    }

    // prune: a removed favorite forgets that it stays off at startup.
    {
        List stay_off{3, 5, 9};
        CHECK(favorites::prune(stay_off, List{1, 3, 5}));
        CHECK((stay_off == List{3, 5}));
        CHECK(!favorites::prune(stay_off, List{5, 3}));
        CHECK(favorites::prune(stay_off, List{}));
        CHECK(stay_off.empty());
    }

    // autostart_candidates: list order, minus the ones that stay off.
    {
        CHECK((favorites::autostart_candidates(List{4, 1, 3, 2}, List{3}) == List{4, 1, 2}));
        CHECK((favorites::autostart_candidates(List{4, 1}, List{}) == List{4, 1}));
        CHECK(favorites::autostart_candidates(List{4, 1}, List{1, 4}).empty());
        // A favorite moved up starts earlier.
        List l{1, 2, 3};
        favorites::move(l, 2, 0);
        CHECK((favorites::autostart_candidates(l, List{2}) == List{3, 1}));
    }

    // split_ids skips empty parts.
    {
        const auto parts = favorites::split_ids("god_mode,,infinite_fuel,");
        CHECK(parts.size() == 2);
        CHECK(parts.size() == 2 && parts[0] == "god_mode" && parts[1] == "infinite_fuel");
        CHECK(favorites::split_ids("").empty());
        CHECK(favorites::split_ids(",").empty());
        CHECK(favorites::split_ids("one").size() == 1);
    }

    if (failures) std::printf("%d check(s) failed\n", failures);
    else std::printf("favorites: all checks passed\n");
    return failures ? 1 : 0;
}
