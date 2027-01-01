#pragma once

#include <cstdint>

// No Bret pickup cooldown (Progress tab, "Money and perks"), off by default. After Bret pays for a large
// animal, the game's script starts a 10-minute named cooldown that blocks the next pick-up. While the
// switch is on, the trainer removes that cooldown with the Native the same script uses (a4da4d5b
// f_002d68). The option also makes Bret pay right after the photo and removes the carcass: see
// bret_payment.hpp. This file never touches the script's pending pick-up state, which protects the payment.
//
// Spec: re-kit/reports/bret-large-animal-pickup.md, option B.
namespace bret_pickup {

inline constexpr std::uint32_t kCooldownKey = 0x92D905B6u;
// (key, i32* expiry) -> bool: whether the cooldown exists. The expiry is written only when it does.
inline constexpr std::uint64_t kQueryCooldown = 0xF26BBB12D65832CFull;
// (key, i32 expiry): an expiry in the past removes the cooldown.
inline constexpr std::uint64_t kSetCooldownExpiry = 0x558F3B7015323155ull;

enum class Query { Faulted, Inactive, Active };
enum class Outcome { NoCooldown, Cleared, NotCleared, Faulted };

// One check: asks for the cooldown, clears it when there is one and asks again.
// query() -> Query, clear() -> bool (false after a fault).
template<typename QueryFn, typename ClearFn>
[[nodiscard]] Outcome check(QueryFn query, ClearFn clear) {
    const Query before = query();
    if (before == Query::Faulted) return Outcome::Faulted;
    if (before == Query::Inactive) return Outcome::NoCooldown;
    if (!clear()) return Outcome::Faulted;
    switch (query()) {
    case Query::Inactive: return Outcome::Cleared;
    case Query::Active: return Outcome::NotCleared;
    default: return Outcome::Faulted;
    }
}

// Every cleared cooldown is logged; a clear that does not work is tried every second but logged once.
[[nodiscard]] constexpr bool should_log(Outcome outcome, Outcome previous) noexcept {
    return outcome == Outcome::Cleared || (outcome != Outcome::NoCooldown && outcome != previous);
}

// False for the rest of the session once a Native faulted.
[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace bret_pickup
