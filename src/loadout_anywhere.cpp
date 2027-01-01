#include "loadout_anywhere.hpp"
#include "loadout_anywhere_runtime.hpp"

#include "game_features.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "scooter_boats.hpp"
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

std::atomic<bool> g_stopping{};

// One switch and its patch set. `enabled` is shared with the menu thread; the rest is game script
// thread only.
struct Switch {
    const char* label;  // log prefix
    const PatchSet* set;
    Text on, off, waiting, failed;
    std::atomic<bool> enabled{};
    bool applied{};             // the set is believed to be in the code of `program`
    std::uintptr_t program{};
    bool last_desired{};
    bool waiting_reported{};
    ULONGLONG last_attempt{};
};

Switch g_weapons{"Loadout anywhere", &kWeaponSet, Text::LoadoutAnywhereOn, Text::LoadoutAnywhereOff,
    Text::LoadoutAnywhereWaiting, Text::LoadoutAnywhereFailed};
Switch g_outfits{"Loadout outfits", &kOutfitSet, Text::LoadoutOutfitsOn, Text::LoadoutOutfitsOff,
    Text::LoadoutOutfitsWaiting, Text::LoadoutOutfitsFailed};
Switch g_scooter_boats{"Scooter Bros boats", &kScooterBoatSet, Text::ScooterBoatsOn, Text::ScooterBoatsOff,
    Text::ScooterBoatsWaiting, Text::ScooterBoatsFailed};
Switch* const g_switches[]{&g_weapons, &g_outfits, &g_scooter_boats};

Switch& of(Toggle toggle) noexcept {
    switch (toggle) {
    case Toggle::Outfits: return g_outfits;
    case Toggle::ScooterBoats: return g_scooter_boats;
    default: return g_weapons;
    }
}

class GameMemory final : public MemoryAccess {
public:
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        return game_memory::read(address, out, size);
    }
    bool write(std::uintptr_t address, const void* in, std::size_t size) const noexcept override {
        return game_memory::write(address, in, size);
    }
};

void note(const Switch& s, const std::string& line) {
    gta6master_log::write(std::string(s.label) + " (set " + s.set->name + "): " + line);
}

std::string hex(std::uintptr_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string bytes(const std::uint8_t (&value)[kMaxSiteBytes], std::uint32_t length) {
    constexpr std::uint32_t kShown = 8;
    std::string out;
    for (std::uint32_t i = 0; i < length && i < kShown; ++i) {
        char text[4];
        std::snprintf(text, sizeof(text), i ? " %02X" : "%02X", value[i]);
        out += text;
    }
    if (length > kShown) out += " ... (" + std::to_string(length) + " bytes)";
    return out;
}

std::string describe_report(const Report& report) {
    std::string line = describe(report.outcome);
    if (report.code.failure) line += std::string(" (") + report.code.failure + ")";
    if (report.code.program) {
        line += ". program " + hex(report.code.program);
        if (report.code.base) line += ", code " + hex(report.code.base) + " size " + hex(report.code.size);
    }
    const std::size_t count = report.set ? report.set->count : 0;
    for (std::size_t i = 0; i < count && i < kMaxSites; ++i) {
        const auto& site = report.sites[i];
        if (site.state == SiteState::Unknown) continue;
        line += std::string("; ") + report.set->sites[i].name + " at " + hex(site.address) + ": " +
            describe(site.state);
        if (site.state == SiteState::Mismatch) {
            char detail[96];
            std::snprintf(detail, sizeof(detail), " at code offset 0x%06X (expected %02X, found %02X)",
                          site.mismatch_offset, site.expected, site.found);
            line += detail;
        }
        if (site.state != SiteState::Unreadable)
            line += ", bytes " + bytes(site.before, site.length) + " -> " + bytes(site.after, site.length) + (site.wrote ? " (written)" : "");
    }
    return line + ".";
}

struct Attempt {
    bool ran{};             // the scope ran the body
    script_call::Result scope{script_call::Result::Unavailable};
    Report report;
};

// One verified apply or restore of one set. The program is found and every byte checked again
// inside the scope, right before any write; nothing found earlier is trusted.
Attempt attempt(const PatchSet& set, bool enable) {
    Attempt out;
    out.report.set = &set;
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
        out.report = set_patch_in_context(GameMemory{}, context, set, enable);
        out.ran = true;
        return true;
    };
    out.scope = script_call::invoke_scope(set.name, body);
    return out;
}

