#pragma once

#include "bret_script.hpp"
#include "script_patch.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

// Bret pickups as Lucia (Progress tab, "Money and perks"), off by default. Bret's pick-ups of large
// animals are off while Lucia is played: the script a4da4d5b compares the player's model with Lucia's
// when it starts and after every character switch, and sets a flag that stops everything else. While the
// switch is on, both comparisons look for a model that does not exist, so the flag stays clear.
//
// The script keeps the flag until the next character switch, so after a patch or a restore the trainer
// runs the script's own switch handler once. Its flags are never written from here.
//
// Background: re-kit/reports/sell-animals-as-lucia.md (A) and bret-large-animal-pickup.md.
namespace bret_lucia {

using bret_script::kProgramHash;
using bret_script::Main;

inline constexpr std::uint32_t kCodeSize = 0x7D86u;  // a4da4d5b in build 1.0.2.1

using Site = script_patch::Site<24, 1>;

// The same check twice: one byte of the encoded operand of "push.i32 joaat(player_lucia)".
inline constexpr std::array<Site, 2> kSites{{
    // f_00504a, the handler of a character switch.
    {"check on a character switch", 0x5065u, 24, 0x506Fu, 1,
     {0x1F, 0xCD, 0xD5, 0x02, 0x8B, 0x22, 0x0B, 0xB5, 0xF6, 0xC2, 0x3E, 0x71,
      0x1F, 0xA6, 0xE5, 0xD3, 0x20, 0xA6, 0xFD, 0x7A, 0x08, 0xB2, 0xC9, 0x69},
     {0x3E}, {0xD3}},
    // f_005d1a, the script's start.
    {"check at the start", 0x65F8u, 24, 0x6602u, 1,
     {0x1F, 0xCD, 0xD5, 0x02, 0x8B, 0x22, 0x0B, 0xB5, 0xF6, 0xC2, 0x3E, 0x71,
      0x1F, 0xA6, 0xE5, 0xD3, 0x20, 0xA6, 0xCC, 0x7A, 0x08, 0xB2, 0xC9, 0x69},
     {0x3E}, {0xD3}},
}};

using Patches = script_patch::Set<kSites, kProgramHash, kCodeSize>;
static_assert(Patches::well_formed());

// ---- The refresh ------------------------------------------------------------------------------

// f_00504a(T34): sets or clears the Lucia flag from the player's model, then rebuilds the blip and the
// prompt of every tracked animal. The script does that rebuild at other times too (after a payment and
// when the cooldown ends), so it does not need the switch event.
inline constexpr std::uint32_t kSwitchHandler = 0x504Au;

inline constexpr std::uint32_t kLuciaModel = 0xD058819Fu;  // joaat(player_lucia)
inline constexpr std::int32_t kMaxAnimals = 5;
inline constexpr std::uint32_t kLuciaFlag = 0x4;
enum class Step : std::uint8_t {
    None,     // the flag is already what the code in place makes of it
    Camera,   // wait: with the flag set, the script would skip putting its camera away
    Pending,  // wait: the rebuild may drop the animal Bret has not paid for yet
    Full,     // wait: with the most animals tracked, the rebuild drops one of them
    Call,
};

// What a refresh has to do after the code became `patched` or original.
[[nodiscard]] constexpr Step refresh_step(const Main& m, bool patched) noexcept {
    // Patched code never sets the flag. Original code sets it only for Lucia, which its handler decides.
    if (((m.flags & kLuciaFlag) != 0) != patched) return Step::None;
    if (bret_script::camera_open(m) || m.request != 0 || !bret_script::machine_idle(m.machine_state))
        return Step::Camera;
    if ((m.flags & bret_script::kPendingFlag) != 0) return Step::Pending;
    // Not when switching on: the count rarely drops by itself, and no prompt works until the refresh.
    return !patched && m.animals >= kMaxAnimals ? Step::Full : Step::Call;
}

// Heap scans that find no main object before a refresh is given up: an object made later starts with
// the code in place.
inline constexpr std::uint32_t kMaxMisses = 3;

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace bret_lucia
