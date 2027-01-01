#include "scooter_delivery.hpp"

#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "scan_backoff.hpp"
#include "script_call.hpp"
#include "script_context.hpp"
#include "script_heap.hpp"
#include "script_statics.hpp"

#include <Windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>

namespace scooter_delivery {
namespace {

using script_code::CodeByteWrite;

constexpr ULONGLONG kPollMs = 250;
constexpr ULONGLONG kWriteRetryMs = 2000;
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
ULONGLONG g_next_write{};
Tracked g_tracked;
bool g_code_writes_allowed = true;  // false for the session after a failed protection restore
std::string g_last_problem;         // to log each change once
Delivery g_last_delivery;

void note(const std::string& line) { gta6master_log::write("Scooter delivery: " + line); }

void problem(const std::string& text) {
    if (text == g_last_problem) return;
    if (!text.empty()) note(text);
    g_last_problem = text;
}

std::string hex(std::uintptr_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

// Plain guarded reads, no allocation: also used inside the VM lock.
Look read_look(std::uintptr_t program) noexcept {
    Look look;
    std::uint64_t base = 0;
    look.header_read = program >= 0x10000 &&
        game_memory::read(program + script_context::kProgramHashOffset, look.program_hash) &&
        game_memory::read(program + script_code::kProgramCodeOffset, base) &&
        game_memory::read(program + script_code::kProgramCodeSizeOffset, look.code_size);
    look.code_base = static_cast<std::uintptr_t>(base);
    // Only read inside the program's own code.
    if (!look.header_read || look.program_hash != kProgramHash || look.code_size != kCodeSize) return look;
    look.windows_read = true;
    for (std::size_t i = 0; i < kSiteCount && look.windows_read; ++i)
        look.windows_read = game_memory::read(look.code_base + kSites[i].window_offset, look.windows[i].data(),
                                              kSites[i].window_size);
    return look;
}

// One locked round: looks again inside the lock, plans, writes and reads back.
struct Round {
    std::uintptr_t program{};
    bool want_patched{};
    bool ran{};
    Look before{}, after{};
    Plan plan{};
    WriteOutcome outcome{};
    std::array<CodeByteWrite, kSiteCount> code{}, rollback{};
    std::array<bool, kSiteCount> attempted{};
    bool protection_ok{true};
};

script_call::Result run_round(Round& r) noexcept {
    auto body = [&r]() noexcept -> bool {
        r.ran = true;
        r.before = read_look(r.program);
        r.plan = plan_round(r.before, r.want_patched, g_code_writes_allowed);
        r.outcome = run_writes(r.plan, r.want_patched, [&r](std::size_t i, bool patched) noexcept {
            const auto& site = kSites[i];
            const auto& from = patched ? site.original : site.patched;
            const auto& to = patched ? site.patched : site.original;
            const bool undo = r.attempted[i];
            r.attempted[i] = true;
            auto& w = undo ? r.rollback[i] : r.code[i];
            w = script_code::write_code(r.before.code_base + site.patch_offset, from.data(), to.data(), site.patch_size);
            if (w.changed && !w.restored) r.protection_ok = false;
            return w.wrote;
        }, [&r]() noexcept { return !r.protection_ok; });
        r.after = read_look(r.program);
        return true;
    };
    return script_call::invoke_scope("Scooter delivery", body);
}

std::string site_name(SiteState state) {
    return state == SiteState::Original ? "original" : state == SiteState::Patched ? "patched" : "unexpected";
}

std::string patch_bytes(const Look& look, std::size_t i) {
    if (!look.windows_read) return "unread";
    std::string text;
    for (std::size_t n = 0; n < kSites[i].patch_size; ++n) {
        char byte[4];
        std::snprintf(byte, sizeof(byte), n ? " %02X" : "%02X", look.windows[i][patch_index(kSites[i]) + n]);
        text += byte;
    }
    return text;
}

std::string round_text(const Round& r, script_call::Result result) {
    std::string text = "program " + hex(r.program) + " code " + hex(r.before.code_base);
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        text += std::string(", ") + kSites[i].name + " at " +
            hex(r.before.code_base ? r.before.code_base + kSites[i].patch_offset : 0) + " " + patch_bytes(r.before, i) +
            " -> " + patch_bytes(r.after, i);
        if (r.attempted[i] && r.code[i].failure) text += std::string(" (write failed: ") + r.code[i].failure + ")";
        if (r.outcome.rolled_back[i]) text += " (put back)";
        for (const auto* w : {&r.code[i], &r.rollback[i]})
            if (w->changed && !w->restored)
                text += std::string(" (page protection NOT restored, now ") + script_code::protect_name(w->protect_after) + ")";
    }
    if (r.plan.refusal != Refusal::None) text += std::string(", refused: ") + describe(r.plan.refusal);
    return text + ", result=" + script_call::describe(result);
}

// Why nothing can be written to the program `look` was read from, with what each site holds.
std::string refusal_text(const Look& look, const Plan& plan) {
    std::string text = std::string("refused, nothing written: ") + describe(plan.refusal);
    if (plan.refusal == Refusal::WrongSize) text += " (" + hex(look.code_size) + ")";
    if (look.windows_read)
        for (std::size_t i = 0; i < kSiteCount; ++i)
            text += std::string("; ") + kSites[i].name + " " + site_name(classify_site(kSites[i], look.windows[i])) +
                ", bytes " + patch_bytes(look, i);
    return text + ".";
}

// Runs a round when the script thread may write and the last attempt is long enough ago. Returns
// true when a read-back confirms the wanted state.
bool write_round(std::uintptr_t program, bool want_patched, ULONGLONG now) {
    if (!script_call::usable()) {
        problem("cannot write: script_call is unavailable or latched off.");
        return false;
    }
    if (!g_code_writes_allowed) {
        problem(std::string("cannot write: ") + describe(Refusal::CodeWritesOff) + ".");
        return false;
    }
    if (now < g_next_write) return false;
    Round r;
    r.program = program;
    r.want_patched = want_patched;
    const auto result = run_round(r);
    if (!r.protection_ok) g_code_writes_allowed = false;
    // Whatever was written may still be there, also after a failure: remember where.
    if (r.attempted[0] || r.attempted[1]) g_tracked = {r.program, r.before.code_base};
    const bool done = result == script_call::Result::Ok && r.ran && !r.outcome.failed && r.protection_ok &&
        confirmed(r.after, want_patched);
    if (done) {
        g_next_write = 0;
        g_last_problem.clear();
        note((want_patched ? "patched: " : "restored: ") + round_text(r, result) + ".");
    } else {
        g_next_write = now + kWriteRetryMs;
        problem((want_patched ? "patching failed: " : "restoring failed: ") + round_text(r, result) + ".");
    }
    return done;
}

// The delivery program the story context runs or imports (program 0: none). Only the program is
// used, so a statics size that locate() cannot work out does not matter.
script_statics::Location running_program() noexcept {
    const auto selection = native_invoker::find_script_context_for_programs({kMainProgramHash, kProgramHash});
    if (!selection.context) return {};
    return script_statics::locate(game_memory::Reader{}, selection.context, kProgramHash);
}

// Off: puts the original bytes back into the tracked program, from its cached address alone.
void restore(ULONGLONG now) {
    const auto look = read_look(g_tracked.program);
    const bool running = look.header_read || running_program().program == g_tracked.program;
    switch (cleanup_step(g_tracked, look, running)) {
    case Cleanup::Done:
        note(look.program_hash == kProgramHash && look.code_base == g_tracked.code_base
                 ? "restored: both sites hold the original bytes."
                 : "the patched program is gone (scripts reloaded); nothing to restore.");
        break;
    case Cleanup::Write:
        if (!write_round(g_tracked.program, false, now)) return;
        break;
    case Cleanup::Wait: {
        const auto plan = plan_round(look, false, true);
        problem("cannot restore yet, trying again later: " + refusal_text(look, plan));
        return;
    }
    }
    g_tracked = {};
    g_next_write = 0;
    g_last_problem.clear();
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
    note("service found at " + hex(found.object) + ", program " + hex(found.program) + ".");
    return true;
}

bool read_delivery(std::uintptr_t service, Delivery& out) noexcept {
    return game_memory::read(service + kSpot, out.spot) && game_memory::read(service + kSearchCenter, out.center) &&
        game_memory::read(service + kSpotType, out.type) && game_memory::read(service + kHeading, out.heading) &&
        game_memory::read(service + kAttempt, out.attempt) && game_memory::read(service + kRequestFlags, out.flags);
}

void log_delivery() {
    Delivery d;
    if (!read_delivery(g_service.object, d)) return;
    if (!loggable(d)) {
        // A cleared spot: the same place chosen again is a new line.
        if (d.type < 0) g_last_delivery = {};
        return;
    }
    if (!new_spot(g_last_delivery, d)) return;
    g_last_delivery = d;
    const float dx = d.spot[0] - d.center[0], dy = d.spot[1] - d.center[1], dz = d.spot[2] - d.center[2];
    char line[320];
    std::snprintf(line, sizeof(line),
                  "%s spot (%.1f, %.1f, %.1f), search center (%.1f, %.1f, %.1f), distance %.1f m (%.1f m horizontal), "
                  "height %+.1f m, attempt %d, heading %.2f%s.",
                  type_name(d.type), d.spot[0], d.spot[1], d.spot[2], d.center[0], d.center[1], d.center[2],
                  std::sqrt(dx * dx + dy * dy + dz * dz), std::sqrt(dx * dx + dy * dy), dz, d.attempt, d.heading,
                  (d.flags & kKeptSpotFlag) != 0 ? " (kept or preset spot, no search: the center may be old)" : "");
    note(line);
}

void poll(ULONGLONG now) {
    if (!locate(now)) {
        problem("waiting: the Scooter Bros service is not on the script heap (not in story mode yet?).");
        return;
    }
    const auto look = read_look(g_service.program);
    const auto plan = plan_round(look, true, g_code_writes_allowed);
    if (plan.refusal != Refusal::None) {
        problem(refusal_text(look, plan));
    } else if (plan.writes()) {
        if (g_tracked.program && !same_code(g_tracked, g_service.program, look)) {
            note("the script was reloaded; patching it again.");
            g_tracked = {};
            g_next_write = 0;
        }
        write_round(g_service.program, true, now);
    } else {
        if (!same_code(g_tracked, g_service.program, look)) {
            // Left by an earlier session of the trainer: ours to restore on off.
            g_tracked = {g_service.program, look.code_base};
            note("patched: both sites already held the patched bytes.");
        }
        g_last_problem.clear();
    }
    log_delivery();
}

void forget_service() noexcept {
    g_service = {};
    scan_backoff::reset(g_scan);
    g_last_delivery = {};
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
    if (!on && !g_tracked.program) {
        if (g_last_poll) {
            forget_service();
            g_last_problem.clear();
            g_last_poll = 0;
        }
        return;
    }
    const auto now = GetTickCount64();
    if (g_rescan.exchange(false, std::memory_order_acq_rel)) {
        forget_service();
        g_next_write = 0;
    }
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    if (on) poll(now);
    else restore(now);
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    if (g_tracked.program) {
        try {
            g_next_write = 0;
            g_last_problem.clear();
            restore(GetTickCount64());
            if (g_tracked.program)
                note("WARNING: not restored at close; the patches stay until the game reloads its scripts.");
        } catch (...) {
        }
    }
    g_tracked = {};
    forget_service();
}

}  // namespace scooter_delivery
