#include "scooter_delivery.hpp"

#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "scan_backoff.hpp"
#include "script_call.hpp"
#include "script_context.hpp"
#include "script_heap.hpp"
#include "script_patcher.hpp"
#include "script_statics.hpp"

#include <Windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace scooter_delivery {
namespace {

using script_patch::hex;

constexpr ULONGLONG kPollMs = 250;
constexpr ULONGLONG kContextCheckMs = 2000;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};
std::atomic<bool> g_rescan{};  // set by set_enabled(true) on the menu thread; tick() clears the backoff

// Game-script-thread-only state. The service address is only a hint (the GC may move it). A save
// load restarts the story scripts while the old service can linger on the heap, so only a service
// of the program the story context runs counts, and the hint is dropped when either changes.
script_heap::Found g_service;
std::uint32_t g_context_id{};
ULONGLONG g_last_context_check{};
scan_backoff::State g_scan;
ULONGLONG g_last_poll{};
script_patch::Patcher<Patches> g_patcher{"Scooter delivery", Carried::ScooterCodeWritesOff};
Delivery g_last_delivery;
SearchWatch g_search;
OrderWatch g_order;

void note(const std::string& line) { g_patcher.note(line); }

// The delivery program the story context runs or imports (program 0: none). Only the program is
// used, so a statics size that locate() cannot work out does not matter.
script_statics::Location running_program() noexcept {
    const auto selection = native_invoker::find_script_context_for_programs({kMainProgramHash, kProgramHash});
    if (!selection.context) return {};
    return script_statics::locate(game_memory::Reader{}, selection.context, kProgramHash);
}

void restore(ULONGLONG now) {
    g_patcher.restore(now, [](std::uintptr_t program) { return running_program().program == program; });
}

bool context_changed(ULONGLONG now) {
    if (now - g_last_context_check < kContextCheckMs) return false;
    g_last_context_check = now;
    const auto running = running_program();
    return running.program != g_service.program || running.context_id != g_context_id;
}

// The live delivery service, whose type record names the loaded program. Allocates (heap scan):
// never inside the VM lock.
bool locate(ULONGLONG now) {
    if (g_service.object && (!script_heap::still_there(g_service.object, g_service.record) || context_changed(now)))
        g_service = {};
    if (g_service.object) return true;
    if (!scan_backoff::due(g_scan, now)) return false;
    const auto running = running_program();
    script_heap::Found found;
    if (!running.program || !script_heap::find_first({kServiceTypeHash, kProgramHash, running.program}, found)) {
        scan_backoff::missed(g_scan, now);
        return false;
    }
    scan_backoff::reset(g_scan);
    g_service = found;
    g_context_id = running.context_id;
    g_last_context_check = now;
    g_last_delivery = {};
    g_search = {};
    g_order = {};
    note("service found at " + hex(found.object) + ", program " + hex(found.program) + ".");
    return true;
}

// The delivery fields and the search task in one guarded copy, because this runs every tick.
bool read_service(std::uintptr_t service, Delivery& out, std::uint64_t& task) noexcept {
    std::array<std::uint8_t, kSearchTask + sizeof(task) - kRequestFlags> raw;
    if (!game_memory::read(service + kRequestFlags, raw.data(), raw.size())) return false;
    const auto take = [&raw](std::uintptr_t offset, auto& value) noexcept {
        std::memcpy(&value, raw.data() + (offset - kRequestFlags), sizeof(value));
    };
    take(kRequestFlags, out.flags);
    take(kSpot, out.spot);
    take(kSpotType, out.type);
    take(kHeading, out.heading);
    take(kStoredSpot, out.stored_spot);
    take(kStoredHeading, out.stored_heading);
    take(kStoredType, out.stored_type);
    take(kDeliveredAt, out.delivered_at);
    take(kAttempt, out.attempt);
    take(kSearchCenter, out.center);
    take(kSearchTask, task);
    return true;
}

void log_candidates(std::uintptr_t task, std::int32_t attempt) {
    Ranking ranking;
    const auto* failure = read_ranking([](std::uintptr_t address, void* out, std::size_t size) noexcept {
        return game_memory::read(address, out, size);
    }, task, ranking);
    char text[96];
    std::snprintf(text, sizeof(text), "attempt %d: ", attempt);
    std::string line = text;
    if (failure) {
        note(line + "candidates not logged: " + failure + ".");
        return;
    }
    std::snprintf(text, sizeof(text), "%d ranked", ranking.count);
    line += text;
    for (std::size_t i = 0; i < ranking.shown(); ++i) {
        const auto& c = ranking.best[i];
        const float dx = c.position[0] - ranking.center[0], dy = c.position[1] - ranking.center[1],
                    dz = c.position[2] - ranking.center[2];
        std::snprintf(text, sizeof(text), "%s %s %.1f m, height %+.1f, score %.3f", i ? ";" : ":", type_name(c.type),
                      std::sqrt(dx * dx + dy * dy + dz * dz), dz, c.score);
        line += text;
    }
    note(line + ".");
}

