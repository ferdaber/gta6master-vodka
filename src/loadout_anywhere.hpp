#pragma once

#include "script_context.hpp"
#include "script_statics.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// Loadout anywhere (EXPERIMENTAL, Weapons tab). The game has two weapon-wheel controllers in the
// script program gamemodes (947d998bd81f7ac1_17ca1d94): the plain wheel (T797) and the loadout
// wheel (T5819, R2/L2 cycle through every owned weapon in a slot). Both answer the same wheel-open
// request; complementary predicates decide which one takes it, and the loadout one only does when
// the player is in an owned vehicle (spec: re-kit/reports/loadout-swap-anywhere.md, "RESULT").
//
// The switch patches the "no vehicle" branch of both predicates in the LIVE BYTECODE, so on foot
// the loadout wheel takes the request and the plain one declines it:
//     f_00819c (T5819) code offset 0x0081FD: push 0 (op 33, raw DD 0B) -> push 1 (op 34, raw 1A 90)
//     f_0d9219 (T797)  code offset 0x0D927A: the same
// Raw opcode = op * inverse(0x3315) mod 2^16, so each op has exactly one 2-byte encoding; both are
// 2-byte instructions with no operands, so the patch changes no length or alignment.
//
// Where the code lives [confirmed by disassembly]: the VM's call setup (RVA 0x03DE2390, called from
// script_call 0x03DE1F10) stores the frame's instruction pointer as `code_offset + [program + 0xE8]`
// and turns it back into an offset as `ip - [program + 0xE8]` (0x03DE24C8), so a program's code is
// one contiguous block at the pointer in Program+0xE8, addressed by code offset. The runtime
// Program object keeps the file header layout (hash +0x10, code size +0xF8, import table +0x148).
//
// Safety: nothing is written unless the program hash, the code size and two signature windows
// around each site (taken from the cached script file; the context window occurs exactly twice in
// the whole code block, at these two sites) match, and each 2-byte site holds exactly the original
// or the patched bytes. Both sites change or neither: a failed second write reverts the first.
//
// Pure logic over a MemoryAccess, so it is tested on fake memory (tests/loadout_anywhere.cpp).
namespace loadout_anywhere {

inline constexpr std::uint32_t kProgramHash = 0x17CA1D94u;           // gamemodes
inline constexpr std::uintptr_t kProgramHashOffset = 0x10;           // u32
inline constexpr std::uintptr_t kProgramCodeOffset = 0xE8;           // u64: code block
inline constexpr std::uintptr_t kProgramCodeSizeOffset = 0xF8;       // u32
inline constexpr std::uint32_t kCodeSize = 0x002EDE2Du;              // gamemodes in build 1.0.2.1

inline constexpr std::size_t kSiteBytes = 2;
inline constexpr std::uint8_t kOriginal[kSiteBytes]{0xDD, 0x0B};     // push 0
inline constexpr std::uint8_t kPatched[kSiteBytes]{0x1A, 0x90};      // push 1

// Raw bytes of the cached script file (re-kit/cache/story000_scripts/947d998bd81f7ac1_17ca1d94.bin,
// file offset = 0x180 + code offset). Both predicates have identical bodies with relative branches,
// so the windows are the same for both sites.
// Function entry: enter_ex args=2 locs=16; ldarg.0; brnotnull; push 0; br.
inline constexpr std::uint8_t kPrologue[22]{
    0xD6, 0x96, 0x4F, 0xC4, 0xA7, 0xB6, 0x7A, 0x08, 0x14, 0xB7, 0x39,
    0x94, 0xA7, 0xB6, 0xDD, 0x0B, 0x2C, 0x95, 0x34, 0xF1, 0xA7, 0xB6};
// From the br.s after the entity-exists Native up to the next callnative: br.s; push 0; brtrue.s;
// [push 0 = the site, at index 8]; br; ldarg.0; push.i32 0x45EEBD7D; stackalloc; stind.i32; push 3.
// No callnative, call or type-token operand is inside, in case the loader rewrites those.
inline constexpr std::uint8_t kContextWindow[33]{
    0x69, 0x19, 0xAA, 0xDD, 0x0B, 0xD7, 0x32, 0x08, 0xDD, 0x0B, 0x2C, 0x95, 0x77, 0xF1, 0xA7, 0xB6, 0x7A,
    0x08, 0xF6, 0xC2, 0xD4, 0x05, 0x41, 0x8F, 0xB0, 0x17, 0xE0, 0x5E, 0x67, 0x67, 0x85, 0x94, 0x98};
inline constexpr std::uint32_t kContextSiteIndex = 8;

struct Window {
    std::uint32_t start;  // code offset
    const std::uint8_t* bytes;
    std::uint32_t size;
};

struct Site {
    const char* name;
    std::uint32_t code_offset;
    Window prologue;
    Window context;  // contains the site
};

inline constexpr std::size_t kSiteCount = 2;
inline constexpr Site kSites[kSiteCount]{
    {"f_00819c+0x0081FD", 0x0081FDu, {0x00819Cu, kPrologue, sizeof(kPrologue)},
        {0x0081F5u, kContextWindow, sizeof(kContextWindow)}},
    {"f_0d9219+0x0D927A", 0x0D927Au, {0x0D9219u, kPrologue, sizeof(kPrologue)},
        {0x0D9272u, kContextWindow, sizeof(kContextWindow)}},
};

constexpr bool sites_consistent() noexcept {
    for (const auto& site : kSites) {
        if (site.context.start + kContextSiteIndex != site.code_offset) return false;
        if (site.context.bytes[kContextSiteIndex] != kOriginal[0] ||
            site.context.bytes[kContextSiteIndex + 1] != kOriginal[1]) return false;
        if (site.context.start + site.context.size > kCodeSize || site.prologue.start + site.prologue.size > kCodeSize)
            return false;
        if (site.prologue.start + site.prologue.size > site.context.start) return false;
    }
    return true;
}
static_assert(sites_consistent());

class MemoryAccess : public script_context::MemoryReader {
public:
    // Copies `size` bytes in; false when the write failed (nothing or part of it may be written).
    // Must not fault.
    virtual bool write(std::uintptr_t address, const void* in, std::size_t size) const noexcept = 0;
};

struct Code {
    std::uintptr_t program{};
    std::uintptr_t base{};
    std::uint32_t size{};
    const char* failure{};  // literal; null when the code block was found
};

// Reads the code block of `program` and checks that it is gamemodes of this build.
[[nodiscard]] inline Code resolve_code(const script_context::MemoryReader& reader, std::uintptr_t program) noexcept {
    Code out;
    out.program = program;
    std::uint32_t hash = 0;
    if (program < 0x10000 || !script_context::read_value(reader, program + kProgramHashOffset, hash)) {
        out.failure = "the program object could not be read";
        return out;
    }
    if (hash != kProgramHash) {
        out.failure = "the program object is not gamemodes (hash differs)";
        return out;
    }
    if (!script_context::read_value(reader, program + kProgramCodeOffset, out.base) ||
        !script_context::read_value(reader, program + kProgramCodeSizeOffset, out.size)) {
        out.failure = "the program's code pointer or size could not be read";
        return out;
    }
    if (out.base < 0x10000 || (out.base >> 47) != 0) {
        out.failure = "the program's code pointer is not a user-mode address";
        return out;
    }
    if (out.size != kCodeSize) {
        out.failure = "the program's code size is not the one of build 1.0.2.1";
        return out;
    }
    return out;
}

enum class SiteState : std::uint8_t { Unknown, Original, Patched, Mismatch, Unreadable };

struct SiteReport {
    std::uintptr_t address{};       // runtime address of the 2 site bytes
    SiteState state{};
    std::uint8_t before[kSiteBytes]{};
    std::uint8_t after[kSiteBytes]{};
    bool wrote{};                    // this call changed the site (and did not undo it)
    // For Mismatch: code offset of the first differing byte, what was expected and what was found.
    std::uint32_t mismatch_offset{};
    std::uint8_t expected{};
    std::uint8_t found{};
};

namespace detail {

inline bool check_window(const script_context::MemoryReader& reader, std::uintptr_t base, const Window& window,
                         std::uint32_t skip_offset, SiteReport& report) noexcept {
    std::uint8_t buffer[64]{};
    if (window.size > sizeof(buffer) || !reader.read(base + window.start, buffer, window.size)) {
        report.state = SiteState::Unreadable;
        return false;
    }
    for (std::uint32_t i = 0; i < window.size; ++i) {
        const std::uint32_t offset = window.start + i;
        if (offset >= skip_offset && offset < skip_offset + kSiteBytes) continue;  // the site, checked apart
        if (buffer[i] != window.bytes[i]) {
            report.state = SiteState::Mismatch;
            report.mismatch_offset = offset;
            report.expected = window.bytes[i];
            report.found = buffer[i];
            return false;
        }
    }
    return true;
}

}  // namespace detail

// Checks both windows of a site and classifies its 2 bytes. No writes.
[[nodiscard]] inline SiteState inspect(const script_context::MemoryReader& reader, std::uintptr_t base,
                                       const Site& site, SiteReport& report) noexcept {
    report = {};
    report.address = base + site.code_offset;
    if (!detail::check_window(reader, base, site.prologue, site.code_offset, report) ||
        !detail::check_window(reader, base, site.context, site.code_offset, report))
        return report.state;
    if (!reader.read(report.address, report.before, kSiteBytes)) return report.state = SiteState::Unreadable;
    std::memcpy(report.after, report.before, kSiteBytes);
    if (std::memcmp(report.before, kOriginal, kSiteBytes) == 0) return report.state = SiteState::Original;
    if (std::memcmp(report.before, kPatched, kSiteBytes) == 0) return report.state = SiteState::Patched;
    report.state = SiteState::Mismatch;
    report.mismatch_offset = site.code_offset;
    report.expected = kOriginal[0];
    report.found = report.before[0];
    if (report.before[0] == kOriginal[0] || report.before[0] == kPatched[0]) {
        report.mismatch_offset = site.code_offset + 1;
        report.expected = report.before[0] == kOriginal[0] ? kOriginal[1] : kPatched[1];
        report.found = report.before[1];
    }
    return report.state;
}

enum class Outcome : std::uint8_t {
    Changed,         // every site now holds the target bytes, at least one was written
    AlreadyInState,  // every site already held the target bytes; nothing was written
    NotLoaded,       // no script context runs gamemodes (main menu, loading); nothing written
    BadProgram,      // resolve_code failed; nothing was read at the sites, nothing written
    Mismatch,        // a site or its signature did not match; nothing was written
    Unreadable,      // a site could not be read; nothing was written
    WriteFailed,     // a write failed or did not stick; every site this call wrote was put back
    RevertFailed,    // as WriteFailed, but putting a site back failed too: the code is half patched
};

struct Report {
    Outcome outcome{Outcome::BadProgram};
    Code code;
    SiteReport sites[kSiteCount];
    std::size_t failed_site{kSiteCount};  // index of the site that stopped the call, if any
};

namespace detail {

enum class WriteResult : std::uint8_t { Ok, NotAttempted, Failed };

// Writes `to` over a site that must hold exactly `from` right now (re-read just before; otherwise
// nothing is written), then reads it back. Leaves `report.after` as read back.
inline WriteResult write_site(const MemoryAccess& memory, SiteReport& report, const std::uint8_t (&from)[kSiteBytes],
                              const std::uint8_t (&to)[kSiteBytes]) noexcept {
    std::uint8_t now[kSiteBytes]{};
    const bool readable = memory.read(report.address, now, kSiteBytes);
    if (!readable || std::memcmp(now, from, kSiteBytes) != 0) {
        if (readable) {
            std::memcpy(report.after, now, kSiteBytes);
            report.state = SiteState::Mismatch;  // the caller sets mismatch_offset
            report.expected = from[0];
            report.found = now[0];
        } else {
            report.state = SiteState::Unreadable;
        }
        return WriteResult::NotAttempted;
    }
    const bool written = memory.write(report.address, to, kSiteBytes);
    if (!memory.read(report.address, report.after, kSiteBytes)) return WriteResult::Failed;
    return written && std::memcmp(report.after, to, kSiteBytes) == 0 ? WriteResult::Ok : WriteResult::Failed;
}

// Puts a site back to `from` after this call wrote `to` there (or a write left it torn).
inline bool undo_site(const MemoryAccess& memory, SiteReport& report, const std::uint8_t (&from)[kSiteBytes]) noexcept {
    std::uint8_t now[kSiteBytes]{};
    if (!memory.read(report.address, now, kSiteBytes)) return false;
    if (std::memcmp(now, from, kSiteBytes) == 0) {
        std::memcpy(report.after, now, kSiteBytes);
        return true;
    }
    // Only bytes this call could have produced are overwritten: the target, or a torn mix of both.
    const auto& to = std::memcmp(from, kOriginal, kSiteBytes) == 0 ? kPatched : kOriginal;
    for (std::size_t i = 0; i < kSiteBytes; ++i)
        if (now[i] != from[i] && now[i] != to[i]) return false;
    // What counts is what the memory holds afterwards, whatever the write reported.
    (void)memory.write(report.address, from, kSiteBytes);
    if (!memory.read(report.address, report.after, kSiteBytes)) return false;
    return std::memcmp(report.after, from, kSiteBytes) == 0;
}

}  // namespace detail

// Patches (enable) or restores (disable) both sites of `program`, both or neither. Every site and
// signature is verified before anything is written; each write re-reads its site first and reads
// it back after. A site already in the target state is left alone.
[[nodiscard]] inline Report set_patch(const MemoryAccess& memory, std::uintptr_t program, bool enable) noexcept {
    Report report;
    report.code = resolve_code(memory, program);
    if (report.code.failure) return report;
    const SiteState from_state = enable ? SiteState::Original : SiteState::Patched;
    const auto& from = enable ? kOriginal : kPatched;
    const auto& to = enable ? kPatched : kOriginal;
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        const auto state = inspect(memory, report.code.base, kSites[i], report.sites[i]);
        if (state == SiteState::Original || state == SiteState::Patched) continue;
        report.outcome = state == SiteState::Unreadable ? Outcome::Unreadable : Outcome::Mismatch;
        report.failed_site = i;
        return report;
    }
    bool any = false;
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        auto& site = report.sites[i];
        if (site.state != from_state) continue;
        const auto result = detail::write_site(memory, site, from, to);
        if (result == detail::WriteResult::Ok) {
            site.wrote = true;
            any = true;
            continue;
        }
        if (result == detail::WriteResult::NotAttempted && site.state == SiteState::Mismatch)
            site.mismatch_offset = kSites[i].code_offset;
        // Undo: this site if a write was attempted (it may be torn), then every site written before,
        // newest first.
        report.failed_site = i;
        bool reverted = result == detail::WriteResult::NotAttempted || detail::undo_site(memory, site, from);
        for (std::size_t j = i; j-- > 0;) {
            auto& earlier = report.sites[j];
            if (!earlier.wrote) continue;
            if (detail::undo_site(memory, earlier, from)) earlier.wrote = false;
            else reverted = false;
        }
        report.outcome = reverted ? Outcome::WriteFailed : Outcome::RevertFailed;
        return report;
    }
    report.outcome = any ? Outcome::Changed : Outcome::AlreadyInState;
    return report;
}

