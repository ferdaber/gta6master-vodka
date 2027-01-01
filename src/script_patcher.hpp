#pragma once

#include "carried.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "script_call.hpp"
#include "script_code.hpp"
#include "script_context.hpp"
#include "script_patch.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

// Applies and restores one script_patch::Set in the loaded program. Game script thread only.
//
// Every write happens inside script_call::invoke_scope, after the program hash, the code size and all
// complete windows were read again there; patching is all or nothing, and a round counts only when a
// read-back confirms it. Each problem is logged once, until it changes.
namespace script_patch {

inline std::string hex(std::uintptr_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

template <typename Set>
class Patcher {
public:
    using Look = typename Set::Look;
    using Plan = typename Set::Plan;

    // Newly: written (also by an earlier round that could not be confirmed), or adopted from an earlier session.
    enum class Applied { No, Newly, Already };

    // `writes_off` is set after a failed protection restore, and stops all writes until the game restarts.
    Patcher(const char* name, Carried writes_off) noexcept : name_(name), writes_off_(writes_off) {}

    void note(const std::string& line) const { gta6master_log::write(std::string(name_) + ": " + line); }

    void problem(const std::string& text) {
        if (text == last_problem_) return;
        if (!text.empty()) note(text);
        last_problem_ = text;
    }

    [[nodiscard]] bool holds_patch() const noexcept { return tracked_.program != 0; }
    // Drops the wait after a failed write, and logs the current problem again.
    void retry_now() noexcept {
        next_write_ = 0;
        last_problem_.clear();
    }

    // Makes `program` hold the patched bytes.
    Applied apply(std::uintptr_t program, std::uint64_t now) {
        const auto look = read_look(program);
        const auto plan = Set::plan_round(look, true, writes_allowed());
        if (plan.refusal != Refusal::None) {
            problem(refusal_text(look, plan));
            return Applied::No;
        }
        const bool same = Set::same_code(tracked_, program, look);
        if (plan.writes()) {
            if (tracked_.program && !same) {
                note("the script was reloaded; patching it again.");
                tracked_ = {};
                next_write_ = 0;
            }
            return write_round(program, true, now) ? Applied::Newly : Applied::No;
        }
        last_problem_.clear();
        if (same && !unconfirmed_) return Applied::Already;
        // Otherwise left by an earlier session of the trainer: ours to restore on off.
        unconfirmed_ = false;
        tracked_ = {program, look.code_base};
        note("patched: all sites already held the patched bytes.");
        return Applied::Newly;
    }

    // Puts the original bytes back into the patched program, from its cached address alone.
    // `running(program)` says whether the game still runs it; asked only when it cannot be read.
    // Until holds_patch() is false there is something left to restore. True: the program holds the
    // original bytes again, and this or an unconfirmed earlier round wrote.
    template <typename Running>
    bool restore(std::uint64_t now, Running&& running) {
        const auto look = read_look(tracked_.program);
        bool wrote = false;
        switch (Set::cleanup_step(tracked_, look, look.header_read || running(tracked_.program))) {
        case Cleanup::Done:
            if (look.program_hash == Set::kProgramHash && look.code_base == tracked_.code_base) {
                note("restored: all sites hold the original bytes.");
                wrote = unconfirmed_;
            } else {
                note("the patched program is gone (scripts reloaded); nothing to restore.");
            }
            break;
        case Cleanup::Write:
            if (!write_round(tracked_.program, false, now)) return false;
            wrote = true;
            break;
        case Cleanup::Wait:
            problem("cannot restore yet, trying again later: " + refusal_text(look, Set::plan_round(look, false, true)));
            return false;
        }
        forget();
        return wrote;
    }

    void forget() noexcept {
        tracked_ = {};
        unconfirmed_ = false;
        next_write_ = 0;
        last_problem_.clear();
    }

private:
    static constexpr std::uint64_t kWriteRetryMs = 2000;

    [[nodiscard]] bool writes_allowed() const noexcept { return !carried::get(writes_off_); }

    // One locked round: looks again inside the lock, plans, writes and reads back.
    struct Round {
        std::uintptr_t program{};
        bool want_patched{};
        bool ran{};
        Look before{}, after{};
        Plan plan{};
        typename Set::WriteOutcome outcome{};
        std::array<script_code::CodeByteWrite, Set::kCount> code{}, rollback{};
        std::array<bool, Set::kCount> attempted{};
        bool protection_ok{true};
        [[nodiscard]] bool wrote() const noexcept {
            for (const bool a : attempted)
                if (a) return true;
            return false;
        }
    };

    // Plain guarded reads, no allocation: also used inside the VM lock.
    static Look read_look(std::uintptr_t program) noexcept {
        Look look;
        std::uint64_t base = 0;
        look.header_read = program >= 0x10000 &&
            game_memory::read(program + script_context::kProgramHashOffset, look.program_hash) &&
            game_memory::read(program + script_code::kProgramCodeOffset, base) &&
            game_memory::read(program + script_code::kProgramCodeSizeOffset, look.code_size);
        look.code_base = static_cast<std::uintptr_t>(base);
        // Only read inside the program's own code.
        if (!look.header_read || look.program_hash != Set::kProgramHash || look.code_size != Set::kCodeSize)
            return look;
        look.windows_read = true;
        for (std::size_t i = 0; i < Set::kCount && look.windows_read; ++i)
            look.windows_read = game_memory::read(look.code_base + Set::kSites[i].window_offset,
                                                  look.windows[i].data(), Set::kSites[i].window_size);
        return look;
    }

    script_call::Result run_round(Round& r) const noexcept {
        auto body = [this, &r]() noexcept -> bool {
            r.ran = true;
            r.before = read_look(r.program);
            r.plan = Set::plan_round(r.before, r.want_patched, writes_allowed());
            r.outcome = Set::run_writes(r.plan, r.want_patched, [&r](std::size_t i, bool patched) noexcept {
                const auto& site = Set::kSites[i];
                const auto& from = patched ? site.original : site.patched;
                const auto& to = patched ? site.patched : site.original;
                const bool undo = r.attempted[i];
                r.attempted[i] = true;
                auto& w = undo ? r.rollback[i] : r.code[i];
                w = script_code::write_code(r.before.code_base + site.patch_offset, from.data(), to.data(),
                                            site.patch_size);
                if (w.changed && !w.restored) r.protection_ok = false;
                return w.wrote;
            }, [&r]() noexcept { return !r.protection_ok; });
            r.after = read_look(r.program);
            return true;
        };
        return script_call::invoke_scope(name_, body);
    }

    static const char* site_name(SiteState state) noexcept {
        return state == SiteState::Original ? "original" : state == SiteState::Patched ? "patched" : "unexpected";
    }

    static std::string patch_bytes(const Look& look, std::size_t i) {
        if (!look.windows_read) return "unread";
        std::string text;
        for (std::size_t n = 0; n < Set::kSites[i].patch_size; ++n) {
            char byte[4];
            std::snprintf(byte, sizeof(byte), n ? " %02X" : "%02X",
                          look.windows[i][Set::patch_index(Set::kSites[i]) + n]);
            text += byte;
        }
        return text;
    }

    static std::string round_text(const Round& r, script_call::Result result) {
        std::string text = "program " + hex(r.program) + " code " + hex(r.before.code_base);
        for (std::size_t i = 0; i < Set::kCount; ++i) {
            text += std::string(", ") + Set::kSites[i].name + " at " +
                hex(r.before.code_base ? r.before.code_base + Set::kSites[i].patch_offset : 0) + " " +
                patch_bytes(r.before, i) + " -> " + patch_bytes(r.after, i);
            if (r.attempted[i] && r.code[i].failure) text += std::string(" (write failed: ") + r.code[i].failure + ")";
            if (r.outcome.rolled_back[i]) text += " (put back)";
            for (const auto* w : {&r.code[i], &r.rollback[i]})
                if (w->changed && !w->restored)
                    text += std::string(" (page protection NOT restored, now ") +
                        script_code::protect_name(w->protect_after) + ")";
        }
        if (r.plan.refusal != Refusal::None) text += std::string(", refused: ") + describe(r.plan.refusal);
        return text + ", result=" + script_call::describe(result);
    }

    // Why nothing can be written to the program `look` was read from, with what each site holds.
    static std::string refusal_text(const Look& look, const Plan& plan) {
        std::string text = std::string("refused, nothing written: ") + describe(plan.refusal);
        if (plan.refusal == Refusal::WrongSize) text += " (" + hex(look.code_size) + ")";
        if (look.windows_read)
            for (std::size_t i = 0; i < Set::kCount; ++i)
                text += std::string("; ") + Set::kSites[i].name + " " +
                    site_name(Set::classify_site(Set::kSites[i], look.windows[i])) + ", bytes " + patch_bytes(look, i);
        return text + ".";
    }

    // Runs a round when the script thread may write and the last attempt is long enough ago. Returns
    // true when a read-back confirms the wanted state.
    bool write_round(std::uintptr_t program, bool want_patched, std::uint64_t now) {
        if (!script_call::usable()) {
            problem("cannot write: script_call is unavailable or latched off.");
            return false;
        }
        if (!writes_allowed()) {
            problem(std::string("cannot write: ") + describe(Refusal::CodeWritesOff) + ".");
            return false;
        }
        if (now < next_write_) return false;
        Round r;
        r.program = program;
        r.want_patched = want_patched;
        const auto result = run_round(r);
        if (!r.protection_ok) carried::set(writes_off_);
        // Whatever was written may still be there, also after a failure: remember where.
        if (r.wrote()) tracked_ = {r.program, r.before.code_base};
        const bool done = result == script_call::Result::Ok && r.ran && !r.outcome.failed && r.protection_ok &&
            Set::confirmed(r.after, want_patched);
        if (done) unconfirmed_ = false;
        else if (r.wrote()) unconfirmed_ = true;
        if (done) {
            next_write_ = 0;
            last_problem_.clear();
            note((want_patched ? "patched: " : "restored: ") + round_text(r, result) + ".");
        } else {
            next_write_ = now + kWriteRetryMs;
            problem((want_patched ? "patching failed: " : "restoring failed: ") + round_text(r, result) + ".");
        }
        return done;
    }

    const char* name_;  // log prefix and script_call caller
    Carried writes_off_;
    Tracked tracked_;
    bool unconfirmed_{};  // a round wrote, but its result was not confirmed
    std::uint64_t next_write_{};
    std::string last_problem_;
};

}  // namespace script_patch
