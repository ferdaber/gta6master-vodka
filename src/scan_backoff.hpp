#pragma once

#include <cstdint>

// Retry timing for script-heap scans that can miss for a long time (main menu, loading, not in
// story mode). A scan walks up to 128 MB and costs tens of milliseconds, so repeated misses
// wait longer: 5 s, 5 s, 10 s, 20 s, then 30 s. A hit or a deliberate restart resets it.
// Script thread only; the state is not atomic.
namespace scan_backoff {

struct State {
    std::uint64_t last_ms{}; // 0 = never scanned.
    std::uint32_t misses{};
};

constexpr std::uint64_t interval_ms(std::uint32_t misses) noexcept {
    return misses <= 1 ? 5000 : misses == 2 ? 10000 : misses == 3 ? 20000 : 30000;
}

constexpr bool due(const State& state, std::uint64_t now_ms) noexcept {
    return state.last_ms == 0 || now_ms - state.last_ms >= interval_ms(state.misses);
}

constexpr void missed(State& state, std::uint64_t now_ms) noexcept {
    state.last_ms = now_ms ? now_ms : 1;
    if (state.misses != UINT32_MAX) ++state.misses;
}

constexpr void reset(State& state) noexcept { state = State{}; }

} // namespace scan_backoff
