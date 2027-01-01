#pragma once

#include "script_code.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// The decisions behind patching a loaded script program at a fixed set of sites, shared by the features
// that switch such a set on and off as one (scooter_delivery, bret_lucia). Pure logic, so it can be tested
// without the game; script_patcher.hpp does the reading and writing.
namespace script_patch {

template <std::size_t MaxWindow, std::size_t MaxPatch>
struct Site {
    using Window = std::array<std::uint8_t, MaxWindow>;  // unused tail bytes are 0
    using Patch = std::array<std::uint8_t, MaxPatch>;
    static_assert(MaxPatch <= script_code::kMaxCodeWrite);

    const char* name;
    std::uint32_t window_offset;  // code offset of the window
    std::size_t window_size;
    std::uint32_t patch_offset;  // code offset of the bytes that change, inside the window
    std::size_t patch_size;
    Window window;  // as in the game file
    Patch original;
    Patch patched;
};

enum class SiteState : std::uint8_t {
    Original,
    Patched,
    Foreign,  // a byte around the patch differs, or the patch bytes are neither: never written
};

enum class Refusal : std::uint8_t {
    None,
    Unreadable,
    WrongProgram,
    WrongSize,
    ForeignCode,
    CodeWritesOff,  // a page protection could not be restored earlier: no more writes this session
};

[[nodiscard]] constexpr const char* describe(Refusal refusal) noexcept {
    switch (refusal) {
    case Refusal::None: return "none";
    case Refusal::Unreadable: return "the program or its code could not be read";
    case Refusal::WrongProgram: return "the program is not the expected script";
    case Refusal::WrongSize: return "the code size is not the one of build 1.0.2.1";
    case Refusal::ForeignCode: return "the code around a patch is not the game file's";
    case Refusal::CodeWritesOff: return "code writes are off since a page protection could not be restored";
    }
    return "?";
}

// The program whose code may still hold our patch. Zero: none.
struct Tracked {
    std::uintptr_t program{};
    std::uintptr_t code_base{};
};

enum class Cleanup : std::uint8_t {
    Done,   // nothing of ours is left: all sites are original, or the patched program is gone
    Write,  // restore in a locked round
    Wait,   // cannot be decided or written now: try again later
};

// `Sites` is a std::array of Site in the program with this hash and code size.
template <const auto& Sites, std::uint32_t ProgramHash, std::uint32_t CodeSize>
struct Set {
    using Site = typename std::remove_cvref_t<decltype(Sites)>::value_type;
    using Window = typename Site::Window;
    static constexpr const auto& kSites = Sites;
    static constexpr std::size_t kCount = Sites.size();
    static constexpr std::uint32_t kProgramHash = ProgramHash;
    static constexpr std::uint32_t kCodeSize = CodeSize;

    [[nodiscard]] static constexpr std::size_t patch_index(const Site& site) noexcept {
        return site.patch_offset - site.window_offset;
    }

    // Every window holds its patch, and the original bytes at that place.
    [[nodiscard]] static constexpr bool well_formed() noexcept {
        for (const auto& site : Sites) {
            if (site.window_size > site.window.size() || site.patch_size > site.original.size() ||
                patch_index(site) + site.patch_size > site.window_size ||
                site.window_offset + site.window_size > CodeSize)
                return false;
            for (std::size_t i = 0; i < site.patch_size; ++i)
                if (site.window[patch_index(site) + i] != site.original[i]) return false;
        }
        return true;
    }

    [[nodiscard]] static constexpr SiteState classify_site(const Site& site, const Window& window) noexcept {
        const auto at = patch_index(site);
        for (std::size_t i = 0; i < site.window_size; ++i)
            if ((i < at || i >= at + site.patch_size) && window[i] != site.window[i]) return SiteState::Foreign;
        bool original = true, patched = true;
        for (std::size_t i = 0; i < site.patch_size; ++i) {
            original = original && window[at + i] == site.original[i];
            patched = patched && window[at + i] == site.patched[i];
        }
        return original ? SiteState::Original : patched ? SiteState::Patched : SiteState::Foreign;
    }

