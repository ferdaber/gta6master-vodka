#pragma once

#include <cstdint>

// Scooter Bros Premium with unlimited daily credits (Progress tab). Scooter Bros is the phone app
// that delivers, repairs and recovers owned vehicles. Premium (a one-time in-app purchase) gives 3
// free service credits a day, 5 with GTA+; a request for a vehicle with heat or an impounded one
// uses up all of the day's credits.
//
// While the switch is on, the trainer turns Premium on once with the game's own setter (no money is
// charged) and then keeps "credits used today" at 0, so the app always shows full credits. Turning
// the switch off only stops the refill: Premium stays bought, as after a real purchase.
//
// Spec: re-kit/reports/scooter-bros-premium-credits.md. Service object 0e8e47d1:T885 in
// d2601e252151e04b_0e8e47d1 (gamemodes.story000); the app UI (17ca1d94) reaches it only through the
// shared interface 08d17348:T3051. It is found on the GC heap by its type hash.
namespace scooter_bros {

inline constexpr std::uint32_t kProgramHash = 0x0E8E47D1u;          // gamemodes.story000
inline constexpr std::uint32_t kMainProgramHash = 0x5B5EEFFEu;      // main story script (context root)
inline constexpr std::uint64_t kServiceTypeHash = 0x2051F5E3C2E1B958ull;  // 0e8e47d1:T885
// T885 v9: f_03a837(service, bool on) sets the Premium stamp (+256) to the game clock's now, or 0,
// and copies it into the save struct (+32 -> +0).
inline constexpr std::uint32_t kSetPremiumFunction = 0x03A837u;

// Raw offsets from the object start (VM field +N is at object + 8 + N).
inline constexpr std::uintptr_t kServiceSave = 8 + 32;        // ref: the save struct
inline constexpr std::uintptr_t kServicePremium = 8 + 256;    // i32: Premium bought at (0 = not bought)
inline constexpr std::uintptr_t kServiceLastUse = 8 + 260;    // i32: game time of the last credit use
inline constexpr std::uintptr_t kServiceUsed = 8 + 264;       // i32: credits used today
inline constexpr std::uintptr_t kSavePremium = 8 + 0;         // mirrors kServicePremium
inline constexpr std::uintptr_t kSaveUsed = 8 + 8;            // mirrors kServiceUsed

// The game allows 3 or 5 credits a day, and a heat or impound request sets "used" to that maximum.
inline constexpr std::int32_t kMaxUsed = 16;

// One read of the service. Plain values, so the decision can be tested without the game.
struct Snapshot {
    std::int32_t premium{};
    std::int32_t used{};
    bool has_save{};
    std::int32_t save_premium{};
    std::int32_t save_used{};
};

enum class Action {
    Nothing,      // Premium is on and every credit is unused
    BuyPremium,   // call the game's setter once
    Refill,       // write 0 to the credits used
    Implausible,  // the values do not look like the service: touch nothing
};

[[nodiscard]] constexpr bool plausible(const Snapshot& s) noexcept {
    if (s.used < 0 || s.used > kMaxUsed) return false;
    // The save struct mirrors the Premium stamp (v9 writes both). A save struct that disagrees is
    // not the one we think it is, so it is never written.
    if (s.has_save && (s.save_premium != s.premium || s.save_used < 0 || s.save_used > kMaxUsed)) return false;
    return true;
}

[[nodiscard]] constexpr Action decide(const Snapshot& s) noexcept {
    if (!plausible(s)) return Action::Implausible;
    if (s.premium == 0) return Action::BuyPremium;
    if (s.used != 0 || (s.has_save && s.save_used != 0)) return Action::Refill;
    return Action::Nothing;
}

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace scooter_bros
