#pragma once

#include <cstdint>

// Speeds above 1x. The game caps its own time scale at 1, so this patches the function that
// advances the game's frame timers and multiplies the scale it passes to the game timers.
// The game limits each scaled step to 1/15 s, so for those timers the limit is raised by the
// same factor. Camera and UI timers are left alone. MinHook cannot relocate this function (its third
// instruction is VEX encoded), so the entry is patched directly with all other threads
// suspended. The patch is installed the first time a factor above 1 is set and is removed
// on unload.
//
// The buoyancy solver for physics objects and parked boats splits the game step into at most
// 2 (or 4) substeps, sized for the game's 1/15 s limit. With the raised limit its substeps grew
// past that and floating boats gained energy until they flew off. The same patch therefore
// replaces its substep count so the limit grows with the factor and substeps keep their 1x size.
namespace game_speed_hook {

void prepare(std::uintptr_t image_base, std::uintptr_t text_start, std::uintptr_t text_end) noexcept;
[[nodiscard]] bool available() noexcept;
[[nodiscard]] float factor() noexcept;
// Menu thread only. Factors of 1 or less switch the multiplier off without unhooking.
// Returns false when a factor above 1 was asked for and the hook could not be installed;
// last_error() then says why.
bool set_factor(float factor) noexcept;
[[nodiscard]] const char* last_error() noexcept;
// How often the buoyancy solver got more substeps than the game itself would have given it.
[[nodiscard]] std::uint64_t raised_substeps() noexcept;
// The buoyancy solver's substep count for a step in seconds: the game's rule with its
// substep limit multiplied by cap_scale (1 reproduces the game).
[[nodiscard]] int buoyancy_substeps(std::uint8_t kind, float step, float cap_scale) noexcept;

// Shutdown: restore the original code, wait until no call is inside the hook, then free it.
bool disable_hook() noexcept;
[[nodiscard]] bool idle() noexcept;
bool remove_hook() noexcept;

} // namespace game_speed_hook
