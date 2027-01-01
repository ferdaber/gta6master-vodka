#pragma once

#include "trainer_features.hpp"
#include <cmath>
#include <cstdint>
#include <optional>

// Where a teleport lands and how long it waits, without the game (tests: tests/teleport_landing.cpp).
namespace teleport_landing {
using trainer_features::Vector3;

// There is no known water Native in this build. Sea level is about 0, most streets
// are 1.2 m or higher, and the ground probe ignores water, so ground below this is the sea or river bed.
inline constexpr float dry_land = 0.5f;
// The street search goes lower, because a street can be at 0.1 m. That the sea is at 0 m is an assumption.
inline constexpr float sea_level = 0.0f;

struct LandingSpot {
    Vector3 position{};
    float distance{};
};

// Map waypoints on buildings would land the player on the roof. Walk outward from the target
// along 16 rays; on a ray that drops sharply (a building edge) and then levels out, the first point
// past the edge is the street. The nearest such point wins, the higher one on ties so a pier edge does
// not beat the street. Ordinary ground and hills have no sharp drop, so the target is kept.
// The waypoint's own height (`hint_z`, NaN when there is none; about a meter above the street at map
// icons) tells the street from a lower roof, porch or awning: a level part more than a meter above it is
// walked over, and a point near it wins over every other one. Ground below `sea_level` is never the
// street, however near the waypoint's height it is.
// `ground(x, y)` gives the highest surface there, or nothing where the collision is not loaded.
template<class Ground>
std::optional<LandingSpot> street_level_near(Vector3 center, float center_z, float hint_z, Ground&& ground) {
    constexpr int rays = 16;
    // Map icons sit in the middle of the building (at roof height), not at the door, so the
    // street next to the wall is the closest the player can land to the entrance. 2 m samples
    // land on the sidewalk by the wall instead of up to 4 m past it.
    constexpr int steps = 24;
    constexpr float step = 2.0f;       // meters between samples, up to 48 m out
    constexpr float edge_drop = 2.5f;  // drop over one step that counts as a building edge
    constexpr float level = 2.0f;      // rise over one step that still counts as level ground
    constexpr float min_drop = 2.5f;   // the street must be this far below the target
    constexpr float hint_above = 1.0f; // the street is at most this far above the waypoint
    constexpr float hint_below = 2.5f; // and at most this far below it
    const bool hinted = std::isfinite(hint_z) && center_z - hint_z >= min_drop;
    std::optional<LandingSpot> best;
    bool best_hinted = false;
    for (int ray = 0; ray < rays; ++ray) {
        const float angle = static_cast<float>(ray) * 6.28318531f / rays;
        // Once the ray has dropped, `previous` is the first point past the edge. The player lands
        // there when the next sample shows that it is level ground.
        Vector3 previous{center.x, center.y, center_z};
        float previous_radius = 0.0f;
        bool dropped = false;
        for (int i = 1; i <= steps; ++i) {
            const float radius = static_cast<float>(i) * step;
            const float x = center.x + std::cos(angle) * radius;
            const float y = center.y + std::sin(angle) * radius;
            const std::optional<float> z = ground(x, y);
            if (!z) break;
            if (previous.z - *z >= edge_drop) {
                dropped = true; // Keep walking down stepped roofs and ledges.
            } else if (dropped) {
                // Steps and ramps down are fine; rising ground or a point too high to be the street
                // ends the ray.
                if (*z - previous.z > level || center_z - previous.z < min_drop) break;
                const bool near_hint = hinted && previous.z <= hint_z + hint_above &&
                    previous.z >= hint_z - hint_below;
                if (previous.z < sea_level) break;
                const bool better = !best || (near_hint && !best_hinted) ||
                    (near_hint == best_hinted && (previous_radius < best->distance ||
                        (previous_radius == best->distance && previous.z > best->position.z)));
                if (better) {
                    best = LandingSpot{previous, previous_radius};
                    best_hinted = near_hint;
                }
                // Above the waypoint it is a porch or a lower roof: walk on towards the street.
                if (!hinted || near_hint || previous.z < hint_z) break;
            }
            previous = {x, y, *z};
            previous_radius = radius;
        }
    }
    return best;
}

// Whether the ground probe's answer is the ground a known spot stands on. The probe finds the highest
// surface, so for a spot below a roof it never is.
inline bool ground_fits(std::optional<float> ground, float target_z) noexcept {
    return ground && *ground <= target_z + 0.5f && *ground >= target_z - 3.0f;
}

inline constexpr std::uint64_t scene_wait_limit = 5000;

// Why a teleport stops waiting for its scene, for the log; null while it should keep waiting.
inline const char* scene_outcome(bool active, bool loaded, std::uint64_t elapsed, bool falling) noexcept {
    if (!active) return "ended by the game";
    if (loaded) return "ready";
    if (elapsed >= scene_wait_limit) return "not ready, no longer waiting for it";
    return falling ? "cut short, the character is falling" : nullptr;
}

} // namespace teleport_landing
