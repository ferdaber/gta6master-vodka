#pragma once

#include "script_context.hpp"
#include "script_statics.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// Change loadout anywhere (Gameplay tab, "Loadout"): patches of the LIVE BYTECODE of the script program
// gamemodes (947d998bd81f7ac1_17ca1d94), in named patch sets that are switched independently.
// Spec: re-kit/reports/loadout-swap-anywhere.md, "RESULT".
//
// Set "weapons" (toggle "Change loadout anywhere"): the game has two weapon-wheel controllers, the plain
// wheel (T797) and the loadout wheel (T5819, R2/L2 cycle through every owned weapon in a slot).
// Complementary predicates decide which one takes the wheel-open request; the loadout one only does
// in an owned vehicle. Each predicate has two `push 0` answers: the "no vehicle" branch and the
// "vehicle not owned" branch (reached by the bne to 0x008309 in f_00819c). The set patches both branches
// of both predicates, so the loadout wheel takes the request and the plain one declines it on foot and
// in any vehicle, owned or not. The vetoes at 0x008293/0x0082C4/0x0082FF are in the owned branch and
// are skipped for a vehicle that is not owned, which is intended:
//     f_00819c (T5819) "no vehicle"        code offset 0x0081FD: push 0 (op 33, raw DD 0B) -> push 1 (op 34, raw 1A 90)
//     f_0d9219 (T797)  "no vehicle"        code offset 0x0D927A: the same
//     f_00819c (T5819) "vehicle not owned" code offset 0x008309: the same
//     f_0d9219 (T797)  "vehicle not owned" code offset 0x0D9386: the same
// A set found part-patched (an older trainer patched only the first two) is completed on enable and
// fully restored on disable: set_patch writes only the sites that are not yet in the target state.
// Set "outfits" (toggle "Loadout outfits"): the outfit view-model T4353 f_2d668e reads the flag
// `[this+56] +112` (set as `mode > 0` by T5819 activate f_26d862, i.e. trunk/locker only) before it
// lists outfits. The set changes only that read, not the flag (which a second reader uses for the
// body-armor slot; patching the flag itself at 0x26DE72 removed the armor toggle in the game):
//     code 0x2D67E5 `ldfld.u8 +112` (op 57, raw 95 71 B5) -> `ldfld.u8 +80` (95 71 15)
// i.e. one operand byte at code offset 0x2D67E7: B5 -> 15. Operand byte 0 decodes as
// ((raw ^ 0x85) * 0x6D) & 0xFF: B5 -> 112, 15 -> 80 (cross-check: f_2e1c43 at 0x2E1C4D is
// `stfld.u8 +80` = 97 23 15). Which flag +80 is, is the analyst's choice; only the bytes are verified.
//
// Raw opcode = op * inverse(0x3315) mod 2^16, so each op has exactly one 2-byte encoding; no patch
// changes an instruction's length, so alignment and branch targets stay as they are.
//
// Where the code lives [confirmed by disassembly]: the VM's call setup (RVA 0x03DE2390, called from
// script_call 0x03DE1F10) stores the frame's instruction pointer as `code_offset + [program + 0xE8]`
// and turns it back into an offset as `ip - [program + 0xE8]` (0x03DE24C8), so a program's code is
// one contiguous block at the pointer in Program+0xE8, addressed by code offset. The runtime
// Program object keeps the file header layout (hash +0x10, code size +0xF8, import table +0x148).
// Confirmed in the game for the weapons set on 2026-12-18 (bytes matched, writes stuck, reloads).
//
// Safety: nothing is written unless the program hash, the code size and two signature windows
// around each site (taken from the cached script file) match, and each site holds
// exactly its original or its patched bytes. Within a set all sites change or none: a failed write reverts
// the ones before it. A set never reads or writes another set's sites.
//
// Pure logic over a MemoryAccess, so it is tested on fake memory (tests/loadout_anywhere.cpp).
namespace loadout_anywhere {

inline constexpr std::uint32_t kProgramHash = 0x17CA1D94u;           // gamemodes
inline constexpr std::uintptr_t kProgramHashOffset = 0x10;           // u32
inline constexpr std::uintptr_t kProgramCodeOffset = 0xE8;           // u64: code block
inline constexpr std::uintptr_t kProgramCodeSizeOffset = 0xF8;       // u32
inline constexpr std::uint32_t kCodeSize = 0x002EDE2Du;              // gamemodes in build 1.0.2.1

inline constexpr std::size_t kSiteBytes = 2;       // the sites in this file
inline constexpr std::size_t kMaxSiteBytes = 192;  // any site; each has its own length

// Raw bytes of the cached script file (re-kit/cache/story000_scripts/947d998bd81f7ac1_17ca1d94.bin,
// file offset = 0x180 + code offset). Windows contain no callnative, call or type-token operand, in
// case the loader rewrites those.

// --- Set "weapons" ---
inline constexpr std::uint8_t kPushZero[kSiteBytes]{0xDD, 0x0B};     // push 0 (op 33)
inline constexpr std::uint8_t kPushOne[kSiteBytes]{0x1A, 0x90};      // push 1 (op 34)
// Both predicates have identical bodies with relative branches, so their windows are the same.
// Function entry: enter_ex args=2 locs=16; ldarg.0; brnotnull; push 0; br.
inline constexpr std::uint8_t kWheelPrologue[22]{
    0xD6, 0x96, 0x4F, 0xC4, 0xA7, 0xB6, 0x7A, 0x08, 0x14, 0xB7, 0x39,
    0x94, 0xA7, 0xB6, 0xDD, 0x0B, 0x2C, 0x95, 0x34, 0xF1, 0xA7, 0xB6};
// br.s; push 0; brtrue.s; [push 0 = the site, index 8]; br; ldarg.0; push.i32 0x45EEBD7D;
// stackalloc; stind.i32; push 3. Occurs exactly twice in the code block: at these two sites.
inline constexpr std::uint8_t kWheelContext[33]{
    0x69, 0x19, 0xAA, 0xDD, 0x0B, 0xD7, 0x32, 0x08, 0xDD, 0x0B, 0x2C, 0x95, 0x77, 0xF1, 0xA7, 0xB6, 0x7A,
    0x08, 0xF6, 0xC2, 0xD4, 0x05, 0x41, 0x8F, 0xB0, 0x17, 0xE0, 0x5E, 0x67, 0x67, 0x85, 0x94, 0x98};

// "Vehicle not owned" branch: the site is the `push 0` at index 13 of each 24-byte window. The two
// predicates differ at index 15-16 (T5819 has brtrue.s, T797 brfalse.s), so each has its own window.
// Each occurs exactly once in the code block.
inline constexpr std::uint8_t kWheelNotOwnedContext[24]{
    0x20, 0xA6, 0xDB, 0xDD, 0x0B, 0x69, 0x19, 0xAD, 0x1A, 0x90, 0x69, 0x19,
    0xAA, 0xDD, 0x0B, 0xD7, 0x32, 0x7C, 0xDD, 0x0B, 0x8D, 0xE6, 0xB7, 0x8C};
inline constexpr std::uint8_t kPlainWheelNotOwnedContext[24]{
    0x20, 0xA6, 0xDB, 0xDD, 0x0B, 0x69, 0x19, 0xAD, 0x1A, 0x90, 0x69, 0x19,
    0xAA, 0xDD, 0x0B, 0x20, 0xA6, 0x7C, 0xDD, 0x0B, 0x8D, 0xE6, 0xB7, 0x8C};

// --- Set "outfits" (one-byte site) ---
inline constexpr std::uint8_t kOperand112[1]{0xB5};  // ldfld.u8 operand +112
inline constexpr std::uint8_t kOperand80[1]{0x15};   // ldfld.u8 operand +80
// f_2d668e entry: enter_ex args=1 locs=122; ldthis.i64 +88.
inline constexpr std::uint8_t kOutfitListPrologue[9]{0xD6, 0x96, 0xE0, 0xB6, 0xA7, 0xB6, 0x03, 0x8B, 0x3D};
// push 3; bne; ldthis.i64 +56; ldfld.u8 [+112 = the site, index 13]; brtrue.s; ldthis.i64 +56;
// ldloca 3 (up to the call). Occurs exactly once in the code block.
inline constexpr std::uint8_t kOutfitListContext[23]{
    0x94, 0x98, 0x45, 0x4C, 0x7C, 0x5E, 0xA7, 0xB6, 0x03, 0x8B, 0x9D, 0x95,
    0x71, 0xB5, 0xD7, 0x32, 0x07, 0x03, 0x8B, 0x9D, 0x3E, 0x5D, 0xAA};

struct Window {
    std::uint32_t start;  // code offset
    const std::uint8_t* bytes;
    std::uint32_t size;
};

struct Site {
    const char* name;
    std::uint32_t code_offset;
    std::uint32_t length;
    const std::uint8_t* original;  // `length` bytes
    const std::uint8_t* patched;   // `length` bytes
    Window prologue;
    Window context;  // contains the site
};

struct PatchSet {
    const char* name;
    const Site* sites;
    std::size_t count;
};

inline constexpr std::size_t kMaxSites = 13;

inline constexpr Site kWeaponSites[]{
    {"f_00819c+0x0081FD", 0x0081FDu, 2, kPushZero, kPushOne, {0x00819Cu, kWheelPrologue, sizeof(kWheelPrologue)},
        {0x0081F5u, kWheelContext, sizeof(kWheelContext)}},
    {"f_0d9219+0x0D927A", 0x0D927Au, 2, kPushZero, kPushOne, {0x0D9219u, kWheelPrologue, sizeof(kWheelPrologue)},
        {0x0D9272u, kWheelContext, sizeof(kWheelContext)}},
    {"f_00819c+0x008309", 0x008309u, 2, kPushZero, kPushOne, {0x00819Cu, kWheelPrologue, sizeof(kWheelPrologue)},
        {0x0082FCu, kWheelNotOwnedContext, sizeof(kWheelNotOwnedContext)}},
    {"f_0d9219+0x0D9386", 0x0D9386u, 2, kPushZero, kPushOne, {0x0D9219u, kWheelPrologue, sizeof(kWheelPrologue)},
        {0x0D9379u, kPlainWheelNotOwnedContext, sizeof(kPlainWheelNotOwnedContext)}},
};
inline constexpr Site kOutfitSites[]{
    {"f_2d668e+0x2D67E7", 0x2D67E7u, 1, kOperand112, kOperand80,
        {0x2D668Eu, kOutfitListPrologue, sizeof(kOutfitListPrologue)},
        {0x2D67DAu, kOutfitListContext, sizeof(kOutfitListContext)}},
};

inline constexpr PatchSet kWeaponSet{"weapons", kWeaponSites, sizeof(kWeaponSites) / sizeof(kWeaponSites[0])};
inline constexpr PatchSet kOutfitSet{"outfits", kOutfitSites, sizeof(kOutfitSites) / sizeof(kOutfitSites[0])};

constexpr bool set_consistent(const PatchSet& set) noexcept {
    if (set.count == 0 || set.count > kMaxSites) return false;
    for (std::size_t i = 0; i < set.count; ++i) {
        const auto& site = set.sites[i];
        if (site.length == 0 || site.length > kMaxSiteBytes) return false;
        if (site.code_offset < site.context.start || site.code_offset + site.length > site.context.start + site.context.size)
            return false;
        const auto index = site.code_offset - site.context.start;
        bool differs = false;
        for (std::size_t b = 0; b < site.length; ++b) {
            if (site.context.bytes[index + b] != site.original[b]) return false;
            differs = differs || site.original[b] != site.patched[b];
        }
        if (!differs) return false;
        if (site.context.start + site.context.size > kCodeSize || site.prologue.start + site.prologue.size > kCodeSize)
            return false;
        if (site.prologue.start + site.prologue.size > site.context.start) return false;
    }
    return true;
}
// Sites of different sets must not overlap, so switching one set never touches the other's.
constexpr bool sets_disjoint(const PatchSet& a, const PatchSet& b) noexcept {
    for (std::size_t i = 0; i < a.count; ++i)
        for (std::size_t j = 0; j < b.count; ++j) {
            const auto x = a.sites[i].code_offset, y = b.sites[j].code_offset;
            if (x < y + b.sites[j].length && y < x + a.sites[i].length) return false;
        }
    return true;
}
static_assert(set_consistent(kWeaponSet) && set_consistent(kOutfitSet));
static_assert(sets_disjoint(kWeaponSet, kOutfitSet));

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
    std::uintptr_t address{};       // runtime address of the site bytes
    std::uint32_t length{};         // number of site bytes (before/after hold that many)
    SiteState state{};
    std::uint8_t before[kMaxSiteBytes]{};
    std::uint8_t after[kMaxSiteBytes]{};
    bool wrote{};                    // this call changed the site (and did not undo it)
    // For Mismatch: code offset of the first differing byte, what was expected and what was found.
    std::uint32_t mismatch_offset{};
    std::uint8_t expected{};
    std::uint8_t found{};
};