// The whole step for one script context (from find_script_context_for_programs({kProgramHash})):
// finds gamemodes by its hash (the root program or exactly one import record naming it) and runs
// set_patch on it. `context` 0 means no context runs gamemodes.
[[nodiscard]] inline Report set_patch_in_context(const MemoryAccess& memory, std::uintptr_t context,
                                                 bool enable) noexcept {
    Report report;
    if (!context) {
        report.outcome = Outcome::NotLoaded;
        return report;
    }
    const auto where = script_statics::locate(memory, context, kProgramHash);
    if (!where.ok() || !where.program) {
        report.outcome = Outcome::NotLoaded;
        report.code.failure = where.failure ? where.failure : "gamemodes was not found in the context";
        return report;
    }
    return set_patch(memory, where.program, enable);
}

[[nodiscard]] constexpr const char* describe(Outcome outcome) noexcept {
    switch (outcome) {
    case Outcome::Changed: return "changed";
    case Outcome::AlreadyInState: return "already in that state, nothing written";
    case Outcome::NotLoaded: return "gamemodes is not loaded, nothing written";
    case Outcome::BadProgram: return "program check failed, nothing written";
    case Outcome::Mismatch: return "bytes did not match, nothing written";
    case Outcome::Unreadable: return "a site could not be read, nothing written";
    case Outcome::WriteFailed: return "a site changed underneath or a write failed; every site written was put back";
    case Outcome::RevertFailed: return "a write failed and putting a site back failed too: the code is half patched";
    }
    return "?";
}

[[nodiscard]] constexpr const char* describe(SiteState state) noexcept {
    switch (state) {
    case SiteState::Unknown: return "not checked";
    case SiteState::Original: return "original";
    case SiteState::Patched: return "patched";
    case SiteState::Mismatch: return "MISMATCH";
    case SiteState::Unreadable: return "unreadable";
    }
    return "?";
}

}  // namespace loadout_anywhere
