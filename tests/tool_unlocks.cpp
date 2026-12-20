// Tool unlocks: which tools component is the player's, how a has-tool answer is read, and when an add is tried.
#include "tool_unlocks.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

// Fake address space: byte blocks at chosen addresses. Anything outside a block is unreadable.
class FakeMemory final : public script_context::MemoryReader {
public:
    void map(std::uintptr_t base, std::size_t size) { blocks_[base].assign(size, 0); }
    template <typename T> void put(std::uintptr_t address, T value) {
        for (auto& [base, data] : blocks_)
            if (address >= base && address + sizeof(T) <= base + data.size()) {
                std::memcpy(data.data() + (address - base), &value, sizeof(T));
                return;
            }
        std::fprintf(stderr, "test bug: no block for %llx\n", static_cast<unsigned long long>(address));
        std::abort();
    }
    void unmap(std::uintptr_t base) { blocks_.erase(base); }
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        for (const auto& [base, data] : blocks_)
            if (address >= base && address + size <= base + data.size()) {
                std::memcpy(out, data.data() + (address - base), size);
                return true;
            }
        return false;
    }
private:
    std::map<std::uintptr_t, std::vector<std::uint8_t>> blocks_;
};

using namespace tool_unlocks;

constexpr std::uintptr_t kComponent = 0x100000;
constexpr std::uintptr_t kEntity = 0x200000;
constexpr std::uintptr_t kRecord = 0x300000;
constexpr std::uintptr_t kHost = 0x400000;
constexpr std::uintptr_t kRequests = 0x500000;
constexpr std::int32_t kPlayer = 0x1234567;

// A well-formed component: S is a T422 with the player's handle, a host and a request manager.
FakeMemory player_component(std::uint64_t entity_type = kEntityTypeHash) {
    FakeMemory m;
    m.map(kComponent, 0x40);
    m.map(kEntity, 0x80);
    m.map(kRecord, 0x40);
    m.put<std::uintptr_t>(kComponent + kComponentEntity, kEntity);
    m.put<std::uint64_t>(kEntity, 0xAB00000000000000ull | kRecord);  // flags in the top byte are ignored
    m.put<std::uint64_t>(kRecord + kTypeRecordHash, entity_type);
    m.put<std::int32_t>(kEntity + kEntityHandle, kPlayer);
    m.put<std::uintptr_t>(kEntity + kEntityHost, kHost);
    m.put<std::uintptr_t>(kEntity + kEntityRequests, kRequests);
    return m;
}

}  // namespace

