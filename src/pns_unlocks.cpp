#include "pns_unlocks.hpp"

#include "cheat_features.hpp"
#include "fault_guard.hpp"
#include "game_features.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

// See pns_unlocks.hpp. The menu thread only queues a request and reads the cached state; every read of
// game memory and the Earn call run on the game script thread, from tick().
namespace pns_unlocks {
namespace {

constexpr std::uint32_t kCheatsProgramHash = 0xC3607FD5u;
constexpr std::uint32_t kGamemodesProgramHash = 0x17CA1D94u;

using EarnFn = void (*)(void* manager, const EarnRecord* record, std::uint32_t ctx);

// Written on the script thread, read by the menu thread.
std::mutex g_mutex;          // guards g_hashes
HashStatus g_hashes[kHashCount]{};
std::atomic<int> g_job[kGroupCount]{{static_cast<int>(Job::Idle)}, {static_cast<int>(Job::Idle)}};
std::atomic<int> g_request{-1};               // the group the menu asked for, or -1
std::atomic<std::uint64_t> g_asked_ms{};      // when the page last read a status
std::atomic<bool> g_stopping{};
// Set when a body faulted: no further Earn call this session.
std::atomic<bool> g_faulted{};

// Script thread only.
std::uint64_t g_last_poll_ms{};
std::string g_last_status_line;

void note(const std::string& line) { gta6master_log::write("PNS: " + line); }

std::string hex(unsigned long long value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", value);
    return text;
}
std::string hex8(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}
std::string hex2(std::uint8_t value) {
    char text[8];
    std::snprintf(text, sizeof(text), "0x%02X", value);
    return text;
}

void set_job(Group group, Job job) noexcept {
    g_job[static_cast<std::size_t>(group)].store(static_cast<int>(job), std::memory_order_release);
}
Job job_of(Group group) noexcept {
    return static_cast<Job>(g_job[static_cast<std::size_t>(group)].load(std::memory_order_acquire));
}
void set_hash(std::size_t index, const HashStatus& status) {
    if (index >= kHashCount) return;
    std::lock_guard lock(g_mutex);
    g_hashes[index] = status;
}

EntryView view_of(const cheat_features::UnlockEntry& entry) noexcept {
    return EntryView{entry.readable, entry.registered, entry.flags_readable, entry.flags};
}

std::string entry_text(std::uint32_t hash, const cheat_features::UnlockEntry& entry) {
    std::string out = hex8(hash) + ": ";
    if (!entry.readable) return out + "table unreadable";
    if (!entry.registered) return out + "not registered";
    out += "registered, entry " + hex(entry.entry) + ", flags ";
    if (!entry.flags_readable) return out + "unreadable";
    return out + hex2(entry.flags) + " (unlocked " + ((entry.flags & kFlagUnlocked) ? "yes" : "no") + ", visible " +
           ((entry.flags & kFlagVisible) ? "yes" : "no") + ")";
}

// The manager and the globals around it, read once.
struct Globals {
    std::uintptr_t base{};
    std::uintptr_t text_start{};
    std::uintptr_t text_end{};
    std::uintptr_t manager_global{};        // decoded by cheat_features from the native's code
    std::uintptr_t expected_global{};       // base + 0x0A922F90
    bool manager_read{};
    std::uintptr_t manager{};
    bool counts_read{};
    std::uint32_t buckets{};
    std::uint32_t entries{};
    bool mode_read{};
    std::uint32_t mode{};
    bool restricted_read{};
    std::uint8_t restricted{};
    std::uintptr_t earn{};
    bool earn_in_text{};
    bool prologue_read{};
    std::uint8_t prologue[kPrologueSize]{};
    bool prologue_ok{};
};

Globals read_globals() noexcept {
    Globals g;
    g.base = cheat_features::image_base();
    g.text_start = cheat_features::text_start();
    g.text_end = cheat_features::text_end();
    g.manager_global = cheat_features::unlock_manager_global();
    if (g.base) {
        g.expected_global = g.base + kUnlockManagerGlobalRva;
        g.restricted_read = game_memory::read(g.base + kRestrictedByteRva, g.restricted);
        g.earn = g.base + kEarnRva;
        g.earn_in_text = earn_in_text(g.earn, g.text_start, g.text_end);
        if (g.earn_in_text) {
            g.prologue_read = game_memory::read(g.earn, g.prologue, kPrologueSize);
            g.prologue_ok = g.prologue_read && prologue_matches(g.prologue);
        }
    }
    if (g.manager_global) {
        g.manager_read = game_memory::read(g.manager_global, g.manager) && g.manager >= 0x10000;
        if (g.manager_read) {
            g.counts_read = game_memory::read(g.manager, g.buckets) && game_memory::read(g.manager + 4, g.entries);
            g.mode_read = game_memory::read(g.manager + kModeOffset, g.mode);
        }
    }
    return g;
}

std::string prologue_text(const Globals& g) {
    if (!g.prologue_read) return "unread";
    std::string out;
    for (std::size_t i = 0; i < kPrologueSize; ++i) {
        char b[4];
        std::snprintf(b, sizeof(b), "%02X", g.prologue[i]);
        out += (i ? " " : "") + std::string(b);
    }
    return out;
}

std::string globals_text(const Globals& g) {
    return "base " + hex(g.base) + ", .text " + hex(g.text_start) + ".." + hex(g.text_end) + ", manager global " +
           hex(g.manager_global) + " (expected " + hex(g.expected_global) + (g.manager_global == g.expected_global ? ", same" : ", DIFFERENT") +
           "), M " + (g.manager_read ? hex(g.manager) : std::string("unreadable")) + ", buckets " +
           (g.counts_read ? std::to_string(g.buckets) : std::string("?")) + ", entries " +
           (g.counts_read ? std::to_string(g.entries) : std::string("?")) + ", M+0x48 mode " +
           (g.mode_read ? hex(g.mode) : std::string("unreadable")) + ", restricted byte " +
           (g.restricted_read ? hex2(g.restricted) : std::string("unreadable")) + ", Earn " + hex(g.earn) +
           (g.earn_in_text ? " in .text" : " NOT in .text") + ", prologue " + prologue_text(g) +
           (g.prologue_ok ? " (matches)" : " (does NOT match)");
}

std::string g_reason;   // why the last single-hash unlock did not end in a change (script thread only)

Step refuse(std::uint32_t hash, const std::string& why) {
    note("unlock " + hex8(hash) + ": refused: " + why);
    g_reason = why;
    return Step::Refused;
}

// What happened inside the scope (filled there; logged afterwards).
struct BodyResult {
    const char* refusal{};        // a re-check inside the lock failed; Earn was not called
    bool called{};
    bool earn_faulted{};
    std::uint32_t fault_code{};
    bool after_readable{};
    std::uint8_t after{};
};

Step job_unlock(std::uint32_t hash) {
    g_reason.clear();
    const std::size_t index = hash_index(hash);
    if (index >= kHashCount) return refuse(hash, "not one of the four Pay 'n' Spray hashes");
    if (g_faulted.load(std::memory_order_acquire))
        return refuse(hash, "an earlier Earn call faulted; unlocks are off for this session");
    if (g_stopping.load(std::memory_order_acquire)) return refuse(hash, "the trainer is shutting down");

    const Globals g = read_globals();
    note("unlock " + hex8(hash) + ": " + globals_text(g));
    if (!g.base) return refuse(hash, "the game image base is not known");
    if (!g.manager_global) return refuse(hash, "the unlock manager global was not decoded at startup");
    if (g.manager_global != g.expected_global)
        return refuse(hash, "the decoded unlock manager global " + hex(g.manager_global) + " is not base + 0x0A922F90 = " +
                                hex(g.expected_global));
    if (!g.manager_read) return refuse(hash, "the unlock manager pointer could not be read");

    const auto before = cheat_features::read_unlock_entry(hash);
    set_hash(index, to_status(view_of(before)));
    note("unlock " + hex8(hash) + ": before: " + entry_text(hash, before));

    const Decision decision = decide_unlock(view_of(before), g.restricted_read, g.restricted, g.mode_read, g.mode);
    if (decision == Decision::AlreadyUnlocked) {
        note("unlock " + hex8(hash) + ": already unlocked (flags " + hex2(before.flags) + "); nothing done.");
        return Step::AlreadyUnlocked;
    }
    if (decision != Decision::Proceed) return refuse(hash, describe(decision));
    if (before.entry == 0) return refuse(hash, "the entry address is unknown");

    if (!g.earn_in_text) return refuse(hash, "Earn " + hex(g.earn) + " is not inside the image's .text range");
    if (!g.prologue_ok)
        return refuse(hash, "Earn's first 16 bytes (" + prologue_text(g) + ") differ from the retail exe");

    if (!script_call::usable()) return refuse(hash, "script_call is not usable (not found, or latched off)");
    const auto context =
        native_invoker::find_script_context_for_programs({kCheatsProgramHash, kGamemodesProgramHash}).context;
    if (!context) return refuse(hash, "the main story script context (c3607fd5 + 17ca1d94) was not found");

    const EarnRecord record = make_record(hash, before.flags);
    const auto earn = reinterpret_cast<EarnFn>(g.earn);
    const std::uintptr_t manager_global = g.manager_global;
    const std::uintptr_t manager_before = g.manager;
    const std::uintptr_t entry_before = before.entry;
    const std::uint8_t flags_before = before.flags;
    note("unlock " + hex8(hash) + ": calling Unlock_Earn(M " + hex(manager_before) + ", {hash " + hex8(record.hash) +
         ", newFlags " + hex(record.new_flags) + ", changedMask " + hex(record.changed_mask) + "}, ctx 0) at " + hex(g.earn) +
         " in context " + hex(context) + "; expected flags after " + hex2(expected_after(flags_before)) + ".");

    BodyResult body_result;
    // Inside the scope: no allocation, no logging. Re-check everything the decision used, then call.
    // Returns false only when Earn faulted (BodyFaulted, no exit on the borrowed thread).
    auto body = [&]() noexcept -> bool {
        std::uintptr_t manager{};
        if (!game_memory::read(manager_global, manager) || manager != manager_before) {
            body_result.refusal = "the unlock manager pointer changed before the call";
            return true;
        }
        std::uint8_t restricted{};
        std::uint32_t mode{};
        const auto now = cheat_features::read_unlock_entry(hash);
        const bool restricted_ok = game_memory::read(g.base + kRestrictedByteRva, restricted);
        const bool mode_ok = game_memory::read(manager + kModeOffset, mode);
        if (decide_unlock(view_of(now), restricted_ok, restricted, mode_ok, mode) != Decision::Proceed ||
            now.entry != entry_before || now.flags != flags_before) {
            body_result.refusal = "the entry, restricted byte or mode bits changed before the call";
            return true;
        }
        body_result.called = true;
        std::uint32_t code = 0;
        if (!fault_guard::guarded([&] { earn(reinterpret_cast<void*>(manager), &record, 0); }, &code)) {
            body_result.earn_faulted = true;
            body_result.fault_code = code;
            return false;
        }
        body_result.after_readable = game_memory::read(entry_before, body_result.after);
        return true;
    };
    const auto result = script_call::invoke_scope(context, "PNS", body);

    if (result == script_call::Result::BodyFaulted) {
        g_faulted.store(true, std::memory_order_release);
        const auto after = cheat_features::read_unlock_entry(hash);
        set_hash(index, to_status(view_of(after)));
        const std::string line = std::string("the scope body faulted") +
            (body_result.earn_faulted ? " inside Unlock_Earn (code " + hex8(body_result.fault_code) + ")" : "") +
            (body_result.called ? "" : " before Earn was called") + "; after: " + entry_text(hash, after) +
            "; unlocks are off for this session (the borrowed script thread was not returned).";
        note("unlock " + hex8(hash) + ": FAULT: " + line);
        g_reason = line;
        return Step::Faulted;
    }
    if (result != script_call::Result::Ok)
        return refuse(hash, std::string("the script scope could not be entered: ") + script_call::describe(result) +
                                " (Earn was not called; no unscoped fallback)");
    if (body_result.refusal) return refuse(hash, std::string(body_result.refusal) + " (checked inside the scope)");

    const auto after = cheat_features::read_unlock_entry(hash);
    set_hash(index, to_status(view_of(after)));
    const std::string change = hex2(flags_before) + " -> " +
        (after.flags_readable ? hex2(after.flags) : std::string("unreadable")) + " (inside scope: " +
        (body_result.after_readable ? hex2(body_result.after) : std::string("unreadable")) + ", expected " +
        hex2(expected_after(flags_before)) + ")";
    note("unlock " + hex8(hash) + ": Earn returned; flags " + change + "; after: " + entry_text(hash, after));
    if (after.registered && after.flags_readable && earn_succeeded(after.flags)) {
        note("unlock " + hex8(hash) + ": success.");
        return Step::Unlocked;
    } else {
        note("unlock " + hex8(hash) + ": NOT changed (re-read does not show both 0x02 and 0x04).");
        g_reason = "Earn returned but the flags did not change";
        return Step::NotChanged;
    }
}

// Re-reads the four flags (guarded copies of the unlock table; no script call, no heap scan). Logs only
// when what it saw changes.
void refresh_status() {
    std::string line = "status:";
    for (std::size_t i = 0; i < kHashCount; ++i) {
        const auto entry = cheat_features::read_unlock_entry(kHashes[i]);
        set_hash(i, to_status(view_of(entry)));
        line += std::string(i ? "," : "") + " " + hex8(kHashes[i]) + " ";
        if (!entry.readable) line += "table unreadable";
        else if (!entry.registered) line += "not registered";
        else if (!entry.flags_readable) line += "flags unreadable";
        else line += hex2(entry.flags);
    }
    if (line != g_last_status_line) {
        g_last_status_line = line;
        note(line);
    }
}

// One job: the group's hashes in order, each through job_unlock; already set flags are skipped and the
// first failure stops the group. The outcome goes to the footer and the log.
void job_unlock_group(Group group) {
    const GroupList list = group_list(group);
    note(std::string("group unlock (") + describe(group) + "): start.");
    GroupProgress progress;
    for (std::size_t i = 0; i < list.count; ++i) {
        const Step step = job_unlock(list.hashes[i]);
        const bool go = apply_step(progress, list.hashes[i], step);
        if (!go) {
            progress.reason = g_reason;
            break;
        }
    }
    const Outcome outcome = group_outcome(progress);
    note(std::string("group unlock (") + describe(group) + "): " + summarize(progress, list.count));
    set_job(group, succeeded(outcome) ? Job::Idle : Job::Failed);
    game_features::report_status(footer_text(group, outcome));
}

}  // namespace

Display status(Group group) noexcept {
    g_asked_ms.store(GetTickCount64(), std::memory_order_release);
    HashStatus hashes[kHashCount]{};
    {
        std::lock_guard lock(g_mutex);
        for (std::size_t i = 0; i < kHashCount; ++i) hashes[i] = g_hashes[i];
    }
    return display(row_state(hashes, group), job_of(group));
}

bool busy() noexcept {
    if (g_request.load(std::memory_order_acquire) >= 0) return true;
    for (std::size_t i = 0; i < kGroupCount; ++i)
        if (job_of(static_cast<Group>(i)) == Job::Running) return true;
    return false;
}

bool available() noexcept {
    return native_invoker::ready() && !g_faulted.load(std::memory_order_acquire) &&
           !g_stopping.load(std::memory_order_acquire) && script_call::usable() &&
           cheat_features::image_base() != 0 && cheat_features::unlock_manager_global() != 0;
}

bool request_unlock(Group group) {
    if (static_cast<std::size_t>(group) >= kGroupCount || !available() || busy()) return false;
    set_job(group, Job::Running);
    g_request.store(static_cast<int>(group), std::memory_order_release);
    return true;
}

void tick() noexcept {
    if (g_stopping.load(std::memory_order_acquire)) return;
    try {
        const int request = g_request.exchange(-1, std::memory_order_acq_rel);
        if (request >= 0 && request < static_cast<int>(kGroupCount)) {
            job_unlock_group(static_cast<Group>(request));
            g_last_poll_ms = GetTickCount64();
            refresh_status();
            return;
        }
        const std::uint64_t now = GetTickCount64();
        if (status_poll_due(now, g_asked_ms.load(std::memory_order_acquire), g_last_poll_ms)) {
            g_last_poll_ms = now;
            refresh_status();
        }
    } catch (...) {
        // A failed allocation must not take the game thread down; the job or the refresh is simply dropped.
        for (std::size_t i = 0; i < kGroupCount; ++i) {
            const auto group = static_cast<Group>(i);
            if (job_of(group) != Job::Running) continue;
            set_job(group, Job::Failed);
            try {
                game_features::report_status(footer_text(group, Outcome::Refused));
            } catch (...) {
            }
        }
    }
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_request.store(-1, std::memory_order_release);
    for (std::size_t i = 0; i < kGroupCount; ++i) set_job(static_cast<Group>(i), Job::Idle);
    std::lock_guard lock(g_mutex);
    for (auto& hash : g_hashes) hash = HashStatus{};
}

}  // namespace pns_unlocks
