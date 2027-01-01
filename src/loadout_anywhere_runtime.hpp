#pragma once

// Runtime side of the Loadout switches (Player tab) and of Boats in Scooter Bros (Progress tab). The
// bytecode patches and their checks are pure logic in loadout_anywhere.hpp; this part runs them on the game script thread
// inside script_call::invoke_scope (story domain + VM lock) and keeps each switch's state. Each
// switch owns one patch set and never touches the other's sites; the desired states are linked
// (Outfits on brings Weapons on, Weapons off takes Outfits off: wanted_after in loadout_anywhere.hpp).
namespace loadout_anywhere {

enum class Toggle { Weapons, Outfits, ScooterBoats };  // ScooterBoats is not linked

[[nodiscard]] bool available() noexcept;
// The desired state. The patch itself is applied and verified by tick().
[[nodiscard]] bool enabled(Toggle toggle) noexcept;
bool set_enabled(Toggle toggle, bool value) noexcept;
// Game script thread. For each switch: applies or restores its patch set when the switch changes,
// re-checks it every few seconds while on (a reloaded gamemodes holds the original bytes again and
// is patched anew after the same checks), and turns the switch off on any mismatch.
void tick();
// Game script thread (game_features::shutdown's cleanup). Restores the original bytes of every set.
void shutdown() noexcept;

}  // namespace loadout_anywhere