    // One guarded read of a program and all windows.
    struct Look {
        bool header_read{};  // hash, code base and size
        std::uint32_t program_hash{};
        std::uint32_t code_size{};
        std::uintptr_t code_base{};
        bool windows_read{};
        std::array<Window, kCount> windows{};
    };

    struct Plan {
        Refusal refusal{Refusal::None};
        std::array<SiteState, kCount> sites{};  // only meaningful when the windows were read
        std::array<bool, kCount> write{};  // all false on a refusal
        [[nodiscard]] constexpr bool writes() const noexcept {
            for (const bool w : write)
                if (w) return true;
            return false;
        }
    };

    // What one locked round has to write so that all sites end up patched, or all original. Anything
    // that does not look exactly like this program refuses the whole round.
    [[nodiscard]] static constexpr Plan plan_round(const Look& look, bool want_patched, bool writes_allowed) noexcept {
        Plan p;
        if (!look.header_read) p.refusal = Refusal::Unreadable;
        else if (look.program_hash != ProgramHash) p.refusal = Refusal::WrongProgram;
        else if (look.code_size != CodeSize) p.refusal = Refusal::WrongSize;
        else if (!look.windows_read) p.refusal = Refusal::Unreadable;
        if (p.refusal != Refusal::None) return p;
        for (std::size_t i = 0; i < kCount; ++i) {
            p.sites[i] = classify_site(Sites[i], look.windows[i]);
            if (p.sites[i] == SiteState::Foreign) p.refusal = Refusal::ForeignCode;
        }
        if (p.refusal != Refusal::None) return p;
        const auto target = want_patched ? SiteState::Patched : SiteState::Original;
        for (std::size_t i = 0; i < kCount; ++i) p.write[i] = p.sites[i] != target;
        if (p.writes() && !writes_allowed) {
            p.refusal = Refusal::CodeWritesOff;
            p.write = {};
        }
        return p;
    }

    // True when a read-back shows all sites in the wanted state.
    [[nodiscard]] static constexpr bool confirmed(const Look& look, bool want_patched) noexcept {
        const auto p = plan_round(look, want_patched, true);
        return p.refusal == Refusal::None && !p.writes();
    }

    struct WriteOutcome {
        bool failed{};
        std::array<bool, kCount> rolled_back{};
    };

    // Runs a plan's writes with `write(site, patched) -> bool`. Patching is all or nothing: after a
    // failed write the ones already done are put back. Restoring carries on, to undo as much as it can.
    // Once `halted()` is true (a page protection was not restored) nothing more is written.
    template <typename Write, typename Halted>
    static constexpr WriteOutcome run_writes(const Plan& plan, bool want_patched, Write&& write,
                                             Halted&& halted) noexcept {
        WriteOutcome out;
        for (std::size_t i = 0; i < kCount; ++i) {
            if (!plan.write[i] || (!halted() && write(i, want_patched))) continue;
            out.failed = true;
            if (!want_patched) continue;
            for (std::size_t j = 0; j < i; ++j)
                if (plan.write[j] && !halted()) out.rolled_back[j] = write(j, false);
            break;
        }
        return out;
    }

    [[nodiscard]] static constexpr bool same_code(const Tracked& tracked, std::uintptr_t program,
                                                  const Look& look) noexcept {
        return tracked.program == program && tracked.code_base == look.code_base;
    }

    // `look` is of tracked.program; `running` is whether the game still runs that program.
    [[nodiscard]] static constexpr Cleanup cleanup_step(const Tracked& tracked, const Look& look,
                                                        bool running) noexcept {
        if (!tracked.program) return Cleanup::Done;
        if (!look.header_read) return running ? Cleanup::Wait : Cleanup::Done;
        if (look.program_hash != ProgramHash || look.code_base != tracked.code_base) return Cleanup::Done;
        const auto p = plan_round(look, false, true);
        if (p.refusal != Refusal::None) return Cleanup::Wait;
        return p.writes() ? Cleanup::Write : Cleanup::Done;
    }
};

}  // namespace script_patch
