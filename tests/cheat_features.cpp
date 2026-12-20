#include "cheat_features.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace cheat_features;

    // 1. Pre-setting KeepSavingAndProgress sets 0x08 | 0x10 and preserves unrelated bits.
    {
        const std::uint32_t base = 0x01u | kFlagActive | 0x04u | 0x20u | 0x40u;
        const std::uint32_t out = compute_target_flags(
            base, true, false, false, false, false, false);
        CHECK(out == (base | kFlagPenaltiesApplied | kFlagWarningToastShown));
    }

    // 2. Turning KeepSavingAndProgress off clears 0x08 only if we managed it.
    {
        const std::uint32_t active = kFlagActive | kFlagPenaltiesApplied | kFlagWarningToastShown;
        const std::uint32_t cleared = compute_target_flags(
            active, false, false, false, true, false, false);
        CHECK((cleared & kFlagPenaltiesApplied) == 0);
        CHECK((cleared & kFlagActive) != 0);

        const std::uint32_t untouched = compute_target_flags(
            active, false, false, false, false, false, false);
        CHECK(untouched == active);
    }

    // 3. UnlockBeforeStoryEnd sets 0x80 without 0x100; UnlockAll sets both 0x80 and 0x100.
    {
        const std::uint32_t pre_story = compute_target_flags(
            0x01u, false, true, false, false, false, false);
        CHECK((pre_story & kFlagBypassStoryGate) != 0);
        CHECK((pre_story & kFlagBypassChallengeGate) == 0);

        const std::uint32_t all = compute_target_flags(
            0x01u, false, false, true, false, false, false);
        CHECK((all & kFlagBypassStoryGate) != 0);
        CHECK((all & kFlagBypassChallengeGate) != 0);

        // Turning UnlockAll off while UnlockBeforeStoryEnd remains on keeps 0x80 and clears 0x100.
        const std::uint32_t back_to_pre_story = compute_target_flags(
            all, false, true, false, false, true, true);
        CHECK((back_to_pre_story & kFlagBypassStoryGate) != 0);
        CHECK((back_to_pre_story & kFlagBypassChallengeGate) == 0);

        // Turning both off clears 0x80 and 0x100.
        const std::uint32_t off = compute_target_flags(
            all, false, false, false, false, true, true);
        CHECK(off == 0x01u);
    }

    // 4. Vtable slot 8 validation.
    CHECK(is_valid_t829_vtable(0x09B068u));
    CHECK(!is_valid_t829_vtable(0x000000u));
    CHECK(!is_valid_t829_vtable(0x09B060u));

    // 5. Cheat unlock hash table is strictly sorted and unlock override logic is exact.
    {
        CHECK(std::size(kCheatUnlockHashes) == 61);
        CHECK(std::is_sorted(std::begin(kCheatUnlockHashes), std::end(kCheatUnlockHashes)));
        for (std::size_t i = 1; i < std::size(kCheatUnlockHashes); ++i) {
            CHECK(kCheatUnlockHashes[i - 1] < kCheatUnlockHashes[i]);
        }

        CHECK(!should_override_unlock(kStoryCompleteUnlockHash, false, false));
        CHECK(should_override_unlock(kStoryCompleteUnlockHash, true, false));
        CHECK(should_override_unlock(kStoryCompleteUnlockHash, false, true));

        CHECK(!should_override_unlock(0x008ED056u, false, false));
        CHECK(!should_override_unlock(0x008ED056u, true, false));
        CHECK(should_override_unlock(0x008ED056u, false, true));

        CHECK(!should_override_unlock(0xFDE0F9EEu, true, false));
        CHECK(should_override_unlock(0xFDE0F9EEu, false, true));

        CHECK(!should_override_unlock(0x12345678u, true, true));
        CHECK(!should_override_unlock(0u, true, true));

        // Forced unlock: only the forced hash, only mask 2, nothing when none is forced.
        CHECK(should_force_unlock(0x80718941u, 0x80718941u, kUnlockMaskEarned));
        CHECK(!should_force_unlock(0xEE916660u, 0x80718941u, kUnlockMaskEarned));
        CHECK(!should_force_unlock(0x80718941u, 0x80718941u, 1));
        CHECK(!should_force_unlock(0x80718941u, 0, kUnlockMaskEarned));
        CHECK(!should_force_unlock(0, 0, kUnlockMaskEarned));
        CHECK(kUnlockMaskEarned == 2);
    }

    std::printf("cheat_features_logic: all checks passed.\n");
    return 0;
}
