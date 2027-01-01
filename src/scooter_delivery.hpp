#pragma once

#include "scooter_bros.hpp"
#include "script_code.hpp"

#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>

// Better Scooter Bros delivery, off by default. A Scooter Bros delivery puts the car on the best
// spot around the player; while the switch is on:
//   1. a spot in view of the camera is accepted instead of rejected;
//   2. roadside spots score like parking bays and car generators (weight 1.0 instead of 0.8), so the
//      nearer one wins.
// Driving lanes stay the game's last resort. Both are patches of the delivery script's bytecode in
// memory; nothing goes into the save.
//
// Background: re-kit/reports/scooter-bros-dropoff-placement.md. The script is
// d2601e252151e04b_0e8e47d1; its program is found through the live delivery service 0e8e47d1:T885,
// as scooter_bros finds it.
namespace scooter_delivery {

using scooter_bros::kMainProgramHash;
using scooter_bros::kProgramHash;
using scooter_bros::kServiceTypeHash;

inline constexpr std::uint32_t kCodeSize = 0x0044C5CFu;  // 0e8e47d1 in build 1.0.2.1
inline constexpr std::size_t kSiteCount = 2;
inline constexpr std::size_t kMaxWindow = 40;
inline constexpr std::size_t kMaxPatch = 4;

using Window = std::array<std::uint8_t, kMaxWindow>;  // unused tail bytes are 0
using Patch = std::array<std::uint8_t, kMaxPatch>;

struct Site {
    const char* name;
    std::uint32_t window_offset;  // code offset of the checked window
    std::size_t window_size;
    std::uint32_t patch_offset;  // code offset of the bytes that change, inside the window
    std::size_t patch_size;
    Window window;  // as in the game file
    Patch original;
    Patch patched;
};

inline constexpr std::array<Site, kSiteCount> kSites{{
    // f_037ade: the operand of the push.i32 that sets the roadside weight, 0.8f -> 1.0f.
    {"roadside weight", 0x37B00u, 40, 0x37B11u, 4,
     {0x8C, 0xDD, 0x0B, 0x67, 0x67, 0xD9, 0xB7, 0x8C, 0xDD, 0x0B, 0x67, 0x67, 0x51, 0xB7, 0x8C, 0xF6, 0xC2, 0x64,
      0xE8, 0x5B, 0x6D, 0x67, 0x67, 0xED, 0xB7, 0x8C, 0x7C, 0xBA, 0x67, 0x67, 0x79, 0xB7, 0x8C, 0x7C, 0xBA, 0x67,
      0x67, 0x15, 0xB7, 0x8C},
     {0x64, 0xE8, 0x5B, 0x6D},
     {0x85, 0x94, 0x27, 0x6D}},
    // f_0396f4: after the out-of-view test, "reject" (push.u8 12; ret) becomes br.s to the accept path.
    {"camera check", 0x397B8u, 36, 0x397CCu, 3,
     {0xA4, 0xEB, 0x85, 0x3C, 0x25, 0x39, 0xDC, 0x32, 0x03, 0x1F, 0xCD, 0x15, 0x4A, 0x82, 0x99, 0x55, 0xB5, 0xD7,
      0x32, 0xDB, 0xB9, 0x3E, 0x39, 0x8D, 0xE6, 0x7A, 0x08, 0x38, 0xC1, 0xE5, 0xF1, 0xB0, 0x17, 0xAA, 0x5E, 0x7B},
     {0xB9, 0x3E, 0x39},
     {0x69, 0x19, 0xAA}},
}};

[[nodiscard]] constexpr std::size_t patch_index(const Site& site) noexcept {
    return site.patch_offset - site.window_offset;
}
static_assert([] {
    for (const auto& site : kSites) {
        if (site.window_size > kMaxWindow || site.patch_size > kMaxPatch ||
            patch_index(site) + site.patch_size > site.window_size ||
            site.window_offset + site.window_size > kCodeSize)
            return false;
        for (std::size_t i = 0; i < site.patch_size; ++i)
            if (site.window[patch_index(site) + i] != site.original[i]) return false;
    }
    return true;
}());

enum class SiteState : std::uint8_t {
    Original,
    Patched,
    Foreign,  // a byte around the patch differs, or the patch bytes are neither: never written
};

[[nodiscard]] constexpr SiteState classify_site(const Site& site, const Window& window) noexcept {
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

// One guarded read of a program and both windows.
struct Look {
    bool header_read{};  // hash, code base and size
    std::uint32_t program_hash{};
    std::uint32_t code_size{};
    std::uintptr_t code_base{};
    bool windows_read{};
    std::array<Window, kSiteCount> windows{};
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
    case Refusal::WrongProgram: return "the program is not 0e8e47d1";
    case Refusal::WrongSize: return "the code size is not the one of build 1.0.2.1";
    case Refusal::ForeignCode: return "the code around a patch is not the game file's";
    case Refusal::CodeWritesOff: return "code writes are off since a page protection could not be restored";
    }
    return "?";
}

struct Plan {
    Refusal refusal{Refusal::None};
    std::array<SiteState, kSiteCount> sites{SiteState::Foreign, SiteState::Foreign};
    std::array<bool, kSiteCount> write{};  // all false on a refusal
    [[nodiscard]] constexpr bool writes() const noexcept { return write[0] || write[1]; }
};

// What one locked round has to write so that both sites end up patched, or both original. Anything
// that does not look exactly like this program refuses the whole round.
[[nodiscard]] constexpr Plan plan_round(const Look& look, bool want_patched, bool writes_allowed) noexcept {
    Plan p;
    if (!look.header_read) p.refusal = Refusal::Unreadable;
    else if (look.program_hash != kProgramHash) p.refusal = Refusal::WrongProgram;
    else if (look.code_size != kCodeSize) p.refusal = Refusal::WrongSize;
    else if (!look.windows_read) p.refusal = Refusal::Unreadable;
    if (p.refusal != Refusal::None) return p;
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        p.sites[i] = classify_site(kSites[i], look.windows[i]);
        if (p.sites[i] == SiteState::Foreign) p.refusal = Refusal::ForeignCode;
    }
    if (p.refusal != Refusal::None) return p;
    const auto target = want_patched ? SiteState::Patched : SiteState::Original;
    for (std::size_t i = 0; i < kSiteCount; ++i) p.write[i] = p.sites[i] != target;
    if (p.writes() && !writes_allowed) {
        p.refusal = Refusal::CodeWritesOff;
        p.write = {};
    }
    return p;
}

