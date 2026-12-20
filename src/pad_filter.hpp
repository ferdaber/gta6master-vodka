#pragma once

#include <windows.h>
#include <xinput.h>

#include <cstdint>

// The game reads pads through GameInput, and the runner feeds every pad into those readings:
// its own PlayStation HID reader, SDL3, XInput and the keyboard pad emulation. None of these
// depend on focus, so a controller keeps driving the game while the menu is in front.
//
// This hooks IGameInputReading::GetGamepadState (vtable slot 22) of the runner's gamepad
// readings. While the menu has focus the game sees a neutral pad. The hook also records what
// the runner really reported, so the menu can follow every pad the game can use, including
// a PlayStation pad the runner reads itself (no XInput pad exists for it).
namespace pad_filter {

// Finds the game's IGameInput (a global of the supported build, checked against the code that
// reads it), asks it for one gamepad reading and hooks that reading's table. Call it
// repeatedly from the menu thread once the Native runtime is ready: it probes every 2 s until
// a reading exists (no pad has reported yet) and returns true once hooked.
bool install(std::uintptr_t image_base);

[[nodiscard]] bool installed() noexcept;

// While blocked the game reads a neutral pad. After unblocking it stays neutral until every
// button is released (at most 2 s), so the button that closed the menu does not reach the game.
void set_blocked(bool blocked) noexcept;

// The pad the game was given, merged over the samples of the last 50 ms (the game asks once
// or more per frame and per pad): buttons are combined, each axis and trigger keeps its
// largest value. Returns false when the game has not read a pad in the last second.
bool latest(XINPUT_GAMEPAD& pad) noexcept;

// Points the hook stub back at the game's function, restores the table slot when it still
// holds the stub, and waits for calls in flight. Returns false when a call could still be
// inside this module.
bool uninstall();

} // namespace pad_filter