void log_search(const Delivery& d, std::uintptr_t task) {
    std::uint8_t ready = 0;
    if (task && !game_memory::read(task + kTaskReady, ready)) return;
    const auto events = watch_search(g_search, d.attempt, task != 0, ready != 0);
    note_search(g_order, d, events);
    if (events.ranked) log_candidates(task, events.ranked_attempt);
    char line[96];
    if (events.rejected) {
        std::snprintf(line, sizeof(line), "attempt %d rejected.", events.ranked_attempt);
        note(line);
    }
    if (events.started) {
        std::snprintf(line, sizeof(line), "attempt %d: %s.", d.attempt,
                      events.repeated ? "the chosen spot was rejected, searching again" : "search started");
        note(line);
    }
}

void note_spot(const Delivery& d, const char* when) {
    char text[200];
    std::snprintf(text, sizeof(text), "%s spot (%.1f, %.1f, %.1f) chosen by %s%s, attempt %d, heading %.2f",
                  type_name(d.type), d.spot[0], d.spot[1], d.spot[2], chosen_by(d, g_order), when, d.attempt, d.heading);
    std::string line = text;
    if (d.center != std::array<float, 3>{}) {
        const float dx = d.spot[0] - d.center[0], dy = d.spot[1] - d.center[1], dz = d.spot[2] - d.center[2];
        std::snprintf(text, sizeof(text), ", center (%.1f, %.1f, %.1f), distance %.1f m (%.1f m horizontal), height %+.1f m",
                      d.center[0], d.center[1], d.center[2], std::sqrt(dx * dx + dy * dy + dz * dz),
                      std::sqrt(dx * dx + dy * dy), dz);
        line += text;
    }
    note(line + ".");
}

void log_spot(const Delivery& d) {
    if (!loggable(d)) {
        // A cleared spot: the same place chosen again is a new line.
        if (d.type < 0) g_last_delivery = {};
        return;
    }
    if (!new_spot(g_last_delivery, d)) return;
    g_last_delivery = d;
    note_spot(d, "");
}

// Every order ends with a line, and with its spot if no tick saw that.
void log_order_end(const Delivery& d) {
    const auto stored = stored_delivery(g_order, d);
    const bool has_spot = loggable(stored);
    if (has_spot && new_spot(g_last_delivery, stored)) note_spot(stored, " (read after the order ended)");
    note(std::string("order ended, ") + (delivered(d) ? "delivered" : "not delivered") +
         (has_spot ? "" : ", without a spot") + ", flags " + hex(g_order.flags) +
         ((g_order.flags & kNoCourierFlag) != 0          ? " (no courier wanted)."
              : (g_order.flags & kCourierFailedFlag) != 0 ? " (the courier could not be set up)."
                                                          : "."));
}

// Every tick: a search and its spot can come and go between two polls.
void watch_service() {
    if (!g_service.object || !script_heap::still_there(g_service.object, g_service.record)) return;
    Delivery d;
    std::uint64_t task = 0;
    if (!read_service(g_service.object, d, task)) return;
    const auto order = watch_order(g_order, d);
    if (order.started) note("order received, flags " + hex(d.flags) + ".");
    if (order.ended) log_order_end(d);
    log_search(d, static_cast<std::uintptr_t>(task));
    log_spot(d);
}

void poll(ULONGLONG now) {
    if (locate(now)) g_patcher.apply(g_service.program, now);
    else g_patcher.problem("waiting: the Scooter Bros service is not on the script heap (not in story mode yet?).");
}

void forget_service() noexcept {
    g_service = {};
    scan_backoff::reset(g_scan);
    g_last_delivery = {};
    g_search = {};
    g_order = {};
}

}  // namespace

bool available() noexcept { return script_call::usable() && script_heap::available(); }

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value) {
        if (value) g_rescan.store(true, std::memory_order_release);
        gta6master_log::write(value ? "Scooter delivery: on." : "Scooter delivery: off.");
    }
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const bool on = enabled();
    if (!on && !g_patcher.holds_patch()) {
        if (g_last_poll) {
            forget_service();
            g_patcher.forget();
            g_last_poll = 0;
        }
        return;
    }
    const auto now = GetTickCount64();
    if (g_rescan.exchange(false, std::memory_order_acq_rel)) {
        forget_service();
        g_patcher.retry_now();
    }
    if (!g_last_poll || now - g_last_poll >= kPollMs) {
        g_last_poll = now;
        if (on) poll(now);
        else restore(now);
    }
    if (on) watch_service();
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    if (g_patcher.holds_patch()) {
        try {
            g_patcher.retry_now();
            restore(GetTickCount64());
            if (g_patcher.holds_patch())
                note("WARNING: not restored at close; the patches stay until the game reloads its scripts.");
        } catch (...) {
        }
    }
    g_patcher.forget();
    forget_service();
}

}  // namespace scooter_delivery