// True when a read-back shows both sites in the wanted state.
[[nodiscard]] constexpr bool confirmed(const Look& look, bool want_patched) noexcept {
    const auto p = plan_round(look, want_patched, true);
    return p.refusal == Refusal::None && !p.writes();
}

struct WriteOutcome {
    bool failed{};
    std::array<bool, kSiteCount> rolled_back{};
};

// Runs a plan's writes with `write(site, patched) -> bool`. Patching is all or nothing: after a
// failed write the ones already done are put back. Restoring carries on, to undo as much as it can.
// Once `halted()` is true (a page protection was not restored) nothing more is written.
template <typename Write, typename Halted>
constexpr WriteOutcome run_writes(const Plan& plan, bool want_patched, Write&& write, Halted&& halted) noexcept {
    WriteOutcome out;
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        if (!plan.write[i] || (!halted() && write(i, want_patched))) continue;
        out.failed = true;
        if (!want_patched) continue;
        for (std::size_t j = 0; j < i; ++j)
            if (plan.write[j] && !halted()) out.rolled_back[j] = write(j, false);
        break;
    }
    return out;
}

// The program whose code may still hold our patch. Zero: none.
struct Tracked {
    std::uintptr_t program{};
    std::uintptr_t code_base{};
};

[[nodiscard]] constexpr bool same_code(const Tracked& tracked, std::uintptr_t program, const Look& look) noexcept {
    return tracked.program == program && tracked.code_base == look.code_base;
}

enum class Cleanup : std::uint8_t {
    Done,   // nothing of ours is left: both sites are original, or the patched program is gone
    Write,  // restore in a locked round
    Wait,   // cannot be decided or written now: try again later
};

// `look` is of tracked.program; `running` is whether the story context still runs that program.
[[nodiscard]] constexpr Cleanup cleanup_step(const Tracked& tracked, const Look& look, bool running) noexcept {
    if (!tracked.program) return Cleanup::Done;
    if (!look.header_read) return running ? Cleanup::Wait : Cleanup::Done;
    if (look.program_hash != kProgramHash || look.code_base != tracked.code_base) return Cleanup::Done;
    const auto p = plan_round(look, false, true);
    if (p.refusal != Refusal::None) return Cleanup::Wait;
    return p.writes() ? Cleanup::Write : Cleanup::Done;
}

// ---- The delivery log -------------------------------------------------------------------------

// Raw offsets from the service object's start (VM field +N is at object + 8 + N).
inline constexpr std::uintptr_t kRequestFlags = 8 + 96;   // u32
inline constexpr std::uintptr_t kSpot = 8 + 112;          // 3 floats
inline constexpr std::uintptr_t kSpotType = 8 + 128;      // i32: -1 none
inline constexpr std::uintptr_t kHeading = 8 + 228;       // f32
inline constexpr std::uintptr_t kAttempt = 8 + 240;       // i32
inline constexpr std::uintptr_t kSearchCenter = 8 + 304;  // 3 floats
inline constexpr std::uint32_t kKeptSpotFlag = 1u << 14;  // spot kept or preset: no search ran

struct Delivery {
    std::array<float, 3> spot{};
    std::array<float, 3> center{};
    std::int32_t type{-1};
    float heading{};
    std::int32_t attempt{};
    std::uint32_t flags{};
};

[[nodiscard]] constexpr const char* type_name(std::int32_t type) noexcept {
    switch (type) {
    case 0: return "lane";
    case 1: return "roadside";
    case 2: return "bay";
    case 3: return "generator";
    default: return "none";
    }
}

[[nodiscard]] constexpr bool finite(float value) noexcept { return value >= -FLT_MAX && value <= FLT_MAX; }

[[nodiscard]] constexpr bool loggable(const Delivery& d) noexcept {
    if (d.type < 0 || d.type > 3 || !finite(d.heading)) return false;
    for (std::size_t i = 0; i < 3; ++i)
        if (!finite(d.spot[i]) || !finite(d.center[i])) return false;
    // A service that never searched is all zeros, which would read as a lane spot at the origin.
    return d.spot[0] != 0.0f || d.spot[1] != 0.0f || d.spot[2] != 0.0f;
}

// The search center alone does not count: the next order writes it before it has a spot.
[[nodiscard]] constexpr bool new_spot(const Delivery& last, const Delivery& now) noexcept {
    return now.type != last.type || now.spot != last.spot;
}

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace scooter_delivery
