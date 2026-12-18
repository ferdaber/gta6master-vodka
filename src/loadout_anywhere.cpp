#include "loadout_anywhere.hpp"
#include "loadout_anywhere_runtime.hpp"

#include "game_features.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace loadout_anywhere {
namespace {

using i18n::Text;

constexpr ULONGLONG kCheckAppliedMs = 2000;  // re-verify while on (a reload brings back the original bytes)
constexpr ULONGLONG kRetryMs = 5000;         // gamemodes not loaded yet, or a restore that did not finish

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};

// Game script thread only.
bool g_applied{};             // the patch is believed to be in the code of g_program
std::uintptr_t g_program{};
bool g_last_desired{};
bool g_waiting_reported{};
ULONGLONG g_last_attempt{};

class GameMemory final : public MemoryAccess {
public:
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        return game_memory::read(address, out, size);
    }
    bool write(std::uintptr_t address, const void* in, std::size_t size) const noexcept override {
        return game_memory::write(address, in, size);
    }
};

void note(const std::string& line) { gta6master_log::write("Loadout anywhere: " + line); }

std::string hex(std::uintptr_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string bytes(const std::uint8_t (&value)[kSiteBytes]) {
    char text[8];
    std::snprintf(text, sizeof(text), "%02X %02X", value[0], value[1]);
    return text;
}

std::string describe_report(const Report& report) {
    std::string line = describe(report.outcome);
    if (report.code.failure) line += std::string(" (") + report.code.failure + ")";
    if (report.code.program) {
        line += ". program " + hex(report.code.program);
        if (report.code.base) line += ", code " + hex(report.code.base) + " size " + hex(report.code.size);
    }
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        const auto& site = report.sites[i];
        if (site.state == SiteState::Unknown) continue;
        line += std::string("; ") + kSites[i].name + " at " + hex(site.address) + ": " + describe(site.state);
        if (site.state == SiteState::Mismatch) {
            char detail[96];
            std::snprintf(detail, sizeof(detail), " at code offset 0x%06X (expected %02X, found %02X)",
                          site.mismatch_offset, site.expected, site.found);
            line += detail;
        }
        if (site.state != SiteState::Unreadable)
            line += ", bytes " + bytes(site.before) + " -> " + bytes(site.after) + (site.wrote ? " (written)" : "");
    }
    return line + ".";
}

struct Attempt {
    bool ran{};             // the scope ran the body
    script_call::Result scope{script_call::Result::Unavailable};
    Report report;
};

// One verified apply or restore of the patch. The program is found and every byte checked again
// inside the scope, right before any write; nothing found earlier is trusted.
Attempt attempt(bool enable) {
    Attempt out;
    const auto selection = native_invoker::find_script_context_for_programs({kProgramHash});
    if (!selection.context) {
        out.ran = true;
        out.scope = script_call::Result::Ok;
        out.report.outcome = Outcome::NotLoaded;
        out.report.code.failure = "no running script context imports gamemodes";
        return out;
    }
    const auto context = selection.context;
    // Runs under the fault guard inside the VM lock: plain reads and writes only, no allocation.
    auto body = [&]() noexcept -> bool {
        out.report = set_patch_in_context(GameMemory{}, context, enable);
        out.ran = true;
        return true;
    };
    out.scope = script_call::invoke_scope("Loadout anywhere", body);
    return out;
}

