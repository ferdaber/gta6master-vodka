#pragma once

#include <cstdint>

// Auto Skip Journey: while the switch is on, every RydeMe and taxi ride uses the game's own "Skip
// Journey" as soon as the game offers it. The trainer only starts the skip, with the same script
// call the button press makes; the game then moves the car, advances the clock and charges the fare.
//
// Script: d2601e252151e04b_0e8e47d1 (gamemodes.story000). Ride service 0e8e47d1:T2754, ride object
// 0e8e47d1:T2449. Field offsets below are VM offsets: the live address is object + 8 + offset.
namespace ride_skip {

inline constexpr std::uint32_t kProgramHash = 0x0E8E47D1u;
inline constexpr std::uint64_t kServiceTypeHash = 0x62001D400DA97CE6ull;  // T2754
inline constexpr std::uint64_t kRideTypeHash = 0x575674178190DC8Aull;     // T2449
// The way to the service: f_0256fb stores the container in a static of c3607fd5, and nothing else
// writes that static. The main story script 5b5eeffe (f_04bc06) creates both objects once.
inline constexpr std::uint32_t kMainProgramHash = 0x5B5EEFFEu;
inline constexpr std::uint32_t kContainerProgramHash = 0xC3607FD5u;
inline constexpr std::uint64_t kContainerTypeHash = 0xE9B5D96A49B84556ull;  // c3607fd5:T1050
inline constexpr std::uint32_t kStaticContainer = 0x238;                    // static of c3607fd5: ref
// f_3e4d45(service, event). Event 1 is what the prompt's "pressed" callback (T2449 slot 4) sends.
inline constexpr std::uint32_t kServiceEventFunction = 0x3E4D45u;
inline constexpr std::uint64_t kEventSkipPressed = 1;

inline constexpr std::uintptr_t kFieldBase = 8;
inline constexpr std::uintptr_t kContainerService = 0x1A8;  // ref: the ride service
inline constexpr std::uintptr_t kServiceController = 224;  // ref: the skip controller
inline constexpr std::uintptr_t kServiceMachine = 232;     // ref: the ride state machine
inline constexpr std::uintptr_t kServiceKind = 424;        // i32, 0 to 3
inline constexpr std::uintptr_t kServiceRide = 504;        // ref: the current T2449, or null
inline constexpr std::uintptr_t kServiceBlocked = 564;     // u32: why the skip is blocked, 0 = it is not
inline constexpr std::uintptr_t kRideService = 32;         // ref: back to the service
inline constexpr std::uintptr_t kRidePrompt = 140;         // i32: the Skip Journey prompt, 0 = none
inline constexpr std::uintptr_t kControllerFlags = 128;    // u32, bit 0 = a skip is running
inline constexpr std::uintptr_t kMachineState = 32;        // u8: current state (+8 is only the first one)

inline constexpr std::uint8_t kStateRiding = 6;
inline constexpr std::uint8_t kStateLast = 7;
inline constexpr std::uint8_t kStateNone = 0xFF;
inline constexpr std::int32_t kKindLast = 3;
inline constexpr std::uint32_t kControllerRunning = 1u;

// One read of a ride service. Plain values, so the decision can be tested without the game.
struct Snapshot {
    std::int32_t kind{-1};
    std::uint8_t state{kStateNone};
    bool has_ride{};
    bool ride_points_back{};  // the ride object names this service: not a leftover copy
    std::int32_t prompt{};
    std::uint32_t blocked{};
    std::uint32_t controller_flags{};
};

enum class Gate {
    NotRiding,     // no ride, or still waiting, boarding or arriving
    NoPrompt,      // riding, but the game has not created the Skip Journey prompt
    Blocked,       // the game lists a reason (nearly there, and so on)
    PromptOff,     // the prompt is switched off (for example the fare cannot be paid)
    Skipping,      // a skip is already running
    Ready,
};

[[nodiscard]] constexpr bool plausible(const Snapshot& s) noexcept {
    return s.kind >= 0 && s.kind <= kKindLast && (s.state <= kStateLast || s.state == kStateNone);
}

[[nodiscard]] constexpr bool riding(const Snapshot& s) noexcept {
    return plausible(s) && s.state == kStateRiding && s.has_ride && s.ride_points_back;
}

// `prompt_off` is the game's own answer for s.prompt. It also says "not off" for a prompt that no
// longer exists, which is why the ride state and the block reasons are checked first.
[[nodiscard]] constexpr Gate evaluate(const Snapshot& s, bool prompt_off) noexcept {
    if (!riding(s)) return Gate::NotRiding;
    if (s.controller_flags & kControllerRunning) return Gate::Skipping;
    if (s.prompt == 0) return Gate::NoPrompt;
    if (s.blocked != 0) return Gate::Blocked;
    return prompt_off ? Gate::PromptOff : Gate::Ready;
}

// Fires at most once per ride, after the skip has been available for kSettleMs without a break.
class Latch {
public:
    static constexpr std::uint64_t kSettleMs = 1500;

    // Call on every poll that read at least one service. Returns true when the skip should start.
    [[nodiscard]] constexpr bool poll(Gate gate, std::uint64_t now) noexcept {
        if (gate == Gate::NotRiding) {
            *this = {};
            return false;
        }
        if (gate != Gate::Ready) {
            waiting_ = false;
            return false;
        }
        if (fired_) return false;
        if (!waiting_) {
            waiting_ = true;
            since_ = now;
            return false;
        }
        if (now - since_ < kSettleMs) return false;
        fired_ = true;
        return true;
    }
    // The call was turned away before anything ran: wait again and retry on the same ride.
    constexpr void retry() noexcept { *this = {}; }
    [[nodiscard]] constexpr bool fired() const noexcept { return fired_; }

private:
    bool waiting_{};
    bool fired_{};
    std::uint64_t since_{};
};

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

} // namespace ride_skip
