#include "watercraft.hpp"

#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace watercraft;

    // Register: Pay 'n' Spray's cells, and cell 5 is 0 so the current personal vehicle is kept.
    constexpr auto reg = register_cells(0x1000, 0xAA, 0xBB);
    static_assert(reg == Cells{0x1000, 0xAA, 0xBB, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 0x8DDD3E99u});
    static_assert(reg[5] == 0);

    // Place: position and heading as raw floats, Scooter Bros' option bytes 1, 3, 5, 9 and 12.
    const auto place = place_cells(0x1000, 0xF0000001u, {1.0f, -2.0f, 3.0f, 90.0f});
    CHECK(place[0] == 0x1000 && place[1] == 0 && place[2] == 0xF0000001ull);
    CHECK(place[3] == 0xC00000003F800000ull && place[4] == 0x40400000ull && place[5] == 0x42B40000ull);
    CHECK(place[6] == 0x0000010001000100ull && place[7] == 0x0000000100000100ull);

    DistinctObjects objects;
    objects.add(0x1000);
    objects.add(0x1000);
    CHECK(objects.count == 1);
    objects.add(0x2000);
    objects.add(0x1000);
    CHECK(objects.count == 2);

    RegisterCheck ok{true, true, false, false, 4, 3};
    CHECK(check_register(ok) == RegisterAnswer::Go);
    { auto c = ok; c.in_vehicle = false; CHECK(check_register(c) == RegisterAnswer::NotInBoat); }
    { auto c = ok; c.boat = false; CHECK(check_register(c) == RegisterAnswer::NotInBoat); }
    { auto c = ok; c.already_owned = true; c.used = 4; CHECK(check_register(c) == RegisterAnswer::AlreadyOwned); }
    { auto c = ok; c.blocked = true; CHECK(check_register(c) == RegisterAnswer::Blocked); }
    { auto c = ok; c.used = 4; CHECK(check_register(c) == RegisterAnswer::NoSpace); }
    { auto c = ok; c.spaces = 0; c.used = 0; CHECK(check_register(c) == RegisterAnswer::NoSpace); }

    const auto beside = beside_spot({100.0f, 200.0f, 0.3f, 90.0f});  // heading 90 faces -x, so right is +y
    CHECK(std::abs(beside.x - 100.0f) < 0.01f && std::abs(beside.y - 212.0f) < 0.01f);

    CHECK(check_arrival({}, 0) == ArrivalAnswer::Wait);
    CHECK(check_arrival({}, kArriveTimeoutMs) == ArrivalAnswer::TimedOut);
    CHECK(check_arrival({true, 2.0f, -1.5f}, 0) == ArrivalAnswer::Seat);
    CHECK(check_arrival({true, 500.0f}, 0) == ArrivalAnswer::Wait);
    CHECK(check_arrival({true, 2.0f, -20.0f}, kArriveTimeoutMs) == ArrivalAnswer::TimedOut);
    static_assert(kArriveTimeoutMs < builtin_cheats::kSpawnHeldLimitMs);

    CHECK(unregister_confirmed(true, Ownership::NotLoaded, 9, 9));
    CHECK(unregister_confirmed(true, Ownership::Tracked, 9, 8));
    CHECK(!unregister_confirmed(true, Ownership::Owned, 9, 8));
    CHECK(unregister_confirmed(false, Ownership::NotLoaded, 9, 8));
    CHECK(!unregister_confirmed(false, Ownership::NotLoaded, 9, 9));

    AppOrder order;
    CHECK(!order_ended(order, {}));
    CHECK(!order_ended(order, {true, 3, 7, 9}));
    CHECK(order_ended(order, {}) && order.id == 7 && order.model == 9 && !order.delivered);
    CHECK(!order_ended(order, {true, 3, 7, 9}));
    CHECK(order_ended(order, {false, 0, 0, 0, true}) && order.id == 7 && order.delivered);
    CHECK(!order_ended(order, {}));
    CHECK(!order_ended(order, {true, 3 | kRepairOrderFlag, 7, 9}));
    CHECK(!order_ended(order, {}));
    return 0;
}
