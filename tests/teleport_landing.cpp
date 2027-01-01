#include "teleport_landing.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
using namespace teleport_landing;
constexpr float no_hint = std::numeric_limits<float>::quiet_NaN();

// Ground that depends only on the distance from the marker at (100, 200).
template<class Profile> auto around_marker(Profile profile) {
    return [profile](float x, float y) -> std::optional<float> {
        return profile(std::hypot(x - 100.0f, y - 200.0f));
    };
}
template<class Ground> std::optional<LandingSpot> search(float roof, float hint, Ground ground) {
    return street_level_near({100.0f, 200.0f, roof}, roof, hint, ground);
}
bool near_to(float a, float b) { return std::abs(a - b) < 0.05f; }
} // namespace

int main() {
    // 1. Flat ground, a hill and a low curb have no building edge: the marker is kept.
    CHECK(!search(5.0f, 5.0f, around_marker([](float) { return 5.0f; })));
    CHECK(!search(30.0f, 31.0f, around_marker([](float r) { return 30.0f - r * 0.5f; })));
    CHECK(!search(5.0f, no_hint, around_marker([](float r) { return r < 9.0f ? 5.0f : 3.0f; })));

    // 2. A plain building: the first point past the edge, with or without a marker height.
    const auto building = around_marker([](float r) { return r < 9.0f ? 20.0f : 5.0f; });
    for (const float hint : {6.0f, no_hint}) {
        const auto spot = search(20.0f, hint, building);
        CHECK(spot && near_to(spot->distance, 10.0f) && near_to(spot->position.z, 5.0f));
        CHECK(near_to(std::hypot(spot->position.x - 100.0f, spot->position.y - 200.0f), 10.0f));
    }

    // 3. A porch above the marker's height is walked over; without a height it is taken for the street.
    const auto porch = around_marker([](float r) { return r < 9.0f ? 20.0f : r < 15.0f ? 9.0f : 5.0f; });
    auto spot = search(20.0f, 6.0f, porch);
    CHECK(spot && near_to(spot->distance, 16.0f) && near_to(spot->position.z, 5.0f));
    spot = search(20.0f, no_hint, porch);
    CHECK(spot && near_to(spot->distance, 10.0f) && near_to(spot->position.z, 9.0f));

    // 4. A lower roof with no street behind it is still better than the top roof.
    spot = search(20.0f, 6.0f, around_marker([](float r) { return r < 9.0f ? 20.0f : 9.0f; }));
    CHECK(spot && near_to(spot->position.z, 9.0f));

    // 5. A farther point at the marker's height wins over a nearer one that is not.
    const auto two_sides = [](float x, float y) -> std::optional<float> {
        const float r = std::hypot(x - 100.0f, y - 200.0f);
        return x > 100.0f ? (r < 5.0f ? 20.0f : 1.0f) : (r < 19.0f ? 20.0f : 6.0f);
    };
    spot = search(20.0f, 6.0f, two_sides);
    CHECK(spot && near_to(spot->distance, 20.0f) && near_to(spot->position.z, 6.0f));
    spot = search(20.0f, no_hint, two_sides);
    CHECK(spot && near_to(spot->distance, 6.0f) && near_to(spot->position.z, 1.0f));

    // 6. At the same distance the higher point wins.
    spot = search(20.0f, no_hint, [](float x, float y) -> std::optional<float> {
        return std::hypot(x - 100.0f, y - 200.0f) < 9.0f ? 20.0f : y < 200.0f ? 8.0f : 3.0f;
    });
    CHECK(spot && near_to(spot->distance, 10.0f) && near_to(spot->position.z, 8.0f));

    // 7. A street at 0.1 m is found, also behind a porch (the Yasmani icon).
    for (const float hint : {1.37f, no_hint}) {
        spot = search(6.0f, hint, around_marker([](float r) { return r < 9.0f ? 6.0f : 0.1f; }));
        CHECK(spot && near_to(spot->distance, 10.0f) && near_to(spot->position.z, 0.1f));
    }
    spot = search(6.0f, 1.37f, around_marker([](float r) { return r < 9.0f ? 6.0f : r < 13.0f ? 3.3f : 0.1f; }));
    CHECK(spot && near_to(spot->distance, 14.0f) && near_to(spot->position.z, 0.1f));
    // A bed below sea level never is, even at the marker's height and nearer than the street.
    for (const float hint : {1.4f, no_hint})
        CHECK(!search(8.0f, hint, around_marker([](float r) { return r < 9.0f ? 8.0f : -0.5f; })));
    spot = search(8.0f, 1.4f, [](float x, float y) -> std::optional<float> {
        const float r = std::hypot(x - 100.0f, y - 200.0f);
        return x > 100.0f ? (r < 9.0f ? 8.0f : -0.5f) : (r < 13.0f ? 8.0f : 0.1f);
    });
    CHECK(spot && near_to(spot->distance, 14.0f) && near_to(spot->position.z, 0.1f));

    // 8. Nothing is found where the ground is not loaded or rises again right after the edge.
    CHECK(!search(20.0f, 6.0f, [](float, float) -> std::optional<float> { return std::nullopt; }));
    CHECK(!search(20.0f, 6.0f, around_marker([](float r) { return r < 9.0f ? 20.0f : r < 11.0f ? 5.0f : 12.0f; })));

    // 9. The ground probe counts for a known spot from 3 m below it to 0.5 m above, never for a roof.
    CHECK(ground_fits(9.0f, 10.0f) && ground_fits(10.5f, 10.0f) && ground_fits(7.0f, 10.0f));
    CHECK(!ground_fits(10.6f, 10.0f) && !ground_fits(6.9f, 10.0f) && !ground_fits(std::nullopt, 10.0f));

    // 10. The scene wait: until it is loaded, the game ends it, the limit, or the character falls.
    CHECK(!scene_outcome(true, false, 0, false) && !scene_outcome(true, false, scene_wait_limit - 1, false));
    CHECK(scene_outcome(true, true, 0, false) && scene_outcome(false, false, 0, false));
    CHECK(scene_outcome(true, false, scene_wait_limit, false) && scene_outcome(true, false, 0, true));

    std::puts("teleport_landing: all checks passed");
    return 0;
}