void apply() {
    const auto result = attempt(true);
    if (!result.ran || result.scope != script_call::Result::Ok) {
        note(std::string("could not run the check: ") + script_call::describe(result.scope) +
             (script_call::usable() ? "; trying again later." : "; switched off."));
        if (!script_call::usable()) {
            g_enabled.store(false, std::memory_order_release);
            game_features::report_status(Text::LoadoutAnywhereFailed);
        }
        return;
    }
    const auto& report = result.report;
    switch (report.outcome) {
    case Outcome::Changed:
        note(std::string(g_applied ? "re-applied (the code held the original bytes again): " : "on: ") +
             describe_report(report));
        g_applied = true;
        g_program = report.code.program;
        g_waiting_reported = false;
        game_features::report_status(Text::LoadoutAnywhereOn);
        return;
    case Outcome::AlreadyInState:
        if (!g_applied || g_program != report.code.program) {
            note("on: the code already held the patched bytes (left by an earlier session?); keeping it: " +
                 describe_report(report));
            game_features::report_status(Text::LoadoutAnywhereOn);
        }
        g_applied = true;
        g_program = report.code.program;
        g_waiting_reported = false;
        return;
    case Outcome::NotLoaded:
        if (g_applied)
            note(std::string("gamemodes is no longer loaded; the patched code is gone, waiting to patch it again (") +
                 (report.code.failure ? report.code.failure : "") + ").");
        g_applied = false;
        g_program = 0;
        if (!g_waiting_reported) {
            note(std::string("waiting: ") + describe_report(report));
            game_features::report_status(Text::LoadoutAnywhereWaiting);
            g_waiting_reported = true;
        }
        return;
    case Outcome::RevertFailed:
        note("FAILED, and the code could not be put back completely: " + describe_report(report) +
             " Trying to restore it now.");
        g_applied = true;  // a later restore (switch off, shutdown) tries again
        g_program = report.code.program;
        break;
    default:
        note("NOT switched on: " + describe_report(report));
        g_applied = false;
        g_program = 0;
        break;
    }
    g_enabled.store(false, std::memory_order_release);
    g_last_desired = false;
    game_features::report_status(Text::LoadoutAnywhereFailed);
    if (g_applied) {
        const auto retry = attempt(false);
        note(std::string("restore after the failure: ") + script_call::describe(retry.scope) + ", " +
             (retry.ran ? describe_report(retry.report) : std::string("not run.")));
        if (retry.ran && (retry.report.outcome == Outcome::Changed || retry.report.outcome == Outcome::AlreadyInState))
            g_applied = false;
    }
}

// Returns true when nothing of ours is left in the game's code.
bool restore(const char* why) {
    const auto result = attempt(false);
    if (!result.ran || result.scope != script_call::Result::Ok) {
        note(std::string("restore (") + why + ") could not run: " + script_call::describe(result.scope) + ".");
        return false;
    }
    const auto& report = result.report;
    switch (report.outcome) {
    case Outcome::Changed:
        note(std::string("off (") + why + "), original bytes restored: " + describe_report(report));
        break;
    case Outcome::AlreadyInState:
        note(std::string("off (") + why + "), the code already held the original bytes: " + describe_report(report));
        break;
    case Outcome::NotLoaded:
        note(std::string("off (") + why + "), gamemodes is not loaded, nothing to restore: " + describe_report(report));
        break;
    case Outcome::RevertFailed:
    case Outcome::WriteFailed:
    case Outcome::Unreadable:
        note(std::string("restore (") + why + ") FAILED, will try again: " + describe_report(report));
        return false;
    default:
        // The code no longer looks like ours or gamemodes'; writing anything there would be blind.
        note(std::string("off (") + why + "), NOT restored because the code did not match: " + describe_report(report));
        break;
    }
    g_applied = false;
    g_program = 0;
    return true;
}

}  // namespace

bool available() noexcept { return native_invoker::ready() && script_call::usable(); }

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(value ? "Loadout anywhere: switch on requested." : "Loadout anywhere: switch off requested.");
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const bool desired = enabled();
    const bool changed = desired != g_last_desired;
    g_last_desired = desired;
    const auto now = GetTickCount64();
    if (!desired) {
        g_waiting_reported = false;
        if (!g_applied || (!changed && now - g_last_attempt < kRetryMs)) return;
        g_last_attempt = now;
        if (restore("switched off")) game_features::report_status(Text::LoadoutAnywhereOff);
        return;
    }
    if (!changed && now - g_last_attempt < (g_applied ? kCheckAppliedMs : kRetryMs)) return;
    g_last_attempt = now;
    if (!available()) {
        g_enabled.store(false, std::memory_order_release);
        g_last_desired = false;
        note("switched off: script_call is not usable.");
        return;
    }
    apply();
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    if (g_applied) {
        try {
            restore("trainer closing");
        } catch (...) {
        }
    }
    g_applied = false;
    g_program = 0;
    g_last_desired = false;
    g_waiting_reported = false;
}

}  // namespace loadout_anywhere
