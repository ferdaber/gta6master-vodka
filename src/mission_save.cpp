#include "mission_save.hpp"

#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "scan_backoff.hpp"
#include "script_heap.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace mission_save {
namespace {

constexpr ULONGLONG kPollMs = 100;
constexpr int kMaxGates = 8;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};
std::atomic<bool> g_rescan{};  // set by set_enabled(true) on the menu thread; tick() clears the backoff

// Game-script-thread-only state. The object address is only a hint: the GC may move it, so it is
// checked against its type record before every use and found again when that fails.
script_heap::Found g_gate;
ULONGLONG g_last_poll{};
scan_backoff::State g_scan;
bool g_overridden{};             // the flag now differs from the game's own answer because of us
const char* g_last_problem{""};  // a literal; compared by address, to log each change once

void note(const std::string& line) { gta6master_log::write("Save during missions: " + line); }

bool flag() noexcept { return native_invoker::invoke<bool>(kIsManualSaveAllowed); }

struct Gates {
    std::uintptr_t objects[kMaxGates]{};
    std::uint32_t reasons[kMaxGates]{};
    int count{};
    bool too_many{};
};

// Collects every gate; never accepts, so the scan visits them all.
bool collect(void* user, std::uintptr_t object) noexcept {
    auto& gates = *static_cast<Gates*>(user);
    std::uint32_t reasons{};
    if (!game_memory::read(object + kGateReasons, reasons)) return false;
    for (int i = 0; i < gates.count; ++i)
        if (gates.objects[i] == object) return false;
    if (gates.count == kMaxGates) {
        gates.too_many = true;
        return false;
    }
    gates.objects[gates.count] = object;
    gates.reasons[gates.count++] = reasons;
    return false;
}

// Returns a literal naming the problem, or null when g_gate can be used.
const char* locate(ULONGLONG now) {
    if (g_gate.object && script_heap::still_there(g_gate.object, g_gate.record)) return nullptr;
    g_gate = {};
    constexpr const char* kNotFound = "the game's save gate was not found (not in story mode yet?)";
    if (!scan_backoff::due(g_scan, now)) return g_last_problem && *g_last_problem ? g_last_problem : kNotFound;

    Gates gates;
    script_heap::Found found;
    const script_heap::Type type{kGateTypeHash, kProgramHash};
    static_cast<void>(script_heap::find_matching(type, collect, &gates, found));
    const char* problem = nullptr;
    int index = -1;
    if (gates.count == 0) {
        problem = kNotFound;
    } else if (!gates.too_many) {
        index = pick_gate(gates.reasons, gates.count, flag(), g_overridden);
    }
    if (!problem && index < 0) problem = "the live save gate could not be told apart; nothing is changed";
    if (!problem) {
        // Fetches the type record and program of the chosen object.
        const auto is_chosen = [](void* user, std::uintptr_t object) noexcept {
            return object == *static_cast<std::uintptr_t*>(user);
        };
        if (!script_heap::find_matching(type, is_chosen, &gates.objects[index], found)) problem = kNotFound;
    }
    if (problem) {
        scan_backoff::missed(g_scan, now);
        return problem;
    }
    scan_backoff::reset(g_scan);
    g_gate = found;
    char line[128];
    std::snprintf(line, sizeof(line), "gate found at 0x%llX (%d on the heap), reasons 0x%X.",
        static_cast<unsigned long long>(found.object), gates.count, gates.reasons[index]);
    note(line);
    return nullptr;
}

// Brings the Pause menu's flag to what it should be. Returns a literal naming the problem, or null.
const char* apply(bool on, ULONGLONG now) {
    if (const char* problem = locate(now)) return problem;
    std::uint32_t reasons{};
    if (!game_memory::read(g_gate.object + kGateReasons, reasons)) return "the save gate could not be read";
    if (!plausible(reasons)) return "the save gate's value looks wrong; nothing is changed";
    const bool want = allowed(reasons, on);
    if (flag() != want) {
        native_invoker::invoke<void>(kSetManualSaveAllowed, want);
        char line[96];
        std::snprintf(line, sizeof(line), "Save Game set to %s (reasons 0x%X), now %s.", want ? "on" : "off",
            reasons, flag() ? "on" : "off");
        note(line);
    }
    g_overridden = want != allowed(reasons, false);
    return nullptr;
}

// Gives the flag back to the game: its script sets it only when its own answer changes.
void restore(ULONGLONG now) {
    if (!g_overridden) return;
    scan_backoff::reset(g_scan);
    if (const char* problem = apply(false, now))
        note(std::string("could not give Save Game back to the game: ") + problem +
             ". The game sets it again when a mission starts or ends.");
}

void reset() noexcept {
    g_gate = {};
    g_last_poll = 0;
    scan_backoff::reset(g_scan);
    g_overridden = false;
    g_last_problem = "";
}

}  // namespace

bool available() noexcept {
    return native_invoker::ready() && script_heap::available() &&
        native_invoker::find_handler(kSetManualSaveAllowed) && native_invoker::find_handler(kIsManualSaveAllowed);
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value) {
        if (value) g_rescan.store(true, std::memory_order_release);
        gta6master_log::write(value ? "Save during missions: on." : "Save during missions: off.");
    }
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const auto now = GetTickCount64();
    if (!enabled() || !available()) {
        if (g_last_poll) {
            if (available()) restore(now);
            reset();
        }
        return;
    }
    if (g_rescan.exchange(false, std::memory_order_acq_rel)) scan_backoff::reset(g_scan);
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    const char* problem = apply(true, now);
    if (problem != g_last_problem) {
        note(problem ? std::string(problem) + "." : "ready.");
        g_last_problem = problem;
    }
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    if (available()) restore(GetTickCount64());
    reset();
}

}  // namespace mission_save
