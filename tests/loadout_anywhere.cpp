#include "loadout_anywhere.hpp"
#include "scooter_boats.hpp"

#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

using namespace loadout_anywhere;

namespace {

// The weapons set's sites and bytes under short names; the outfits set has its own below.
const auto& kSites = kWeaponSites;
const auto& kOriginal = kPushZero;
const auto& kPatched = kPushOne;

// One flat block of fake memory at a fake address: a script context, the root program with its
// import table, the gamemodes program object and its whole code block (filled like bytecode).
constexpr std::uintptr_t kBase = 0x10000000;
constexpr std::uintptr_t kContext = kBase + 0x0000;
constexpr std::uintptr_t kRoot = kBase + 0x1000;
constexpr std::uintptr_t kImports = kBase + 0x2000;
constexpr std::uintptr_t kProgram = kBase + 0x3000;
constexpr std::uintptr_t kCode = kBase + 0x10000;
constexpr std::size_t kTotal = 0x10000 + kCodeSize;

class FakeMemory final : public MemoryAccess {
public:
    std::vector<std::uint8_t> data = std::vector<std::uint8_t>(kTotal, 0);
    std::uintptr_t fail_write_at{};       // writes to this address return false and change nothing
    std::uintptr_t torn_write_at{};       // writes to this address store only the first byte, then fail
    std::function<void(std::uintptr_t)> after_write;  // runs after every successful write
    mutable int writes{};

    bool inside(std::uintptr_t address, std::size_t size) const {
        return address >= kBase && address - kBase <= data.size() && size <= data.size() - (address - kBase);
    }
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        if (!inside(address, size)) return false;
        std::memcpy(out, data.data() + (address - kBase), size);
        return true;
    }
    bool write(std::uintptr_t address, const void* in, std::size_t size) const noexcept override {
        auto& self = const_cast<FakeMemory&>(*this);
        ++writes;
        if (!inside(address, size) || address == fail_write_at) return false;
        if (address == torn_write_at) {
            std::memcpy(self.data.data() + (address - kBase), in, 1);
            return false;
        }
        std::memcpy(self.data.data() + (address - kBase), in, size);
        if (after_write) after_write(address);
        return true;
    }
    template <typename T> void put(std::uintptr_t address, T value) {
        std::memcpy(data.data() + (address - kBase), &value, sizeof(value));
    }
    void put_bytes(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) {
        std::memcpy(data.data() + (address - kBase), bytes, size);
    }
    void site(std::size_t index, const std::uint8_t (&value)[kSiteBytes]) {
        put_bytes(kCode + kSites[index].code_offset, value, kSiteBytes);
    }
    bool site_is(std::size_t index, const std::uint8_t (&value)[kSiteBytes]) const {
        return std::memcmp(data.data() + (kCode - kBase) + kSites[index].code_offset, value, kSiteBytes) == 0;
    }
};

// A game where gamemodes is loaded and unpatched.
FakeMemory make_game() {
    FakeMemory m;
    // Filler that looks like code and holds DD 0B (push 0) all over, so only the checked offsets count.
    for (std::size_t i = 0; i < kCodeSize; i += 2) {
        m.data[(kCode - kBase) + i] = 0xDD;
        if (i + 1 < kCodeSize) m.data[(kCode - kBase) + i + 1] = 0x0B;
    }
    for (const auto* set : {&kWeaponSet, &kOutfitSet, &kScooterBoatSet})
        for (std::size_t i = 0; i < set->count; ++i) {
            const auto& site = set->sites[i];
            m.put_bytes(kCode + site.prologue.start, site.prologue.bytes, site.prologue.size);
            m.put_bytes(kCode + site.context.start, site.context.bytes, site.context.size);
        }
    m.put<std::uint32_t>(kContext + script_context::kIdOffset, 7);
    m.put<std::uint8_t>(kContext + script_context::kStatusOffset, 3);
    m.put<std::uint64_t>(kContext + script_context::kRootProgramOffset, kRoot);
    m.put<std::uint32_t>(kRoot + script_context::kProgramHashOffset, 0x5B5EEFFEu);
    m.put<std::uint32_t>(kRoot + script_context::kImportCountOffset, 3);
    m.put<std::uint64_t>(kRoot + script_context::kImportTableOffset, kImports);
    // Record 0 names no program; record 1 is some other program; record 2 is gamemodes.
    m.put<std::uint64_t>(kImports + 24, kRoot);
    m.put<std::uint32_t>(kImports + 24 + 0x0C, 0x100);
    m.put<std::uint64_t>(kImports + 48, kProgram);
    m.put<std::uint32_t>(kImports + 48 + 0x0C, 0x200);
    m.put<std::uint32_t>(kProgram + kProgramHashOffset, kProgramHash);
    m.put<std::uint64_t>(kProgram + kProgramCodeOffset, kCode);
    m.put<std::uint32_t>(kProgram + kProgramCodeSizeOffset, kCodeSize);
    return m;
}

