#pragma once

#include "ipc.hpp"

#include <atomic>

// Facts about this game process that stay true until the game restarts. They live in
// Session::carried, which the loader hands from each trainer build to the next, so a reload
// cannot forget them. Without a session (unit tests, the UI preview) they are kept in memory.
namespace carried {

namespace detail {
inline volatile LONG fallback[carried_slots]{};
inline std::atomic<volatile LONG*> session{};
inline volatile LONG& value(Carried slot) noexcept {
    auto* attached = session.load(std::memory_order_acquire);
    return (attached ? attached : fallback)[static_cast<std::size_t>(slot)];
}
} // namespace detail

inline void attach(volatile LONG* slots) noexcept {
    for (std::size_t i = 0; i < carried_slots; ++i)
        if (detail::fallback[i]) InterlockedExchange(&slots[i], detail::fallback[i]);
    detail::session.store(slots, std::memory_order_release);
}

inline void detach() noexcept {
    const auto* slots = detail::session.load(std::memory_order_acquire);
    if (!slots) return;
    for (std::size_t i = 0; i < carried_slots; ++i) InterlockedExchange(&detail::fallback[i], slots[i]);
    detail::session.store(nullptr, std::memory_order_release);
}

[[nodiscard]] inline bool get(Carried slot) noexcept { return detail::value(slot) != 0; }

inline void set(Carried slot) noexcept { InterlockedExchange(&detail::value(slot), 1); }

} // namespace carried
