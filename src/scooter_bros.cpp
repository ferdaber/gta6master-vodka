#include "scooter_bros.hpp"

#include "game_features.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "scan_backoff.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"
#include "script_heap.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace scooter_bros {
namespace {

using i18n::Text;

constexpr ULONGLONG kPollMs = 500;
constexpr ULONGLONG kBuyRetryMs = 10000;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};
std::atomic<bool> g_rescan{};  // set by set_enabled(true) on the menu thread; tick() clears the backoff

// Game-script-thread-only state. The object address is only a hint: the GC may move it, so it is
// checked against its type record before every use and found again when that fails.
script_heap::Found g_service;
ULONGLONG g_last_poll{};
scan_backoff::State g_scan;  // retry timing of the heap scan; resets on a hit, on reset() and when switched on
ULONGLONG g_last_buy{};
const char* g_last_problem{""};  // a literal; compared by address, to log each change once

void note(const std::string& line) { gta6master_log::write("Scooter Bros: " + line); }

// No allocation and no logging: also used inside the VM lock.
bool read_snapshot(std::uintptr_t service, Snapshot& out, std::uintptr_t& save) noexcept {
    out = {};
    save = 0;
    if (!game_memory::read(service + kServicePremium, out.premium) ||
        !game_memory::read(service + kServiceUsed, out.used) || !game_memory::read(service + kServiceSave, save))
        return false;
    if (save) {
        if ((save & 7u) != 0 || !game_memory::read(save + kSavePremium, out.save_premium) ||
            !game_memory::read(save + kSaveUsed, out.save_used))
            return false;
        out.has_save = true;
    }
    return true;
}

// Finds the service again when the hint no longer holds. Returns a literal naming the problem, or
// null. Allocates (heap scan): never call it inside the VM lock.
const char* locate(ULONGLONG now) {
    if (g_service.object && script_heap::still_there(g_service.object, g_service.record)) return nullptr;
    if (g_service.record && g_service.object) {
        // Moved or gone. Keep the record: a rescan then only matches that exact type record.
        g_service.object = 0;
    }
    constexpr const char* kNotFound = "the Scooter Bros service is not on the script heap (not in story mode yet?)";
    // Between scans the last scan's answer stands, so the log shows one line per change.
    if (!scan_backoff::due(g_scan, now)) return kNotFound;
    script_heap::Found found;
    if (!script_heap::find_first({kServiceTypeHash, kProgramHash}, found)) {
        scan_backoff::missed(g_scan, now);
        return kNotFound;
    }
    scan_backoff::reset(g_scan);
    g_service = found;
    char line[96];
    std::snprintf(line, sizeof(line), "service found at 0x%llX.", static_cast<unsigned long long>(found.object));
    note(line);
    return nullptr;
}

void buy_premium(ULONGLONG now) {
    if (g_last_buy && now - g_last_buy < kBuyRetryMs) return;
    g_last_buy = now;
    const auto context = native_invoker::find_script_context_for_programs({kMainProgramHash, kProgramHash});
    if (!context.context) {
        note("no story script context to run the Premium setter in.");
        return;
    }
    const auto service = g_service;
    std::int32_t premium_after = 0;
    // Both run inside the VM lock, where the GC cannot move the object.
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        Snapshot s;
        std::uintptr_t save = 0;
        if (!script_heap::still_there(service.object, service.record) || !read_snapshot(service.object, s, save)) {
            spec.refusal = "the service moved";
            return false;
        }
        if (decide(s) != Action::BuyPremium) {
            spec.refusal = "Premium is already on";
            return false;
        }
        spec.code_offset = kSetPremiumFunction;
        spec.program = service.program;
        spec.argc = 2;
        spec.args[0] = service.object;
        spec.args[1] = 1;
        return true;
    };
    auto after = [&](bool) noexcept { game_memory::read(service.object + kServicePremium, premium_after); };
    const auto result = script_call::invoke(context.context, "Scooter Bros", fill, after);
    note(std::string("f_03a837(service, 1): ") + script_call::describe(result) + ", Premium stamp " +
         std::to_string(premium_after) + ".");
    if (result == script_call::Result::Ok && premium_after != 0)
        game_features::report_status(Text::ScooterBrosPremiumUnlocked);
}

void refill() {
    const auto service = g_service;
    std::int32_t used_before = -1;
    bool wrote = false;
    auto body = [&]() noexcept -> bool {
        Snapshot s;
        std::uintptr_t save = 0;
        if (!script_heap::still_there(service.object, service.record) || !read_snapshot(service.object, s, save) ||
            decide(s) != Action::Refill)
            return true;
        used_before = s.used;
        const std::int32_t zero = 0;
        wrote = game_memory::write(service.object + kServiceUsed, zero) &&
            (!save || game_memory::write(save + kSaveUsed, zero));
        return true;
    };
    const auto result = script_call::invoke_scope("Scooter Bros", body);
    if (result != script_call::Result::Ok || wrote)
        note(std::string("refill: ") + script_call::describe(result) + ", credits used were " +
             std::to_string(used_before) + (wrote ? ", now 0." : ", not written."));
}

void poll(ULONGLONG now) {
    const char* problem = locate(now);
    Snapshot s;
    std::uintptr_t save = 0;
    if (!problem && !read_snapshot(g_service.object, s, save)) problem = "the service could not be read";
    const auto action = problem ? Action::Nothing : decide(s);
    if (!problem && action == Action::Implausible) problem = "the service's values look wrong; nothing is written";
    if (problem != g_last_problem) {
        if (problem) {
            note(std::string(problem) + ".");
        } else {
            char line[160];
            std::snprintf(line, sizeof(line), "ready (Premium stamp %d, credits used %d, save %s).", s.premium,
                          s.used, s.has_save ? "found" : "none");
            note(line);
        }
        g_last_problem = problem;
    }
    if (problem) return;
    if (action == Action::BuyPremium) buy_premium(now);
    else if (action == Action::Refill) refill();
}

void reset() noexcept {
    g_service = {};
    g_last_poll = 0;
    scan_backoff::reset(g_scan);
    g_last_buy = 0;
    g_last_problem = "";
}

}  // namespace

bool available() noexcept { return script_call::usable() && script_heap::available(); }

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value) {
        if (value) g_rescan.store(true, std::memory_order_release);
        gta6master_log::write(value ? "Scooter Bros: on." : "Scooter Bros: off (Premium stays bought).");
    }
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    if (!enabled() || !available()) {
        if (g_last_poll) reset();
        return;
    }
    if (g_rescan.exchange(false, std::memory_order_acq_rel)) scan_backoff::reset(g_scan);
    const auto now = GetTickCount64();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    poll(now);
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    reset();
}

}  // namespace scooter_bros
