#include "bret_pickup.hpp"

#include "bret_payment.hpp"
#include "carried.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"

#include <Windows.h>

#include <atomic>
#include <string>

namespace bret_pickup {
namespace {

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr ULONGLONG kPollMs = 1000;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};

// Game-script-thread-only state.
ULONGLONG g_last_poll{};
Outcome g_last_outcome{Outcome::NoCooldown};

void note(const std::string& line) { gta6master_log::write("Bret pickup: " + line); }

bool faulted() noexcept { return native_invoker::last_call_fault() != 0; }

Query query() noexcept {
    std::int32_t expiry{};
    const bool active = native_invoker::invoke<bool>(kQueryCooldown, kCooldownKey, &expiry);
    return faulted() ? Query::Faulted : active ? Query::Active : Query::Inactive;
}

bool clear() noexcept {
    native_invoker::invoke<void>(kSetCooldownExpiry, kCooldownKey, std::int32_t{0});
    return !faulted();
}

Outcome poll() {
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    if (faulted()) return Outcome::Faulted;
    if (!ped.IsValid()) return Outcome::NoCooldown;
    const bool exists = native_invoker::invoke<bool>(kDoesEntityExist, ped);
    if (faulted()) return Outcome::Faulted;
    return exists ? check(query, clear) : Outcome::NoCooldown;
}

}  // namespace

bool available() noexcept {
    return !carried::get(Carried::BretCooldownFaulted) && native_invoker::ready() &&
        native_invoker::find_handler(kQueryCooldown) && native_invoker::find_handler(kSetCooldownExpiry) &&
        native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kDoesEntityExist);
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value) note(value ? "on." : "off.");
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const bool on = enabled() && available();
    bret_payment::tick(on);
    if (!on) {
        g_last_poll = 0;
        g_last_outcome = Outcome::NoCooldown;
        return;
    }
    const auto now = GetTickCount64();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    const auto outcome = poll();
    if (outcome == Outcome::Faulted) {
        carried::set(Carried::BretCooldownFaulted);
        g_enabled.store(false, std::memory_order_release);
    }
    if (should_log(outcome, g_last_outcome))
        note(outcome == Outcome::Cleared ? "cooldown cleared."
            : outcome == Outcome::NotCleared ? "the cooldown is still there after clearing it; trying again every second."
                                             : "a game function failed; switched off until the game is restarted.");
    g_last_outcome = outcome;
}

void shutdown() noexcept {
    bret_payment::shutdown();
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
}

}  // namespace bret_pickup