namespace detail {

inline bool check_window(const script_context::MemoryReader& reader, std::uintptr_t base, const Window& window,
                         std::uint32_t skip_offset, std::uint32_t skip_length, SiteReport& report) noexcept {
    std::uint8_t buffer[kMaxSiteBytes]{};
    if (window.size > sizeof(buffer) || !reader.read(base + window.start, buffer, window.size)) {
        report.state = SiteState::Unreadable;
        return false;
    }
    for (std::uint32_t i = 0; i < window.size; ++i) {
        const std::uint32_t offset = window.start + i;
        if (offset >= skip_offset && offset < skip_offset + skip_length) continue;  // the site, checked apart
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

// Checks both windows of a site and classifies its bytes. No writes.
[[nodiscard]] inline SiteState inspect(const script_context::MemoryReader& reader, std::uintptr_t base,
                                       const Site& site, SiteReport& report) noexcept {
    report = {};
    report.address = base + site.code_offset;
    report.length = site.length;
    if (site.length == 0 || site.length > kMaxSiteBytes) return report.state = SiteState::Mismatch;
    if (!detail::check_window(reader, base, site.prologue, site.code_offset, site.length, report) ||
        !detail::check_window(reader, base, site.context, site.code_offset, site.length, report))
        return report.state;
    if (!reader.read(report.address, report.before, site.length)) return report.state = SiteState::Unreadable;
    std::memcpy(report.after, report.before, site.length);
    if (std::memcmp(report.before, site.original, site.length) == 0) return report.state = SiteState::Original;
    if (std::memcmp(report.before, site.patched, site.length) == 0) return report.state = SiteState::Patched;
    report.state = SiteState::Mismatch;
    report.mismatch_offset = site.code_offset;
    report.expected = site.original[0];
    report.found = report.before[0];
    if (site.length > 1 && (report.before[0] == site.original[0] || report.before[0] == site.patched[0])) {
        report.mismatch_offset = site.code_offset + 1;
        report.expected = report.before[0] == site.original[0] ? site.original[1] : site.patched[1];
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
    WriteFailed,     // a site changed underneath or a write failed; every site this call wrote was put back
    RevertFailed,    // as WriteFailed, but putting a site back failed too: the set is half patched
};

struct Report {
    const PatchSet* set{};
    Outcome outcome{Outcome::BadProgram};
    Code code;
    SiteReport sites[kMaxSites];
    std::size_t failed_site{kMaxSites};  // index of the site that stopped the call, if any
};

namespace detail {

enum class WriteResult : std::uint8_t { Ok, NotAttempted, Failed };

// Writes `to` over a site that must hold exactly `from` right now (re-read just before; otherwise
// nothing is written), then reads it back. Leaves `report.after` as read back.
inline WriteResult write_site(const MemoryAccess& memory, SiteReport& report, const std::uint8_t* from,
                              const std::uint8_t* to) noexcept {
    const std::size_t n = report.length;
    std::uint8_t now[kMaxSiteBytes]{};
    const bool readable = n && n <= kMaxSiteBytes && memory.read(report.address, now, n);
    if (!readable || std::memcmp(now, from, n) != 0) {
        if (readable) {
            std::memcpy(report.after, now, n);
            report.state = SiteState::Mismatch;  // the caller sets mismatch_offset
            report.expected = from[0];
            report.found = now[0];
        } else {
            report.state = SiteState::Unreadable;
        }
        return WriteResult::NotAttempted;
    }
    const bool written = memory.write(report.address, to, n);
    if (!memory.read(report.address, report.after, n)) return WriteResult::Failed;
    return written && std::memcmp(report.after, to, n) == 0 ? WriteResult::Ok : WriteResult::Failed;
}

// Puts a site back to `from` after this call wrote `to` there (or a write left it torn).
inline bool undo_site(const MemoryAccess& memory, SiteReport& report, const std::uint8_t* from,
                      const std::uint8_t* to) noexcept {
    const std::size_t n = report.length;
    std::uint8_t now[kMaxSiteBytes]{};
    if (!n || n > kMaxSiteBytes || !memory.read(report.address, now, n)) return false;
    if (std::memcmp(now, from, n) == 0) {
        std::memcpy(report.after, now, n);
        return true;
    }
    // Only bytes this call could have produced are overwritten: the target, or a torn mix of both.
    for (std::size_t i = 0; i < n; ++i)
        if (now[i] != from[i] && now[i] != to[i]) return false;
    // What counts is what the memory holds afterwards, whatever the write reported.
    (void)memory.write(report.address, from, n);
    if (!memory.read(report.address, report.after, n)) return false;
    return std::memcmp(report.after, from, n) == 0;
}

}  // namespace detail

// Patches (enable) or restores (disable) every site of `set` in `program`, all or none. Every site
// and signature is verified before anything is written; each write re-reads its site first and
// reads it back after. A site already in the target state is left alone. Only this set's sites are
// read or written.
[[nodiscard]] inline Report set_patch(const MemoryAccess& memory, std::uintptr_t program, const PatchSet& set,
                                      bool enable) noexcept {
    Report report;
    report.set = &set;
    report.code = resolve_code(memory, program);
    if (report.code.failure) return report;
    if (set.count == 0 || set.count > kMaxSites) {
        report.outcome = Outcome::BadProgram;
        report.code.failure = "the patch set is malformed";
        return report;
    }
    const SiteState from_state = enable ? SiteState::Original : SiteState::Patched;
    for (std::size_t i = 0; i < set.count; ++i) {
        const auto state = inspect(memory, report.code.base, set.sites[i], report.sites[i]);
        if (state == SiteState::Original || state == SiteState::Patched) continue;
        report.outcome = state == SiteState::Unreadable ? Outcome::Unreadable : Outcome::Mismatch;
        report.failed_site = i;
        return report;
    }
    bool any = false;
    for (std::size_t i = 0; i < set.count; ++i) {
        const auto& site_def = set.sites[i];
        const auto* from = enable ? site_def.original : site_def.patched;
        const auto* to = enable ? site_def.patched : site_def.original;
        auto& site = report.sites[i];
        if (site.state != from_state) continue;
        const auto result = detail::write_site(memory, site, from, to);
        if (result == detail::WriteResult::Ok) {
            site.wrote = true;
            any = true;
            continue;
        }
        if (result == detail::WriteResult::NotAttempted && site.state == SiteState::Mismatch)
            site.mismatch_offset = site_def.code_offset;
        // Undo: this site if a write was attempted (it may be torn), then every site written before,
        // newest first.
        report.failed_site = i;
        bool reverted = result == detail::WriteResult::NotAttempted || detail::undo_site(memory, site, from, to);
        for (std::size_t j = i; j-- > 0;) {
            auto& earlier = report.sites[j];
            if (!earlier.wrote) continue;
            const auto& earlier_def = set.sites[j];
            const auto* earlier_from = enable ? earlier_def.original : earlier_def.patched;
            const auto* earlier_to = enable ? earlier_def.patched : earlier_def.original;
            if (detail::undo_site(memory, earlier, earlier_from, earlier_to)) earlier.wrote = false;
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
                                                 const PatchSet& set, bool enable) noexcept {
    Report report;
    report.set = &set;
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
    return set_patch(memory, where.program, set, enable);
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
    case Outcome::RevertFailed: return "a write failed and putting a site back failed too: the set is half patched";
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

// What the user wants of the two toggles. Outfits is only useful with the loadout wheel on foot, so
// switching Outfits on also switches Weapons on, and switching Weapons off also switches Outfits off.
// The other two transitions leave the other toggle alone.
struct Wanted {
    bool weapons{};
    bool outfits{};
    constexpr bool operator==(const Wanted&) const noexcept = default;
};

// The state after the user sets one toggle (`outfits_toggle`: Outfits, else Weapons) to `value`.
[[nodiscard]] constexpr Wanted wanted_after(Wanted now, bool outfits_toggle, bool value) noexcept {
    if (outfits_toggle) return value ? Wanted{true, true} : Wanted{now.weapons, false};
    return Wanted{value, value ? now.outfits : false};
}

// Outfits never stays on without Weapons (for instance when Weapons could not be applied and switched itself off).
[[nodiscard]] constexpr Wanted consistent(Wanted now) noexcept {
    return Wanted{now.weapons, now.outfits && now.weapons};
}

}  // namespace loadout_anywhere