int main() {
    // 1. Offsets: VM field +N is at object + 8 + N (re-kit/reports/snap-gun-early-unlock.md).
    static_assert(kComponentEntity == 0x08 && kEntityHandle == 0x08 && kEntityHost == 0x20 && kEntityRequests == 0x30);
    static_assert(kAwardsSourceHash == 0x43B7248Bu);
    static_assert(kHasToolFunction == 0x19DDD9u && kRestoreFunction == 0x5CA918u);
    static_assert(kComponentTypeHash == 0x4937F08DD64A43A0ull && kSharedProgramHash == 0x08D17348u);

    // 2. Hash arguments are pushed like push.i32: sign-extended.
    static_assert(script_int(0xEE916660u) == 0xFFFFFFFFEE916660ull);
    static_assert(script_int(0x43B7248Bu) == 0x0000000043B7248Bull);
    static_assert(script_int(1) == 1 && script_int(0) == 0);

    // 3. The player's component is accepted, for both entity types.
    {
        const auto m = player_component();
        const auto i = inspect(m, kComponent);
        CHECK(i.verdict == Verdict::Accepted && i.entity == kEntity && i.handle == kPlayer);
        CHECK(is_player(i, kPlayer));
        CHECK(!is_player(i, kPlayer + 1));
        CHECK(!is_player(i, 0));
        const auto sub = player_component(kEntitySubTypeHash);
        CHECK(inspect(sub, kComponent).verdict == Verdict::Accepted);
    }

    // 4. Each missing piece rejects the component, and a rejected one never matches the player.
    {
        auto m = player_component();
        m.put<std::uintptr_t>(kComponent + kComponentEntity, 0);
        auto i = inspect(m, kComponent);
        CHECK(i.verdict == Verdict::NoEntity && !is_player(i, kPlayer));

        m = player_component();
        m.put<std::uintptr_t>(kEntity + kEntityHost, 0);
        i = inspect(m, kComponent);
        CHECK(i.verdict == Verdict::NoHost && !is_player(i, kPlayer));

        m = player_component();
        m.put<std::uintptr_t>(kEntity + kEntityRequests, 0);
        i = inspect(m, kComponent);
        CHECK(i.verdict == Verdict::NoRequests && !is_player(i, kPlayer));

        m = player_component(0x1122334455667788ull);
        i = inspect(m, kComponent);
        CHECK(i.verdict == Verdict::WrongEntityType && i.entity_type == 0x1122334455667788ull && !is_player(i, kPlayer));

        // An entity pointer that is not an aligned object, or whose header names no record.
        m = player_component();
        m.put<std::uintptr_t>(kComponent + kComponentEntity, kEntity + 4);
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);
        m = player_component();
        m.put<std::uintptr_t>(kComponent + kComponentEntity, 0x8);
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);
        m = player_component();
        m.put<std::uint64_t>(kEntity, 0);
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);
        m = player_component();
        m.put<std::uint64_t>(kEntity, kRecord + 4);
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);
        m = player_component();
        m.put<std::uint64_t>(kEntity, 0x0000800000000000ull | kRecord);  // not a user-mode pointer
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);
    }

    // 5. Unreadable memory is never a match, whichever read fails.
    {
        auto m = player_component();
        m.unmap(kComponent);
        CHECK(inspect(m, kComponent).verdict == Verdict::Unreadable);
        m = player_component();
        m.unmap(kRecord);
        CHECK(inspect(m, kComponent).verdict == Verdict::Unreadable);
        m = player_component();
        m.unmap(kEntity);
        CHECK(inspect(m, kComponent).verdict == Verdict::BadEntity);  // the entity header cannot be read
        CHECK(inspect(FakeMemory{}, kComponent).verdict == Verdict::Unreadable);
        CHECK(!is_player(inspect(FakeMemory{}, kComponent), kPlayer));
        // The handle field is the last read: a short block that ends before it.
        FakeMemory tail = player_component();
        tail.unmap(kEntity);
        tail.map(kEntity, 0x10);  // header and handle readable, host and request manager not
        tail.put<std::uint64_t>(kEntity, kRecord);
        CHECK(inspect(tail, kComponent).verdict == Verdict::Unreadable);
        // A misaligned component is refused before anything is read.
        CHECK(inspect(player_component(), kComponent + 4).verdict == Verdict::Unreadable);
    }

    // 6. Among many components only the player's matches (prototypes, other entities).
    {
        constexpr std::uintptr_t kOther = 0x600000, kOtherEntity = 0x700000;
        auto m = player_component();
        m.map(kOther, 0x40);
        m.map(kOtherEntity, 0x80);
        m.put<std::uintptr_t>(kOther + kComponentEntity, kOtherEntity);
        m.put<std::uint64_t>(kOtherEntity, kRecord);
        m.put<std::int32_t>(kOtherEntity + kEntityHandle, kPlayer + 99);
        m.put<std::uintptr_t>(kOtherEntity + kEntityHost, kHost);
        m.put<std::uintptr_t>(kOtherEntity + kEntityRequests, kRequests);
        CHECK(inspect(m, kOther).verdict == Verdict::Accepted && !is_player(inspect(m, kOther), kPlayer));
        CHECK(is_player(inspect(m, kComponent), kPlayer));
    }

    // 7. Handles: the game's own are 0xC0000002/3; 0 and -1 mean "no handle" and never match.
    {
        CHECK(valid_handle(static_cast<std::int32_t>(0xC0000002u)) && valid_handle(static_cast<std::int32_t>(0xC0000003u)));
        CHECK(valid_handle(1) && valid_handle(0x1234567));
        CHECK(!valid_handle(0) && !valid_handle(-1));
        auto m = player_component();
        m.put<std::int32_t>(kEntity + kEntityHandle, static_cast<std::int32_t>(0xC0000002u));
        const auto i = inspect(m, kComponent);
        CHECK(is_player(i, static_cast<std::int32_t>(0xC0000002u)));
        CHECK(!is_player(i, static_cast<std::int32_t>(0xC0000003u)));
        m.put<std::int32_t>(kEntity + kEntityHandle, -1);
        CHECK(!is_player(inspect(m, kComponent), -1));
        CHECK(!is_player(inspect(m, kComponent), 0));
    }

    // 7b. The player's candidates are de-duplicated by component address, bounded and counted.
    {
        CandidateSet set;
        set.add(0x1000, 0xA000);
        set.add(0x2000, 0xB000);
        set.add(0x1000, 0xA000);  // the scan met the same object twice
        CHECK(set.count == 2 && set.duplicates == 1 && set.dropped == 0);
        for (std::uintptr_t n = 0; n < 40; ++n) set.add(0x10000 + n * 8, 0xC000 + n);
        CHECK(set.count == CandidateSet::kCapacity && set.dropped == 40 - (CandidateSet::kCapacity - 2));
    }

    // 7c. Selecting the target. Registries hold one S each for the handle; held candidates decide.
    {
        auto reg = [](std::uintptr_t address, std::uintptr_t entity) { return RegistryEntry{address, kRegistryTypeHash, entity}; };
        CandidateSet none;
        RegistryList nothing;
        CHECK(select(none, nothing).basis == Basis::NoCandidate && !may_give(Basis::NoCandidate));

        // The early save of the game log: a long-lived registry (low address) and three transient ones.
        CandidateSet set;
        set.add(0x2841416E8, 0x28418C630);  // held by the persistent registry
        set.add(0x2843185B8, 0x28427D830);
        set.add(0x2843190D0, 0x28427E530);
        set.add(0x28431AE30, 0x28434C930);  // not held by any registry
        RegistryList list;
        list.add(reg(0x28426B830, 0x28427D830));
        list.add(reg(0x2840715D0, 0x28418C630));
        list.add(reg(0x28426BC90, 0x28427E530));
        list.asked = 3; list.answered = 3;
        const auto sel = select(set, list);
        CHECK(sel.basis == Basis::Registered && may_give(sel.basis));
        CHECK(sel.target == 0 && sel.held_count == 3);
        CHECK(sel.held[0] && sel.held[1] && sel.held[2] && !sel.held[3]);

        // Only the held candidates decide; the unheld one never vetoes, and held ones must agree.
        const Owned all_no[] = {Owned::No, Owned::No, Owned::No, Owned::Yes};
        CHECK(combine(sel, all_no, 4) == Owned::No);
        const Owned all_yes[] = {Owned::Yes, Owned::Yes, Owned::Yes, Owned::No};
        CHECK(combine(sel, all_yes, 4) == Owned::Yes);
        const Owned mixed[] = {Owned::No, Owned::Yes, Owned::No, Owned::No};
        CHECK(combine(sel, mixed, 4) == Owned::Unknown);
        const Owned unknown[] = {Owned::No, Owned::No, Owned::Unknown, Owned::No};
        CHECK(combine(sel, unknown, 4) == Owned::Unknown);

        // The target is the candidate of the lowest-address registry that holds one.
        RegistryList swapped;
        swapped.add(reg(0x28426B830, 0x28427D830));
        swapped.add(reg(0x2840715D0, 0x0));          // the oldest answered "no entry": not a holder
        swapped.add(reg(0x28426BC90, 0x28427E530));
        swapped.answered = 3;
        const auto sel2 = select(set, swapped);
        CHECK(sel2.basis == Basis::Registered && sel2.target == 1 && sel2.held_count == 2);

        // Late save: one registry, one candidate.
        CandidateSet late;
        late.add(0x28415C2E8, 0x284188530);
        RegistryList one;
        one.add(reg(0x2840915D0, 0x284188530));
        one.answered = 1;
        const auto sel3 = select(late, one);
        CHECK(sel3.basis == Basis::Registered && sel3.target == 0);
        const Owned yes1[] = {Owned::Yes};
        CHECK(combine(sel3, yes1, 1) == Owned::Yes);

        // Registries answered but hold none of the candidates: nothing is given.
        RegistryList miss;
        miss.add(reg(0x2840915D0, 0xDEAD000));
        miss.answered = 1;
        const auto sel4 = select(late, miss);
        CHECK(sel4.basis == Basis::NotRegistered && !may_give(sel4.basis) && combine(sel4, yes1, 1) == Owned::Unknown);

        // No registry answered: a lone candidate may be checked but never given; several are ambiguous.
        RegistryList silent;
        const auto sel5 = select(late, silent);
        CHECK(sel5.basis == Basis::Unique && !may_give(sel5.basis) && combine(sel5, yes1, 1) == Owned::Yes);
        CHECK(select(set, silent).basis == Basis::Ambiguous);
        CandidateSet cut = late;
        cut.dropped = 1;
        CHECK(select(cut, silent).basis == Basis::Ambiguous);
        const Owned any[] = {Owned::No, Owned::No, Owned::No, Owned::No};
        CHECK(combine(select(set, silent), any, 4) == Owned::Unknown);
    }

    // 7d. The registry list is bounded.
    {
        RegistryList list;
        for (std::uintptr_t n = 0; n < 20; ++n) list.add({0x1000 + n * 8, kRegistryTypeHash, 0});
        CHECK(list.count == RegistryList::kCapacity);
    }

    // 7e. Candidates that cannot be told apart count only when they agree.
    CHECK(agree(Owned::No, Owned::No) == Owned::No && agree(Owned::Yes, Owned::Yes) == Owned::Yes);
    CHECK(agree(Owned::No, Owned::Yes) == Owned::Unknown && agree(Owned::Yes, Owned::Unknown) == Owned::Unknown);
    CHECK(agree(Owned::Unknown, Owned::Unknown) == Owned::Unknown);

    // 7f. The game's registry and lookup identifiers (re-kit/reports/snap-gun-early-unlock.md, "Player lookup").
    static_assert(kRegistryTypeHash == 0xC1DE79A91C5261C8ull && kRegistrySubTypeHash == 0x6C56DD94BBB86EB9ull);
    static_assert(kEntityToHandleNative == 0x5C09919CEC2DCB5Dull && kRegistryGetFunction == 0x44E238u);
    static_assert(kRegistryDictionary == 8 + 112);
    {
        AddressSet<2> set;
        CHECK(set.insert(0x10) && !set.insert(0x10) && set.insert(0x20) && !set.insert(0x30) && set.full());
        CHECK(set.contains(0x20) && !set.contains(0x30));
    }

    // 8. A has-tool answer is only 0 or 1 from a call that finished.
    CHECK(decode_owned(true, 0) == Owned::No);
    CHECK(decode_owned(true, 1) == Owned::Yes);
    CHECK(decode_owned(true, 2) == Owned::Unknown);
    CHECK(decode_owned(true, 0xFFFFFFFFFFFFFFFFull) == Owned::Unknown);
    CHECK(decode_owned(true, 0x100000000ull) == Owned::Unknown);
    CHECK(decode_owned(true, 0xBAD0BAD0BAD0BAD0ull) == Owned::Unknown);  // script_call::kNoResult: nothing returned
    CHECK(decode_owned(false, 0) == Owned::Unknown);
    CHECK(decode_owned(false, 1) == Owned::Unknown);

    // 9. The add is tried only on a definite "no".
    CHECK(decide_give(Owned::No) == GiveStep::Add);
    CHECK(decide_give(Owned::Yes) == GiveStep::AlreadyOwned);
    CHECK(decide_give(Owned::Unknown) == GiveStep::Stop);

    // 10. The post-add polling: yes ends it at once, no only after the last poll, unknown gives up.
    CHECK(poll_step(1, Owned::Yes) == PollStep::Added && poll_step(5, Owned::Yes) == PollStep::Added);
    CHECK(poll_step(1, Owned::No) == PollStep::Continue && poll_step(4, Owned::No) == PollStep::Continue);
    CHECK(poll_step(kPollCount, Owned::No) == PollStep::NotAdded);
    CHECK(poll_step(2, Owned::Unknown) == PollStep::Continue && poll_step(kPollCount, Owned::Unknown) == PollStep::GiveUp);

    // 12. The tool table: three tools in menu order, distinct hashes; the slim jim is awarded directly and
    // needs no unlock; only the key cloner needs its unlock registered.
    static_assert(kToolCount == 3);
    static_assert(info(Tool::SlimJim).item == 0xB1A3C751u && info(Tool::SlimJim).unlock == 0u &&
                  info(Tool::SlimJim).request == 0xAFDBDC44u && info(Tool::SlimJim).route == Route::Award &&
                  !info(Tool::SlimJim).needs_entry);
    static_assert(info(Tool::KeyCloner).item == 0x80718941u && info(Tool::KeyCloner).unlock == 0x80718941u &&
                  info(Tool::KeyCloner).request == 0xD066F6C4u && info(Tool::KeyCloner).route == Route::Restore &&
                  info(Tool::KeyCloner).needs_entry);
    static_assert(info(Tool::SnapGun).item == 0xEE916660u && info(Tool::SnapGun).unlock == 0xEE916660u &&
                  info(Tool::SnapGun).request == 0x9237B0AAu && info(Tool::SnapGun).route == Route::Restore &&
                  !info(Tool::SnapGun).needs_entry);
    static_assert(kAwardFunction == 0x79DEE8u && kRestoreFunction == 0x5CA918u);
    CHECK(info(Tool::SnapGun).item != info(Tool::KeyCloner).item && info(Tool::KeyCloner).item != info(Tool::SlimJim).item);

    // 11. The request manager of S: a T11073 whose owner is S.
    {
        auto m = player_component();
        m.map(kRequests, 0x40);
        m.put<std::uint64_t>(kRequests, 0xCD00000000000000ull | 0x600000);
        m.map(0x600000, 0x40);
        m.put<std::uint64_t>(0x600000 + kTypeRecordHash, kRequestManagerTypeHash);
        m.put<std::uintptr_t>(kRequests + kFieldBase, kEntity);
        std::uintptr_t manager = 0;
        CHECK(request_manager_of(m, kEntity, manager) && manager == kRequests);
        m.put<std::uintptr_t>(kRequests + kFieldBase, kEntity + 8);  // owned by another entity
        CHECK(!request_manager_of(m, kEntity, manager) && manager == 0);
        m.put<std::uintptr_t>(kRequests + kFieldBase, kEntity);
        m.put<std::uint64_t>(0x600000 + kTypeRecordHash, 0x1234);  // another type
        CHECK(!request_manager_of(m, kEntity, manager));
        m.put<std::uint64_t>(0x600000 + kTypeRecordHash, kRequestManagerTypeHash);
        m.put<std::uintptr_t>(kEntity + kEntityRequests, 0);  // no manager
        CHECK(!request_manager_of(m, kEntity, manager));
        m.put<std::uintptr_t>(kEntity + kEntityRequests, 0x7000000);  // unreadable
        CHECK(!request_manager_of(m, kEntity, manager));
    }

    // 12. What the page shows: the game's answer and the trainer's own give state.
    CHECK(display(Owned::Unknown, Give::Idle) == Display::Unavailable);
    CHECK(display(Owned::No, Give::Idle) == Display::NotOwned);
    CHECK(display(Owned::Yes, Give::Idle) == Display::Owned);
    CHECK(display(Owned::Yes, Give::Added) == Display::Added);
    CHECK(display(Owned::No, Give::Added) == Display::NotOwned);      // gone again: no stale "Added"
    CHECK(display(Owned::No, Give::Failed) == Display::Failed);
    CHECK(display(Owned::Yes, Give::Failed) == Display::Owned);       // it arrived after all
    CHECK(display(Owned::No, Give::Running) == Display::Checking && display(Owned::Unknown, Give::Running) == Display::Checking);
    CHECK(can_give(Display::NotOwned) && can_give(Display::Failed));
    CHECK(!can_give(Display::Unavailable) && !can_give(Display::Owned) && !can_give(Display::Checking) &&
          !can_give(Display::Added));

    // 13. The status check runs only while the page keeps asking, and not more often than every 2 s.
    CHECK(!status_poll_due(10000, 0, 0));                        // never asked
    CHECK(status_poll_due(10000, 9900, 0));                      // asked now, never polled
    CHECK(!status_poll_due(10000, 9900, 9000));                  // polled 1 s ago
    CHECK(status_poll_due(10000, 9900, 8000));                   // polled 2 s ago
    CHECK(!status_poll_due(10000, 6900, 0));                     // the page was last drawn 3.1 s ago
    CHECK(status_poll_due(10000, 7001, 7000));                   // still asked, last poll 3 s ago

    std::puts("tool_unlocks: all checks passed");
    return 0;
}
