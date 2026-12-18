#pragma once

// Runtime side of the experimental "Loadout anywhere" switch (Weapons tab). The bytecode patch and
// its checks are pure logic in loadout_anywhere.hpp; this part runs them on the game script thread
// inside script_call::invoke_scope (story domain + VM lock) and keeps the switch state.
namespace loadout_anywhere {

[[nodiscard]] bool available() noexcept;
// The desired state. The patch itself is applied and verified by tick().
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;
// Game script thread. Applies or restores the patch when the switch changes, re-checks it every
// few seconds while on (a reloaded gamemodes holds the original bytes again and is patched anew
// after the same checks), and turns the switch off on any mismatch.
void tick();
// Game script thread (game_features::shutdown's cleanup). Restores the original bytes.
void shutdown() noexcept;

}  // namespace loadout_anywhere