bool both(const FakeMemory& m, const std::uint8_t (&value)[kSiteBytes]) {
    for (std::size_t i = 0; i < kWeaponSet.count; ++i)
        if (!m.site_is(i, value)) return false;
    return true;
}

}  // namespace

int main() {
    // 1. The constants are what the cached script file and the VM say (see the header).
    static_assert(kWeaponSites[0].code_offset == 0x0081FD && kWeaponSites[1].code_offset == 0x0D927A);
    static_assert(kWeaponSet.count == 4 && kWeaponSites[2].code_offset == 0x008309 && kWeaponSites[3].code_offset == 0x0D9386);
    static_assert(kWheelNotOwnedContext[13] == 0xDD && kWheelNotOwnedContext[14] == 0x0B &&
                  kPlainWheelNotOwnedContext[13] == 0xDD && kPlainWheelNotOwnedContext[14] == 0x0B);
    static_assert(kPushZero[0] == 0xDD && kPushZero[1] == 0x0B && kPushOne[0] == 0x1A && kPushOne[1] == 0x90);
    // op = raw * 0x3315 mod 2^16: push 0 is op 33, push 1 is op 34.
    static_assert(((0x0BDDu * 0x3315u) & 0xFFFFu) == 33 && ((0x901Au * 0x3315u) & 0xFFFFu) == 34);
    static_assert(kProgramCodeOffset == 0xE8 && kProgramCodeSizeOffset == 0xF8 && kCodeSize == 0x2EDE2D);

    // 2. Happy path: enable patches both sites, disable restores both.
    {
        auto m = make_game();
        auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Changed);
        CHECK(both(m, kPatched));
        CHECK(r.code.program == kProgram && r.code.base == kCode && r.code.size == kCodeSize);
        CHECK(r.sites[0].address == kCode + 0x0081FD && r.sites[1].address == kCode + 0x0D927A);
        CHECK(r.sites[2].address == kCode + 0x008309 && r.sites[3].address == kCode + 0x0D9386);
        CHECK(r.sites[0].wrote && r.sites[1].wrote && r.sites[2].wrote && r.sites[3].wrote);
        CHECK(std::memcmp(r.sites[0].before, kOriginal, 2) == 0 && std::memcmp(r.sites[0].after, kPatched, 2) == 0);
        CHECK(std::memcmp(r.sites[3].before, kOriginal, 2) == 0 && std::memcmp(r.sites[3].after, kPatched, 2) == 0);
        CHECK(m.writes == 4);
        // Nothing else in the code block changed.
        auto expected = make_game();
        expected.site(0, kPatched);
        expected.site(1, kPatched);
        expected.site(2, kPatched);
        expected.site(3, kPatched);
        CHECK(m.data == expected.data);

        r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::Changed);
        CHECK(both(m, kOriginal));
        CHECK(m.data == make_game().data);
    }

    // 3. Double enable: the second call writes nothing.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
        m.writes = 0;
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::AlreadyInState);
        CHECK(m.writes == 0 && both(m, kPatched));
        for (std::size_t i = 0; i < 4; ++i) CHECK(r.sites[i].state == SiteState::Patched);
    }

    // 4. Disable when not applied: nothing written.
    {
        auto m = make_game();
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::AlreadyInState);
        CHECK(m.writes == 0 && m.data == make_game().data);
    }

    // 5. Mismatch at site 1 (its own bytes, its context window, its prologue): nothing written.
    {
        const std::uint8_t other[2]{0x1A, 0x0B};  // half of each
        auto m = make_game();
        m.site(0, other);
        auto before = m.data;
        auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.failed_site == 0);
        CHECK(r.sites[0].state == SiteState::Mismatch && r.sites[0].mismatch_offset == 0x0081FE);
        CHECK(m.writes == 0 && m.data == before);

        m = make_game();
        m.data[(kCode - kBase) + 0x0081F5 + 20] ^= 0xFF;  // inside the context window
        before = m.data;
        r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.sites[0].mismatch_offset == 0x0081F5 + 20);
        CHECK(r.sites[0].expected == kWheelContext[20] && r.sites[0].found == static_cast<std::uint8_t>(kWheelContext[20] ^ 0xFF));
        CHECK(m.writes == 0 && m.data == before);

        m = make_game();
        m.data[(kCode - kBase) + 0x00819C] ^= 0x01;  // function entry
        before = m.data;
        r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.sites[0].mismatch_offset == 0x00819C);
        CHECK(m.writes == 0 && m.data == before);

        // Disabling with a mismatching site writes nothing either.
        m = make_game();
        m.site(1, kPatched);
        m.data[(kCode - kBase) + 0x0081F5] ^= 0x01;
        before = m.data;
        r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::Mismatch && m.writes == 0 && m.data == before);
    }

    // 6. Mismatch at site 2 found by the first check: site 1 is never written.
    {
        auto m = make_game();
        m.data[(kCode - kBase) + 0x0D9272 + 30] ^= 0x40;
        const auto before = m.data;
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.failed_site == 1);
        CHECK(r.sites[0].state == SiteState::Original && !r.sites[0].wrote);
        CHECK(m.writes == 0 && m.data == before);
    }

    // 7. Site 2 changes underneath after site 1 was written: site 2 is not written, site 1 is reverted.
    {
        auto m = make_game();
        const std::uint8_t other[2]{0x34, 0x12};
        m.after_write = [&m, &other](std::uintptr_t address) {
            if (address == kCode + kSites[0].code_offset) m.site(1, other);
        };
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::WriteFailed && r.failed_site == 1);
        CHECK(m.site_is(0, kOriginal) && m.site_is(1, other));
        CHECK(!r.sites[0].wrote && !r.sites[1].wrote);
        CHECK(r.sites[1].state == SiteState::Mismatch && r.sites[1].mismatch_offset == 0x0D927A);
    }

    // 8. The write at site 2 fails: site 1 reverted.
    {
        auto m = make_game();
        m.fail_write_at = kCode + kSites[1].code_offset;
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::WriteFailed && r.failed_site == 1);
        CHECK(m.data == make_game().data);
    }

    // 9. A torn write at site 2 (one byte stored): site 2 and site 1 are both put back.
    {
        auto m = make_game();
        m.torn_write_at = kCode + kSites[1].code_offset;
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        // The undo of site 2 tears too, but its first byte is the only one that differed, so the
        // memory holds the original again; judged by what is read back.
        CHECK(r.outcome == Outcome::WriteFailed && r.failed_site == 1);
        CHECK(m.data == make_game().data);
    }

    // 9b. Site 2 cannot be put back at all (every write there fails after tearing once): reported as
    // RevertFailed; site 1 is still put back.
    {
        auto m = make_game();
        const auto site2 = kCode + kSites[1].code_offset;
        m.torn_write_at = site2;
        m.after_write = nullptr;
        int calls = 0;
        // Tear the first write, then refuse every later write there.
        struct Gate final : MemoryAccess {
            FakeMemory* m; std::uintptr_t site2; int* calls;
            bool read(std::uintptr_t a, void* o, std::size_t s) const noexcept override { return m->read(a, o, s); }
            bool write(std::uintptr_t a, const void* i, std::size_t s) const noexcept override {
                if (a == site2 && (*calls)++ > 0) return false;
                return m->write(a, i, s);
            }
        } gate;
        gate.m = &m; gate.site2 = site2; gate.calls = &calls;
        const auto r = set_patch_in_context(gate, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::RevertFailed && r.failed_site == 1);
        CHECK(m.site_is(0, kOriginal));
        CHECK(m.data[site2 - kBase] == 0x1A && m.data[site2 - kBase + 1] == 0x0B);
    }

    // 10. Site 1's write fails on enable: nothing changed at all.
    {
        auto m = make_game();
        m.fail_write_at = kCode + kSites[0].code_offset;
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::WriteFailed && r.failed_site == 0);
        CHECK(m.data == make_game().data);
    }

    // 11. Program not found / not gamemodes: nothing written, no site read.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, 0, kWeaponSet, true).outcome == Outcome::NotLoaded);
        m.put<std::uint32_t>(kProgram + kProgramHashOffset, 0x12345678u);  // no import names gamemodes
        auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::NotLoaded && r.code.failure != nullptr);
        CHECK(m.writes == 0);

        m = make_game();
        m.put<std::uint64_t>(kContext + script_context::kRootProgramOffset, 0);  // context lost its root
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::NotLoaded);

        // Two import records naming gamemodes: ambiguous, refused.
        m = make_game();
        m.put<std::uint64_t>(kImports + 24, kProgram);
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::NotLoaded);
        CHECK(m.writes == 0);

        // Wrong code size (another build) or a bad code pointer: refused before any site is read.
        m = make_game();
        m.put<std::uint32_t>(kProgram + kProgramCodeSizeOffset, kCodeSize + 4);
        r = set_patch(m, kProgram, kWeaponSet, true);
        CHECK(r.outcome == Outcome::BadProgram && r.sites[0].state == SiteState::Unknown && m.writes == 0);
        m = make_game();
        m.put<std::uint64_t>(kProgram + kProgramCodeOffset, 0x1000);
        CHECK(set_patch(m, kProgram, kWeaponSet, true).outcome == Outcome::BadProgram && m.writes == 0);
        // Code pointer into unreadable memory: Unreadable, nothing written.
        m = make_game();
        m.put<std::uint64_t>(kProgram + kProgramCodeOffset, 0x7FFF00000000ull);
        CHECK(set_patch(m, kProgram, kWeaponSet, true).outcome == Outcome::Unreadable && m.writes == 0);
    }

    // 12. Mixed state (some sites patched, some original), e.g. after an earlier failure: enable writes
    // only the original ones, disable only the patched ones.
    {
        auto m = make_game();
        m.site(0, kPatched);
        auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Changed && both(m, kPatched) && m.writes == 3);
        CHECK(!r.sites[0].wrote && r.sites[1].wrote && r.sites[2].wrote && r.sites[3].wrote);
        m = make_game();
        m.site(1, kPatched);
        m.writes = 0;
        r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::Changed && both(m, kOriginal) && m.writes == 1);
    }

    // 12b. A set an older trainer left half patched (only the two "no vehicle" sites): enable completes
    // it by writing just the two "vehicle not owned" sites; disable restores every patched site; a failed
    // write while completing it puts back what this call wrote and leaves the rest as found.
    {
        auto m = make_game();
        m.site(0, kPatched);
        m.site(1, kPatched);
        auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Changed && both(m, kPatched) && m.writes == 2);
        CHECK(!r.sites[0].wrote && !r.sites[1].wrote && r.sites[2].wrote && r.sites[3].wrote);
        r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::Changed && both(m, kOriginal) && m.data == make_game().data);

        m = make_game();
        m.site(0, kPatched);
        m.site(1, kPatched);
        const auto half = m.data;
        m.fail_write_at = kCode + kSites[3].code_offset;
        r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::WriteFailed && r.failed_site == 3);
        CHECK(m.data == half);  // site 2 was put back; sites 0 and 1 were never this call's to change

        // Disabling a half-patched set restores the patched sites and leaves the original ones alone.
        m = make_game();
        m.site(0, kPatched);
        m.site(1, kPatched);
        m.writes = 0;
        r = set_patch_in_context(m, kContext, kWeaponSet, false);
        CHECK(r.outcome == Outcome::Changed && m.writes == 2 && m.data == make_game().data);
        CHECK(!r.sites[2].wrote && !r.sites[3].wrote);
    }

    // 12c. The two new windows differ from each other and are checked: a damaged byte stops the set.
    {
        for (const std::uint32_t at : {0x0082FCu + 15u, 0x0D9379u + 16u}) {
            auto m = make_game();
            m.data[(kCode - kBase) + at] ^= 0x01;
            const auto before = m.data;
            const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
            CHECK(r.outcome == Outcome::Mismatch && r.failed_site >= 2 && r.sites[0].state == SiteState::Original);
            CHECK(r.sites[r.failed_site].mismatch_offset == at && m.writes == 0 && m.data == before);
        }
        CHECK(std::memcmp(kWheelNotOwnedContext, kPlainWheelNotOwnedContext, 24) != 0);
    }

    // 13. A reloaded program (new address, original bytes) is patched only after its own checks.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
        m.site(0, kOriginal);
        m.site(1, kOriginal);  // as a fresh copy would be
        const auto r = set_patch_in_context(m, kContext, kWeaponSet, true);
        CHECK(r.outcome == Outcome::Changed && both(m, kPatched));
    }

    // 14. Outfits set: one ONE-BYTE site, the operand of `ldfld.u8 +112` (op 57 = raw 95 71) at 0x2D67E5.
    static_assert(kOutfitSites[0].code_offset == 0x2D67E7 && kOutfitSites[0].length == 1 && kOutfitSet.count == 1);
    static_assert(kWeaponSites[0].length == 2 && kWeaponSites[1].length == 2);
    static_assert(((0x7195u * 0x3315u) & 0xFFFFu) == 57);
    // Operand byte 0 decodes as ((raw ^ 0x85) * 0x6D) & 0xFF.
    static_assert((((0xB5u ^ 0x85u) * 0x6Du) & 0xFFu) == 112 && (((0x15u ^ 0x85u) * 0x6Du) & 0xFFu) == 80);
    static_assert(kOutfitListContext[11] == 0x95 && kOutfitListContext[12] == 0x71 && kOutfitListContext[13] == 0xB5);
    const auto outfit_site = kCode + kOutfitSites[0].code_offset;
    const std::uint8_t kOutfitOriginal[2]{0xB5, 0xD7};  // the site byte and the stock byte after it
    const std::uint8_t kOutfitPatched[2]{0x15, 0xD7};
    auto outfit_is = [](const FakeMemory& m, const std::uint8_t (&value)[2]) {
        return std::memcmp(m.data.data() + (kCode - kBase) + kOutfitSites[0].code_offset, value, 2) == 0;
    };
    // Shorthands kept from the two-byte version of the outfits site.
    const auto& kUnsignedGreater = kOutfitOriginal;
    const auto& kSignedGreaterEq = kOutfitPatched;

    // 15. Outfits happy path, and it never touches the weapons sites.
    {
        auto m = make_game();
        auto r = set_patch_in_context(m, kContext, kOutfitSet, true);
        CHECK(r.outcome == Outcome::Changed && r.sites[0].address == outfit_site && r.sites[0].wrote);
        CHECK(outfit_is(m, kSignedGreaterEq) && both(m, kOriginal) && m.writes == 1);
        CHECK(r.sites[0].length == 1 && r.sites[0].before[0] == 0xB5 && r.sites[0].after[0] == 0x15);
        CHECK(r.sites[1].state == SiteState::Unknown);  // a one-site set reads nothing more
        auto expected = make_game();
        expected.put_bytes(outfit_site, kOperand80, 1);  // exactly one byte differs
        CHECK(m.data == expected.data);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::AlreadyInState);
        r = set_patch_in_context(m, kContext, kOutfitSet, false);
        CHECK(r.outcome == Outcome::Changed && m.data == make_game().data);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, false).outcome == Outcome::AlreadyInState);
    }

    // 16. Outfits mismatch (site bytes, context window, prologue): nothing written.
    {
        auto m = make_game();
        const std::uint8_t other = 0x16;
        m.put_bytes(outfit_site, &other, 1);
        auto before = m.data;
        auto r = set_patch_in_context(m, kContext, kOutfitSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.sites[0].mismatch_offset == 0x2D67E7);
        CHECK(r.sites[0].expected == 0xB5 && r.sites[0].found == 0x16);
        CHECK(m.writes == 0 && m.data == before);

        m = make_game();
        m.data[(kCode - kBase) + 0x2D67E8] ^= 0x10;  // the byte right after the one-byte site
        before = m.data;
        r = set_patch_in_context(m, kContext, kOutfitSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.sites[0].mismatch_offset == 0x2D67E8);
        CHECK(m.writes == 0 && m.data == before);

        m = make_game();
        m.data[(kCode - kBase) + 0x2D67DA + 20] ^= 0x10;
        before = m.data;
        r = set_patch_in_context(m, kContext, kOutfitSet, true);
        CHECK(r.outcome == Outcome::Mismatch && r.sites[0].mismatch_offset == 0x2D67DA + 20);
        CHECK(m.writes == 0 && m.data == before);

        m = make_game();
        m.data[(kCode - kBase) + 0x2D668E + 3] ^= 0x01;
        before = m.data;
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Mismatch);
        CHECK(m.writes == 0 && m.data == before);

        // A failed write leaves the original.
        m = make_game();
        m.fail_write_at = outfit_site;
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::WriteFailed);
        CHECK(m.data == make_game().data);
    }

    // 17. Independence: either set on alone, both on, and switching one off leaves the other on.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
        CHECK(both(m, kPatched) && outfit_is(m, kUnsignedGreater));
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Changed);
        CHECK(both(m, kPatched) && outfit_is(m, kSignedGreaterEq));
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, false).outcome == Outcome::Changed);
        CHECK(both(m, kOriginal) && outfit_is(m, kSignedGreaterEq));
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, false).outcome == Outcome::Changed);
        CHECK(both(m, kPatched) && outfit_is(m, kUnsignedGreater));

        // A broken weapons signature does not stop the outfits set, and the reverse.
        m = make_game();
        m.data[(kCode - kBase) + 0x0081F5 + 1] ^= 0x01;
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Mismatch);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Changed);
        m = make_game();
        m.data[(kCode - kBase) + 0x2D67DA] ^= 0x01;
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Mismatch);
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
    }

    // 18. Shutdown with both on: restoring each set brings back the untouched code.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, true).outcome == Outcome::Changed);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Changed);
        for (const auto* set : {&kWeaponSet, &kOutfitSet})
            CHECK(set_patch_in_context(m, kContext, *set, false).outcome == Outcome::Changed);
        CHECK(m.data == make_game().data);
        // Only one of them on: the other's restore writes nothing.
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, true).outcome == Outcome::Changed);
        m.writes = 0;
        CHECK(set_patch_in_context(m, kContext, kWeaponSet, false).outcome == Outcome::AlreadyInState && m.writes == 0);
        CHECK(set_patch_in_context(m, kContext, kOutfitSet, false).outcome == Outcome::Changed);
        CHECK(m.data == make_game().data);
    }

    // 19. The previous outfits site (0x26DE72, 16 69 -> A9 28) is none of this build's business:
    // stale patched bytes there are never read or written by either set.
    {
        auto m = make_game();
        const std::uint8_t old_patched[2]{0xA9, 0x28};
        m.put_bytes(kCode + 0x26DE72, old_patched, 2);
        const auto with_old = m.data;
        for (const auto* set : {&kOutfitSet, &kWeaponSet}) {
            CHECK(set_patch_in_context(m, kContext, *set, true).outcome == Outcome::Changed);
            CHECK(set_patch_in_context(m, kContext, *set, false).outcome == Outcome::Changed);
        }
        CHECK(m.data == with_old);
        for (const auto* set : {&kOutfitSet, &kWeaponSet})
            for (std::size_t i = 0; i < set->count; ++i) {
                const auto& site = set->sites[i];
                CHECK(!(site.context.start <= 0x26DE73 && 0x26DE72 < site.context.start + site.context.size));
                CHECK(!(site.prologue.start <= 0x26DE73 && 0x26DE72 < site.prologue.start + site.prologue.size));
            }
    }

    // 19b. Scooter Bros boats: the two list branches go to the next instruction.
    {
        // Operand byte i decodes as ((raw ^ key[i]) * 0x6D) & 0xFF, key 85 94; the branch is relative to
        // the operand, so 4 is the instruction after the 6-byte branch.
        constexpr auto target = [](const std::uint8_t (&raw)[kSiteBytes]) {
            return (((raw[0] ^ 0x85u) * 0x6Du) & 0xFFu) | ((((raw[1] ^ 0x94u) * 0x6Du) & 0xFFu) << 8);
        };
        static_assert(target(kBranchToNext) == 4);
        static_assert(0x28A6D7u + target(kSkipFirstBoatTest) == 0x28A96Cu);
        static_assert(0x28A6F7u + target(kSkipSecondBoatTest) == 0x28A96Cu);
    }

    // 19c. Scooter Bros boats: every site changes and comes back, one wrong byte stops all of them.
    {
        auto m = make_game();
        CHECK(set_patch_in_context(m, kContext, kScooterBoatSet, true).outcome == Outcome::Changed);
        auto expected = make_game();
        for (std::size_t i = 0; i < kScooterBoatSet.count; ++i) {
            const auto& site = kScooterBoatSet.sites[i];
            expected.put_bytes(kCode + site.code_offset, site.patched, site.length);
        }
        CHECK(m.data == expected.data);
        CHECK(set_patch_in_context(m, kContext, kScooterBoatSet, true).outcome == Outcome::AlreadyInState);
        CHECK(set_patch_in_context(m, kContext, kScooterBoatSet, false).outcome == Outcome::Changed);
        CHECK(m.data == make_game().data);

        const auto& last = kScooterBoatSet.sites[kScooterBoatSet.count - 1];
        m.data[(kCode - kBase) + last.code_offset + last.length - 1] ^= 0x01;
        const auto before = m.data;
        CHECK(set_patch_in_context(m, kContext, kScooterBoatSet, true).outcome == Outcome::Mismatch);
        CHECK(m.data == before);
    }

    // 20. The link between the toggles: outfits on brings weapons on, weapons off takes outfits off,
    // outfits off and weapons on leave the other as it is.
    {
        for (const bool w : {false, true})
            for (const bool o : {false, true}) {
                const Wanted now{w, o};
                CHECK(wanted_after(now, true, true) == (Wanted{true, true}));
                CHECK(wanted_after(now, false, false) == (Wanted{false, false}));
                CHECK(wanted_after(now, true, false) == (Wanted{w, false}));
                CHECK(wanted_after(now, false, true) == (Wanted{true, o}));
            }
        CHECK(consistent(Wanted{false, true}) == (Wanted{false, false}));
        CHECK(consistent(Wanted{true, true}) == (Wanted{true, true}));
        CHECK(consistent(Wanted{true, false}) == (Wanted{true, false}));
    }

    std::puts("loadout_anywhere: all checks passed");
    return 0;
}
