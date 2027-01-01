#pragma once

#include "scan_backoff.hpp"
#include "script_heap.hpp"
#include "script_statics.hpp"

#include <cstdint>

// The game script behind Bret's pick-ups of large animals, a4da4d5b: where it runs and its main object.
// Shared by bret_lucia and bret_payment, which both run on the game script thread.
namespace bret_script {

inline constexpr std::uint32_t kProgramHash = 0xA4DA4D5Bu;

// The script's main object, a4da4d5b:T34 (VM field +N is at object + 8 + N).
inline constexpr std::uint64_t kMainTypeHash = 0x880F0383C513EF22ull;
inline constexpr std::uintptr_t kMainState = 8 + 0;      // u32, of the base class
inline constexpr std::uintptr_t kMainAnimals = 8 + 616;  // reference: the tracked animals
inline constexpr std::uintptr_t kMainFlags = 8 + 636;    // u32
inline constexpr std::uintptr_t kMainApp = 8 + 704;      // reference: the photo app
inline constexpr std::uintptr_t kMainCamera = 8 + 716;   // i32: camera handle, 0 when there is none
inline constexpr std::uintptr_t kAnimalsUsed = 8 + 16;   // i32: dictionary slots used, freed ones included
inline constexpr std::uintptr_t kAnimalsFree = 8 + 28;   // i32: freed slots
inline constexpr std::uintptr_t kAppMachine = 8 + 24;    // reference: its state machine
inline constexpr std::uintptr_t kAppRequest = 8 + 32;    // u8: the prompt asked for the camera
inline constexpr std::uintptr_t kMachineState = 8 + 32;  // u8

// The base class's state bits: a stop was asked for (0x20, 0x800: 0206057f f_02d1af), and shut down (0x20000:
// f_02c470).
inline constexpr std::uint32_t kEndingStates = 0x20 | 0x800 | 0x20000;

// The phone camera in either photo mode, and the photo being handled.
inline constexpr std::uint32_t kCameraFlags = 0x2 | 0x8 | 0x800000;
inline constexpr std::uint32_t kPendingFlag = 0x400000;  // a pick-up is pending, its payment not made yet

// The machine's states without a camera session: 0 and 1 wait for the prompt, 255 has not started.
[[nodiscard]] constexpr bool machine_idle(std::uint8_t state) noexcept {
    return state <= 1 || state == 255;
}

struct Main {
    std::uint32_t flags{};
    std::int32_t camera{};
    std::int32_t animals{};  // tracked
    std::uint8_t request{};
    std::uint8_t machine_state{};
    [[nodiscard]] bool operator==(const Main&) const noexcept = default;
};

[[nodiscard]] constexpr bool camera_open(const Main& m) noexcept {
    return (m.flags & kCameraFlags) != 0 || m.camera != 0;
}

// Reads the main object with `read(address, value&) -> bool`. False: not readable, not set up, or
// ending (the object can stay on the heap after its script ended).
template <typename Read>
[[nodiscard]] bool read_main(Read&& read, std::uintptr_t object, Main& out) noexcept {
    std::uintptr_t animals = 0, app = 0, machine = 0;
    std::uint32_t state = 0;
    std::int32_t used = 0, free = 0;
    if (!read(object + kMainState, state) || (state & kEndingStates) != 0) return false;
    const bool ok = read(object + kMainAnimals, animals) && animals && read(object + kMainApp, app) && app &&
        read(app + kAppMachine, machine) && machine && read(object + kMainFlags, out.flags) &&
        read(object + kMainCamera, out.camera) && read(app + kAppRequest, out.request) &&
        read(machine + kMachineState, out.machine_state) && read(animals + kAnimalsUsed, used) &&
        read(animals + kAnimalsFree, free);
    out.animals = used - free;
    return ok;
}

// ---- Game script thread only ------------------------------------------------------------------

// Finds the script's own context (it is the root program there) without a heap scan, and keeps it while it
// runs. A missing script is looked for every 2 s. Null while it does not run.
[[nodiscard]] const script_statics::Location* locate(std::uint64_t now) noexcept;
// The located context still runs the script, and has not begun to shut down. Safe inside the VM lock.
[[nodiscard]] bool running() noexcept;
// The live main object of the located script, or null. It is only a hint: check it with still_there and
// read_main inside the VM lock. May scan the heap, so never call it there. Each caller paces its own scans.
[[nodiscard]] const script_heap::Found* find_main(std::uint64_t now, scan_backoff::State& scan) noexcept;
// Drops the hint, after a read through it failed.
void forget_main() noexcept;

}  // namespace bret_script
