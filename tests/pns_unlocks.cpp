// Pay 'n' Spray unlocks: the pure logic (pns_unlocks.hpp).
#include "pns_unlocks.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

using namespace pns_unlocks;

namespace {

constexpr EntryView kGood{true, true, true, 0x00};

Decision decide(EntryView entry, std::uint8_t restricted = 0, std::uint32_t mode = 0, bool restricted_ok = true,
                bool mode_ok = true) {
    return decide_unlock(entry, restricted_ok, restricted, mode_ok, mode);
}

}  // namespace

int main() {
    // Groups: contents and order.
    {
        const auto basic = group_list(Group::RegistrationAndSelling);
        CHECK(basic.count == 3);
        CHECK(basic.hashes[0] == 0xC5148B35u && basic.hashes[1] == 0x9DEA54FBu && basic.hashes[2] == 0x9E77F306u);
        const auto adv = group_list(Group::AdvancedTrackers);
        CHECK(adv.count == 4);
        CHECK(adv.hashes[0] == 0xC5148B35u && adv.hashes[1] == 0x9DEA54FBu && adv.hashes[2] == 0x9E77F306u &&
              adv.hashes[3] == 0x74113C00u);
    }
    // Group progress: skip already unlocked, stop at the first failure.
    {
        GroupProgress p;
        CHECK(apply_step(p, 1, Step::AlreadyUnlocked));
        CHECK(apply_step(p, 2, Step::Unlocked));
        CHECK(p.newly == 1 && p.already == 1 && !p.stopped);
        CHECK(group_outcome(p) == Outcome::Unlocked && succeeded(group_outcome(p)));
        CHECK(summarize(p, 3) == "1 newly unlocked, 1 already unlocked (of 3)");
        CHECK(!apply_step(p, 0x9E77F306u, Step::NotChanged));
        CHECK(p.stopped && p.stop_hash == 0x9E77F306u && group_outcome(p) == Outcome::NotChanged);
        p.reason = "why";
        CHECK(summarize(p, 3) == "1 newly unlocked, 1 already unlocked (of 3); stopped at 0x9E77F306 (not changed): why");
        GroupProgress q;
        CHECK(apply_step(q, 1, Step::AlreadyUnlocked));
        CHECK(group_outcome(q) == Outcome::AlreadyUnlocked && succeeded(group_outcome(q)));
        CHECK(!apply_step(q, 2, Step::Refused) && group_outcome(q) == Outcome::Refused && !succeeded(group_outcome(q)));
        // Steps after a stop are not taken by the caller; the counts stay as they were.
        CHECK(q.newly == 0 && q.already == 1 && q.stop_hash == 2);
        GroupProgress r;
        CHECK(!apply_step(r, 3, Step::Faulted) && group_outcome(r) == Outcome::Faulted && !succeeded(group_outcome(r)));
        CHECK(!succeeded(Outcome::NotChanged));
        CHECK(GroupProgress{}.newly == 0 && group_outcome(GroupProgress{}) == Outcome::AlreadyUnlocked);
    }
    // The hash table.
    CHECK(kHashCount == 4);
    CHECK(hash_index(0xC5148B35u) == 0);
    CHECK(hash_index(0x9DEA54FBu) == 1);
    CHECK(hash_index(0x9E77F306u) == 2);
    CHECK(hash_index(0x74113C00u) == 3);
    CHECK(hash_index(0) == kHashCount);
    CHECK(hash_index(0x80718941u) == kHashCount);

    // Constants that must match the brief / retail exe.
    CHECK(kEarnRva == 0x0093E830);
    CHECK(kUnlockManagerGlobalRva == 0x0A922F90);
    CHECK(kRestrictedByteRva == 0x07453DBE);
    const std::uint8_t prologue[kPrologueSize] = {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28,
                                                  0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7, 0x48, 0x89};
    CHECK(prologue_matches(prologue));
    for (std::size_t i = 0; i < kPrologueSize; ++i) {
        std::uint8_t changed[kPrologueSize];
        std::memcpy(changed, prologue, kPrologueSize);
        changed[i] ^= 0x01;
        CHECK(!prologue_matches(changed));
    }
    std::uint8_t hooked[kPrologueSize];
    std::memcpy(hooked, prologue, kPrologueSize);
    hooked[0] = 0xE9;  // a jmp patched over the entry
    CHECK(!prologue_matches(hooked));

    // New flags from old flags: keep 0x08 and 0x10, add 0x02 | 0x04, drop 0x80 and everything else.
    CHECK(earn_new_flags(0x00) == 0x06);
    CHECK(earn_new_flags(0x01) == 0x06);
    CHECK(earn_new_flags(0x02) == 0x06);
    CHECK(earn_new_flags(0x04) == 0x06);
    CHECK(earn_new_flags(0x08) == 0x0E);
    CHECK(earn_new_flags(0x10) == 0x16);
    CHECK(earn_new_flags(0x18) == 0x1E);
    CHECK(earn_new_flags(0x80) == 0x06);
    CHECK(earn_new_flags(0x60) == 0x06);
    CHECK(earn_new_flags(0xFF) == 0x1E);
    // What Earn writes: (old & 1) | newFlags.
    CHECK(expected_after(0x00) == 0x06);
    CHECK(expected_after(0x01) == 0x07);
    CHECK(expected_after(0x81) == 0x07);
    CHECK(expected_after(0x09) == 0x0F);
    CHECK(expected_after(0xFF) == 0x1F);
    for (unsigned old = 0; old < 256; ++old) {
        const auto after = expected_after(static_cast<std::uint8_t>(old));
        CHECK(fully_unlocked(after));
        CHECK((after & kFlagNotSaved) == 0);
        CHECK((after & 0x18) == (old & 0x18));
        CHECK((after & 0x01) == (old & 0x01));
    }
    const auto record = make_record(0x74113C00u, 0x88);
    CHECK(record.hash == 0x74113C00u);
    CHECK(record.new_flags == 0x0E);
    CHECK(record.changed_mask == 0x06);

    // Success needs both bits.
    CHECK(earn_succeeded(0x06));
    CHECK(earn_succeeded(0x87));
    CHECK(!earn_succeeded(0x02));
    CHECK(!earn_succeeded(0x04));
    CHECK(!earn_succeeded(0x00));
    CHECK(!earn_succeeded(0xF9));

    // Decision order: table, registered, flags, restricted, mode, already unlocked.
    CHECK(decide(kGood) == Decision::Proceed);
    CHECK(decide({false, true, true, 0x06}, 0x04, 1, false, false) == Decision::TableUnreadable);
    CHECK(decide({true, false, true, 0x06}, 0x04, 1, false, false) == Decision::NotRegistered);
    CHECK(decide({true, false, false, 0x00}) == Decision::NotRegistered);
    CHECK(decide({true, true, false, 0x06}, 0x04, 1, false, false) == Decision::FlagsUnreadable);
    CHECK(decide({true, true, true, 0x06}, 0x00, 1, false, false) == Decision::RestrictedUnreadable);
    CHECK(decide({true, true, true, 0x06}, 0x04, 1, true, false) == Decision::Restricted);
    CHECK(decide(kGood, 0xFF) == Decision::Restricted);
    CHECK(decide(kGood, 0xFB) == Decision::Proceed);   // other bits of the byte do not matter
    CHECK(decide({true, true, true, 0x06}, 0x00, 1, true, false) == Decision::ModeUnreadable);
    CHECK(decide({true, true, true, 0x06}, 0x00, 1) == Decision::ModeSuppressed);
    CHECK(decide(kGood, 0x00, 0xFFFFFFFFu) == Decision::ModeSuppressed);
    CHECK(decide(kGood, 0x00, 0x02) == Decision::Proceed);  // bit 1 alone is not the suppress bit
    CHECK(decide({true, true, true, 0x06}) == Decision::AlreadyUnlocked);
    CHECK(decide({true, true, true, 0x07}) == Decision::AlreadyUnlocked);
    CHECK(decide({true, true, true, 0x8E}) == Decision::AlreadyUnlocked);
    CHECK(decide({true, true, true, 0x02}) == Decision::Proceed);  // unlocked but not visible
    CHECK(decide({true, true, true, 0x04}) == Decision::Proceed);  // visible but not unlocked
    CHECK(decide({true, true, true, 0x80}) == Decision::Proceed);
    for (int d = 0; d <= static_cast<int>(Decision::AlreadyUnlocked); ++d)
        CHECK(describe(static_cast<Decision>(d)) != nullptr && describe(static_cast<Decision>(d))[0] != '?');

    // The Earn target must be inside .text with 16 bytes left.
    constexpr std::uintptr_t start = 0x140001000, end = 0x145F40966;
    CHECK(earn_in_text(0x14093E830, start, end));
    CHECK(earn_in_text(start, start, end));
    CHECK(earn_in_text(end - kPrologueSize, start, end));
    CHECK(!earn_in_text(end - kPrologueSize + 1, start, end));
    CHECK(!earn_in_text(end, start, end));
    CHECK(!earn_in_text(end + 0x1000, start, end));
    CHECK(!earn_in_text(start - 1, start, end));
    CHECK(!earn_in_text(0x14093E830, 0, end));
    CHECK(!earn_in_text(0x14093E830, start, start));
    CHECK(!earn_in_text(0x14093E830, end, start));
    CHECK(!earn_in_text(0, start, end));

    // What the cache keeps of an entry.
    const auto unreadable = to_status({false, false, false, 0});
    CHECK(unreadable.state == HashState::TableUnreadable);
    const auto missing = to_status({true, false, false, 0});
    CHECK(missing.state == HashState::NotRegistered);
    const auto flags = to_status({true, true, true, 0x16});
    CHECK(flags.state == HashState::Flags && flags.flags_readable && flags.flags == 0x16);
    const auto no_flags = to_status({true, true, false, 0x16});
    CHECK(no_flags.state == HashState::Flags && !no_flags.flags_readable);
    CHECK(HashStatus{}.state == HashState::NotRead);

    // Row state from the four entries (registration, selling, standard, advanced).
    {
        const HashStatus set{HashState::Flags, true, 0x06};
        const HashStatus legit{HashState::Flags, true, 0x0F};
        const HashStatus clear{HashState::Flags, true, 0x00};
        const HashStatus half{HashState::Flags, true, 0x02};
        const HashStatus unread{};
        const HashStatus no_table{HashState::TableUnreadable};
        const HashStatus unregistered{HashState::NotRegistered};
        const HashStatus bad_flags{HashState::Flags, false, 0x06};
        using G = Group;
        const auto row = [](HashStatus a, HashStatus b, HashStatus c, HashStatus d, G g) {
            const HashStatus h[kHashCount] = {a, b, c, d};
            return row_state(h, g);
        };
        // Nothing read yet: both unknown.
        CHECK(row(unread, unread, unread, unread, G::RegistrationAndSelling) == RowState::Unknown);
        CHECK(row(unread, unread, unread, unread, G::AdvancedTrackers) == RowState::Unknown);
        // Early save: all clear.
        CHECK(row(clear, clear, clear, clear, G::RegistrationAndSelling) == RowState::NotUnlocked);
        CHECK(row(clear, clear, clear, clear, G::AdvancedTrackers) == RowState::NotUnlocked);
        // After the first button: row 1 unlocked, row 2 not.
        CHECK(row(set, set, set, clear, G::RegistrationAndSelling) == RowState::Unlocked);
        CHECK(row(set, set, set, clear, G::AdvancedTrackers) == RowState::NotUnlocked);
        // All four (the game's own standard flag is 0x0F).
        CHECK(row(set, set, legit, set, G::RegistrationAndSelling) == RowState::Unlocked);
        CHECK(row(set, set, legit, set, G::AdvancedTrackers) == RowState::Unlocked);
        // Advanced set alone does not make row 2 unlocked, and row 1 ignores the advanced flag.
        CHECK(row(clear, clear, clear, set, G::AdvancedTrackers) == RowState::NotUnlocked);
        CHECK(row(set, set, clear, set, G::RegistrationAndSelling) == RowState::NotUnlocked);
        CHECK(row(set, set, set, unread, G::RegistrationAndSelling) == RowState::Unlocked);
        CHECK(row(set, set, set, unregistered, G::RegistrationAndSelling) == RowState::Unlocked);
        // One bit is not enough.
        CHECK(row(half, set, set, set, G::RegistrationAndSelling) == RowState::NotUnlocked);
        CHECK(row(set, set, half, set, G::AdvancedTrackers) == RowState::NotUnlocked);
        // Anything unread, unreadable or unregistered in the group makes the row unknown, even when another
        // flag is known to be clear.
        CHECK(row(clear, unread, set, set, G::RegistrationAndSelling) == RowState::Unknown);
        CHECK(row(set, set, set, no_table, G::AdvancedTrackers) == RowState::Unknown);
        CHECK(row(set, set, set, unregistered, G::AdvancedTrackers) == RowState::Unknown);
        CHECK(row(clear, clear, unregistered, clear, G::RegistrationAndSelling) == RowState::Unknown);
        CHECK(row(set, bad_flags, set, set, G::RegistrationAndSelling) == RowState::Unknown);
        CHECK(row(set, set, set, bad_flags, G::AdvancedTrackers) == RowState::Unknown);
    }

    // What a row shows and whether its button works.
    CHECK(display(RowState::Unknown, Job::Idle) == Display::Unavailable);
    CHECK(display(RowState::NotUnlocked, Job::Idle) == Display::NotUnlocked);
    CHECK(display(RowState::Unlocked, Job::Idle) == Display::Unlocked);
    CHECK(display(RowState::Unknown, Job::Running) == Display::Checking);
    CHECK(display(RowState::Unlocked, Job::Running) == Display::Checking);
    CHECK(display(RowState::NotUnlocked, Job::Failed) == Display::Failed);
    CHECK(display(RowState::Unlocked, Job::Failed) == Display::Unlocked);
    CHECK(display(RowState::Unknown, Job::Failed) == Display::Unavailable);
    CHECK(can_unlock(Display::NotUnlocked));
    CHECK(can_unlock(Display::Failed));
    CHECK(!can_unlock(Display::Unlocked));
    CHECK(!can_unlock(Display::Unavailable));
    CHECK(!can_unlock(Display::Checking));

    // Footer lines.
    CHECK(footer_text(Group::RegistrationAndSelling, Outcome::Unlocked) == i18n::Text::PnsBasicUnlocked);
    CHECK(footer_text(Group::AdvancedTrackers, Outcome::Unlocked) == i18n::Text::PnsAdvancedUnlocked);
    for (int g = 0; g < static_cast<int>(kGroupCount); ++g) {
        const auto group = static_cast<Group>(g);
        CHECK(footer_text(group, Outcome::AlreadyUnlocked) == i18n::Text::PnsAlreadyUnlocked);
        CHECK(footer_text(group, Outcome::NotChanged) == i18n::Text::PnsNotChanged);
        CHECK(footer_text(group, Outcome::Refused) == i18n::Text::PnsRefused);
        CHECK(footer_text(group, Outcome::Faulted) == i18n::Text::PnsFaulted);
    }
    CHECK(std::strcmp(describe(Group::RegistrationAndSelling), "registration and selling") == 0);
    CHECK(std::strcmp(describe(Group::AdvancedTrackers), "advanced trackers") == 0);

    // Status refresh: only while the page asks, every 2 s.
    CHECK(!status_poll_due(10000, 0, 0));             // never asked
    CHECK(status_poll_due(10000, 9990, 0));           // asked, never polled
    CHECK(!status_poll_due(10000, 9990, 9000));       // polled 1 s ago
    CHECK(status_poll_due(10000, 9990, 8000));        // polled 2 s ago
    CHECK(!status_poll_due(10000, 7000, 0));          // the page stopped asking 3 s ago
    CHECK(status_poll_due(10000, 7001, 0));
    for (int s = 0; s <= static_cast<int>(Step::Faulted); ++s) CHECK(describe(static_cast<Step>(s))[0] != '?');

    std::puts("pns_unlocks: all checks passed");
    return 0;
}
