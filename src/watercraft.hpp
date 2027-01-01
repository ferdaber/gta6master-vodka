#pragma once

#include "builtin_cheats.hpp"
#include "scooter_delivery.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

// Does the work behind Boats in Scooter Bros: registers the boat the player is in as a personal vehicle
// through the game's own garage manager, unregisters it on Sell, and brings an ordered boat to water at
// the spot the vehicle cheats' placement picks. The app itself is patched by scooter_boats.hpp.
//
// Background: re-kit/reports/watercraft-register-request.md. The manager is 0e8e47d1:T1233 and its
// records are part of the game's save.
namespace watercraft {

inline constexpr std::uint32_t kProgramHash = 0x0E8E47D1u;      // gamemodes.story000
inline constexpr std::uint32_t kMainProgramHash = 0x5B5EEFFEu;  // main story script (context root)
inline constexpr std::uint64_t kManagerTypeHash = 0x2C8CD7BD1508EAF5ull;  // 0e8e47d1:T1233

// Manager methods (code offsets in 0e8e47d1). The first argument is always the manager.
inline constexpr std::uint32_t kRegister = 0x3B079Cu;       // 14 cells, no result
inline constexpr std::uint32_t kPlace = 0x3AAE6Bu;          // (character, id, position, heading, options)
inline constexpr std::uint32_t kUnregister = 0x3AE79Eu;     // (id, mode) -> bool
inline constexpr std::uint32_t kOwnership = 0x059192u;      // (id) -> Ownership
inline constexpr std::uint32_t kRecordEntity = 0x057838u;   // (id) -> entity handle
inline constexpr std::uint32_t kStorageSpaces = 0x053004u;  // () -> i32
inline constexpr std::uint32_t kStorageUsed = 0x0530E7u;    // () -> i32

inline constexpr std::uint32_t kRegisterReason = 0x8DDD3E99u;  // as Pay 'n' Spray passes it
inline constexpr std::int32_t kUnregisterMode = 2;             // as most of the game's callers pass it

inline constexpr std::uint32_t kDecoratorId = 0x45EEBD7Du;       // int: personal vehicle id
inline constexpr std::uint32_t kDecoratorOwnable = 0xEFBEAB71u;  // bool: false = Pay 'n' Spray refuses the vehicle
inline constexpr std::uint32_t kDecoratorBlocked = 0x50B8B193u;  // bool: Pay 'n' Spray refuses the vehicle

// The game also keeps a record for a vehicle that was only driven: that one is Tracked, and is lost on a reload.
enum class Ownership : std::int32_t { NotLoaded = 0, Tracked = 1, Owned = 2 };

using Cells = std::array<std::uint64_t, 14>;

[[nodiscard]] constexpr Cells register_cells(std::uint64_t manager, std::uint64_t vehicle_low,
                                             std::uint64_t vehicle_high) noexcept {
    // Cell 5 must stay 0: otherwise the worker removes the character's current personal vehicle.
    return {manager, vehicle_low, vehicle_high, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, kRegisterReason};
}

inline constexpr std::uint32_t kPlaceCells = 8;
[[nodiscard]] inline Cells place_cells(std::uint64_t manager, std::uint32_t id,
                                       const builtin_cheats::SpawnSpot& spot) noexcept {
    Cells cells{};
    cells[0] = manager;
    cells[1] = 0;  // the current character
    cells[2] = id;
    const float position[4]{spot.x, spot.y, spot.z, 0.0f};
    std::memcpy(&cells[3], position, sizeof(position));
    cells[5] = std::bit_cast<std::uint32_t>(spot.heading);
    std::uint8_t options[16]{};
    // As Scooter Bros sets them (0e8e47d1:f_22c39e, f_0396f4). 5 removes a wreck that is still in the world.
    for (const auto option : {1, 3, 5, 9, 12}) options[option] = 1;
    std::memcpy(&cells[6], options, sizeof(options));
    return cells;
}

// Counts distinct objects: the heap scan can return one object twice.
struct DistinctObjects {
    std::array<std::uintptr_t, 8> seen{};
    std::size_t count{};
    constexpr void add(std::uintptr_t object) noexcept {
        for (std::size_t i = 0; i < count; ++i)
            if (seen[i] == object) return;
        if (count < seen.size()) seen[count++] = object;
    }
};

struct RegisterCheck {
    bool in_vehicle{};
    bool boat{};
    bool already_owned{};
    bool blocked{};
    std::int32_t spaces{};
    std::int32_t used{};
};
enum class RegisterAnswer { Go, NotInBoat, AlreadyOwned, Blocked, NoSpace };
[[nodiscard]] constexpr RegisterAnswer check_register(const RegisterCheck& c) noexcept {
    if (!c.in_vehicle || !c.boat) return RegisterAnswer::NotInBoat;
    if (c.already_owned) return RegisterAnswer::AlreadyOwned;
    if (c.blocked) return RegisterAnswer::Blocked;
    if (c.used >= c.spaces) return RegisterAnswer::NoSpace;
    return RegisterAnswer::Go;
}

// The screen is black while the game's spawn is held, so the wait for the boat is short. It must end
// before kSpawnHeldLimitMs.
inline constexpr std::uint64_t kArriveTimeoutMs = 10000;
inline constexpr float kArrivedRadius = 30.0f;
inline constexpr float kArrivedHeight = 8.0f;  // more means it is under water or in the air

inline constexpr float kBesideDistance = 12.0f;
[[nodiscard]] inline builtin_cheats::SpawnSpot beside_spot(const builtin_cheats::SpawnSpot& spot) noexcept {
    const float radians = spot.heading * 3.14159265f / 180.0f;
    return {spot.x + kBesideDistance * std::cos(radians), spot.y + kBesideDistance * std::sin(radians),
            spot.z + 1.0f, spot.heading};
}

struct Arrival {
    bool exists{};
    float distance{};
    float height{};  // above the spot
};
enum class ArrivalAnswer { Wait, Seat, TimedOut };
[[nodiscard]] constexpr ArrivalAnswer check_arrival(const Arrival& a, std::uint64_t waited_ms) noexcept {
    if (a.exists && a.distance <= kArrivedRadius && a.height <= kArrivedHeight && a.height >= -kArrivedHeight)
        return ArrivalAnswer::Seat;
    return waited_ms >= kArriveTimeoutMs ? ArrivalAnswer::TimedOut : ArrivalAnswer::Wait;
}

[[nodiscard]] constexpr bool unregister_confirmed(bool was_loaded, Ownership now, std::int32_t used_before,
                                                  std::int32_t used_now) noexcept {
    return now != Ownership::Owned && (was_loaded || used_now < used_before);
}

// Scooter Bros only delivers to land. An order for a boat is left to finish, and the boat is then
// requested again onto water. Object offsets in the delivery service 0e8e47d1:T885.
inline constexpr std::uintptr_t kOrderedId = 8 + 244;     // u32
inline constexpr std::uintptr_t kOrderedModel = 8 + 288;  // u64
inline constexpr std::uint32_t kRepairOrderFlag = 1u << 10;  // repaired where it is, not delivered

struct AppOrder {
    bool active{};
    std::uint32_t flags{};
    std::uint32_t id{};
    std::uint64_t model{};
    bool delivered{};  // known once the order has ended
};
// Returns true once, when a delivery order ends; `order` then still holds its vehicle.
[[nodiscard]] constexpr bool order_ended(AppOrder& order, const AppOrder& now) noexcept {
    if (now.active) {
        order = now;
        return false;
    }
    const bool ended = order.active && order.id && !(order.flags & kRepairOrderFlag);
    order.active = false;
    order.delivered = now.delivered;
    return ended;
}

[[nodiscard]] bool available() noexcept;

// Game script thread only.
void tick();
void shutdown();

}  // namespace watercraft
