#pragma once

// Runtime side of the experimental Loadout switches (Weapons tab). The bytecode patches and their
// checks are pure logic in loadout_anywhere.hpp; this part runs them on the game script thread
// inside script_call::invoke_scope (story domain + VM lock) and keeps each switch's state. The two
// switches are independent: each owns one patch set and never touches the other's sites.
namespace loadout_anywhere {

enum class Toggle { Weapons, Outfits };  // "Loadout anywhere", "Loadout outfits"

[[nodiscard]] bool available() noexcept;
// The desired state. The patch itself is applied and verified by tick().
[[nodiscard]] bool enabled(Toggle toggle) noexcept;
bool set_enabled(Toggle toggle, bool value) noexcept;
// Game script thread. For each switch: applies or restores its patch set when the switch changes,
// re-checks it every few seconds while on (a reloaded gamemodes holds the original bytes again and
// is patched anew after the same checks), and turns the switch off on any mismatch.
void tick();
// Game script thread (game_features::shutdown's cleanup). Restores the original bytes of both sets.
void shutdown() noexcept;

}  // namespace loadout_anywhere