void apply(Switch& s) {
    const auto result = attempt(*s.set, true);
    if (!result.ran || result.scope != script_call::Result::Ok) {
        note(s, std::string("could not run the check: ") + script_call::describe(result.scope) +
             (script_call::usable() ? "; trying again later." : "; switched off."));
        if (!script_call::usable()) {
            s.enabled.store(false, std::memory_order_release);
            game_features::report_status(s.failed);
        }
        return;
    }
    const auto& report = result.report;
    switch (report.outcome) {
    case Outcome::Changed:
        note(s, std::string(s.applied ? "re-applied (the code held the original bytes again): " : "on: ") +
             describe_report(report));
        s.applied = true;
        s.program = report.code.program;
        s.waiting_reported = false;
        game_features::report_status(s.on);
        return;
    case Outcome::AlreadyInState:
        if (!s.applied || s.program != report.code.program) {
            note(s, "on: the code already held the patched bytes (left by an earlier session?); keeping it: " +
                 describe_report(report));
            game_features::report_status(s.on);
        }
        s.applied = true;
        s.program = report.code.program;
        s.waiting_reported = false;
        return;
    case Outcome::NotLoaded:
        if (s.applied)
            note(s, std::string("gamemodes is no longer loaded; the patched code is gone, waiting to patch it again (") +
                 (report.code.failure ? report.code.failure : "") + ").");
        s.applied = false;
        s.program = 0;
        if (!s.waiting_reported) {
            note(s, std::string("waiting: ") + describe_report(report));
            game_features::report_status(s.waiting);
            s.waiting_reported = true;
        }
        return;
    case Outcome::RevertFailed:
        note(s, "FAILED, and the code could not be put back completely: " + describe_report(report) +
             " Trying to restore it now.");
        s.applied = true;  // a later restore (switch off, shutdown) tries again
        s.program = report.code.program;
        break;
    default:
        note(s, "NOT switched on: " + describe_report(report));
        s.applied = false;
        s.program = 0;
        break;
    }
    s.enabled.store(false, std::memory_order_release);
    s.last_desired = false;
    game_features::report_status(s.failed);
    if (s.applied) {
        const auto retry = attempt(*s.set, false);
        note(s, std::string("restore after the failure: ") + script_call::describe(retry.scope) + ", " +
             (retry.ran ? describe_report(retry.report) : std::string("not run.")));
        if (retry.ran && (retry.report.outcome == Outcome::Changed || retry.report.outcome == Outcome::AlreadyInState))
            s.applied = false;
    }
}

// Returns true when nothing of this set is left in the game's code.
bool restore(Switch& s, const char* why) {
    const auto result = attempt(*s.set, false);
    if (!result.ran || result.scope != script_call::Result::Ok) {
        note(s, std::string("restore (") + why + ") could not run: " + script_call::describe(result.scope) + ".");
        return false;
    }
    const auto& report = result.report;
    switch (report.outcome) {
    case Outcome::Changed:
        note(s, std::string("off (") + why + "), original bytes restored: " + describe_report(report));
        break;
    case Outcome::AlreadyInState:
        note(s, std::string("off (") + why + "), the code already held the original bytes: " + describe_report(report));
        break;
    case Outcome::NotLoaded:
        note(s, std::string("off (") + why + "), gamemodes is not loaded, nothing to restore: " + describe_report(report));
        break;
    case Outcome::RevertFailed:
    case Outcome::WriteFailed:
    case Outcome::Unreadable:
        note(s, std::string("restore (") + why + ") FAILED, will try again: " + describe_report(report));
        return false;
    default:
        // The code no longer looks like ours or gamemodes'; writing anything there would be blind.
        note(s, std::string("off (") + why + "), NOT restored because the code did not match: " + describe_report(report));
        break;
    }
    s.applied = false;
    s.program = 0;
    return true;
}

void tick_switch(Switch& s, ULONGLONG now) {
    const bool desired = s.enabled.load(std::memory_order_acquire);
    const bool changed = desired != s.last_desired;
    s.last_desired = desired;
    if (!desired) {
        s.waiting_reported = false;
        if (!s.applied || (!changed && now - s.last_attempt < kRetryMs)) return;
        s.last_attempt = now;
        if (restore(s, "switched off")) game_features::report_status(s.off);
        return;
    }
    if (!changed && now - s.last_attempt < (s.applied ? kCheckAppliedMs : kRetryMs)) return;
    s.last_attempt = now;
    if (!available()) {
        s.enabled.store(false, std::memory_order_release);
        s.last_desired = false;
        note(s, "switched off: script_call is not usable.");
        game_features::report_status(s.failed);
        return;
    }
    apply(s);
}

}  // namespace

bool available() noexcept { return native_invoker::ready() && script_call::usable(); }

bool enabled(Toggle toggle) noexcept { return of(toggle).enabled.load(std::memory_order_acquire); }

namespace {
void store(Switch& s, bool value) noexcept {
    if (s.enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(std::string(s.label) + (value ? ": switch on requested." : ": switch off requested."));
}

Wanted wanted() noexcept { return {enabled(Toggle::Weapons), enabled(Toggle::Outfits)}; }
bool wanted_ok() noexcept { return wanted() == consistent(wanted()); }
}  // namespace

bool set_enabled(Toggle toggle, bool value) noexcept {
    if (value && !available()) return false;
    if (toggle == Toggle::ScooterBoats) {
        store(of(toggle), value);
        return true;
    }
    const auto next = wanted_after(wanted(), toggle == Toggle::Outfits, value);
    store(g_weapons, next.weapons);  // weapons first: outfits only counts once it is wanted
    store(g_outfits, next.outfits);
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const auto now = GetTickCount64();
    for (auto* s : g_switches) {
        tick_switch(*s, now);
        // Weapons may have switched itself off (not available, code mismatch): outfits goes with it.
        if (s == &g_weapons && !wanted_ok()) store(g_outfits, false);
    }
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    for (auto* s : g_switches) {
        s->enabled.store(false, std::memory_order_release);
        if (s->applied) {
            try {
                restore(*s, "trainer closing");
            } catch (...) {
            }
        }
        s->applied = false;
        s->program = 0;
        s->last_desired = false;
        s->waiting_reported = false;
    }
}

}  // namespace loadout_anywhere
