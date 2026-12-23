#include "mission_save.hpp"

#include <cstdio>
#include <initializer_list>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace mission_save;
    static_assert(kGateReasons == 0x24);

    // 1. Switch off: the game's own answer, any reason blocks.
    CHECK(allowed(0, false));
    for (const std::uint32_t reasons : {2u, 4u, 8u, 6u, 12u, 14u}) CHECK(!allowed(reasons, false));

    // 2. Switch on: only the lock is lifted. Combat and the game mode still block, alone or with it.
    CHECK(allowed(0, true));
    CHECK(allowed(4, true));
    for (const std::uint32_t reasons : {2u, 8u, 6u, 12u, 14u}) CHECK(!allowed(reasons, true));

    // 3. A value with unknown bits is not the mask we know.
    CHECK(plausible(0) && plausible(14));
    CHECK(!plausible(1) && !plausible(16) && !plausible(0xFFFFFFFFu));

    // 4. One gate: taken whatever the flag says, unless it is implausible.
    const std::uint32_t locked[]{4}, odd[]{0x100};
    CHECK(pick_gate(locked, 1, false, false) == 0);
    CHECK(pick_gate(locked, 1, true, true) == 0);
    CHECK(pick_gate(odd, 1, false, false) == -1);
    CHECK(pick_gate(nullptr, 0, true, false) == -1);

    // 5. Several: the only one that agrees with the game's flag, and none when that is unclear.
    const std::uint32_t dead_and_live[]{0, 4}, same[]{4, 8}, with_odd[]{0x100, 4};
    CHECK(pick_gate(dead_and_live, 2, false, false) == 1);
    CHECK(pick_gate(dead_and_live, 2, true, false) == 0);
    CHECK(pick_gate(same, 2, false, false) == -1);
    CHECK(pick_gate(same, 2, true, false) == -1);
    CHECK(pick_gate(with_odd, 2, false, false) == 1);
    // The trainer changed the flag, so it proves nothing.
    CHECK(pick_gate(dead_and_live, 2, true, true) == -1);

    std::puts("mission_save: all checks passed");
    return 0;
}
