#include "scooter_delivery.hpp"

#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

using namespace scooter_delivery;
using script_patch::Cleanup;
using script_patch::Refusal;
using script_patch::SiteState;
using script_patch::Tracked;
using Look = Patches::Look;
using Plan = Patches::Plan;

namespace {

constexpr std::uintptr_t kProgram = 0x20000000, kCode = 0x30000000;

Look original_look() {
    Look look;
    look.header_read = look.windows_read = true;
    look.program_hash = kProgramHash;
    look.code_size = kCodeSize;
    look.code_base = kCode;
    for (std::size_t i = 0; i < kSiteCount; ++i) look.windows[i] = kSites[i].window;
    return look;
}

void set_site(Look& look, std::size_t i, bool patched) {
    const auto& site = kSites[i];
    for (std::size_t n = 0; n < site.patch_size; ++n)
        look.windows[i][Patches::patch_index(site) + n] = patched ? site.patched[n] : site.original[n];
}

Look patched_look() {
    auto look = original_look();
    for (std::size_t i = 0; i < kSiteCount; ++i) set_site(look, i, true);
    return look;
}

bool writes_all(const Plan& plan) {
    for (const bool w : plan.write)
        if (!w) return false;
    return plan.refusal == Refusal::None;
}

// A ready search task, its list and its array, each in its own piece of fake memory.
struct FakeTask {
    static constexpr std::uintptr_t kTask = 0x10000000, kRecord = 0x11000000, kList = 0x12000000, kArray = 0x13000000;
    std::vector<std::uint8_t> task = std::vector<std::uint8_t>(232), record = std::vector<std::uint8_t>(0x20),
        list = std::vector<std::uint8_t>(0x20), array;

    FakeTask(std::int32_t count, std::int32_t capacity) : array(kArrayData + 48 * static_cast<std::size_t>(capacity)) {
        put(task, 0, std::uint64_t{0x5A00000000000000ull | kRecord});  // GC flags in the high byte
        put(record, 0x10, kSearchTypeHash);
        put(task, 24, 100.0f); put(task, 28, 200.0f); put(task, 32, 3.0f);
        put(task, 128, std::uint64_t{kList});
        put(list, 8, std::uint64_t{kArray});
        put(list, 16, count);
        put(array, 8, capacity);
        put(array, 16, std::int32_t{48});
        for (std::int32_t i = 0; i < capacity; ++i) {
            const auto at = 0x28 + 48 * static_cast<std::size_t>(i);
            put(array, at, 110.0f + i); put(array, at + 4, 200.0f); put(array, at + 8, 4.0f);
            put(array, at + 16, 1.5f);
            put(array, at + 32, 0.9f - 0.01f * i);
            put(array, at + 36, i % 4);
        }
    }
    template <typename T>
    static void put(std::vector<std::uint8_t>& to, std::size_t at, T value) { std::memcpy(to.data() + at, &value, sizeof(value)); }

    bool read(std::uintptr_t address, void* out, std::size_t size) const {
        const std::pair<std::uintptr_t, const std::vector<std::uint8_t>*> blocks[] = {
            {kTask, &task}, {kRecord, &record}, {kList, &list}, {kArray, &array}};
        for (const auto& [base, bytes] : blocks)
            if (address >= base && address - base <= bytes->size() && size <= bytes->size() - (address - base)) {
                std::memcpy(out, bytes->data() + (address - base), size);
                return true;
            }
        return false;
    }
    const char* ranking(Ranking& out) const {
        return read_ranking([this](std::uintptr_t a, void* o, std::size_t n) { return read(a, o, n); }, kTask, out);
    }
};

bool refuses(const Look& look, Refusal refusal) {
    for (const bool want : {false, true}) {
        const auto p = Patches::plan_round(look, want, true);
        if (p.refusal != refusal || p.writes() || Patches::confirmed(look, want)) return false;
    }
    return true;
}

}  // namespace

int main() {
    // 1. Offsets and patches (VM field +N is at object + 8 + N).
    static_assert(kRequestFlags == 0x68 && kSpot == 0x78 && kSpotType == 0x88 && kHeading == 0xEC && kAttempt == 0xF8 &&
                  kSearchCenter == 0x138);
    static_assert(Patches::patch_index(kSites[0]) == 17 && Patches::patch_index(kSites[1]) == 20 && Patches::patch_index(kSites[2]) == 15 &&
                  Patches::patch_index(kSites[3]) == 17 && Patches::patch_index(kSites[4]) == 22 && Patches::patch_index(kSites[5]) == 21 &&
                  Patches::patch_index(kSites[6]) == 8);
    for (const auto& site : kSites) CHECK(Patches::classify_site(site, site.window) == SiteState::Original);
    // Script operands are encoded by position: both weights become the same 1.0f.
    CHECK(kSites[0].patched == kSites[2].patched);
    // The camera pan site changes the branch operand and the code from 0x39602 on. What lies between,
    // the start of the pan that is kept for a player in the ordered car, stays the game's.
    {
        const auto& pan = kSites[5];
        constexpr std::size_t check = 0x39602 - 0x395CE;
        CHECK(pan.original[0] != pan.patched[0]);
        for (std::size_t n = 1; n < check; ++n) CHECK(pan.original[n] == pan.patched[n]);
        // The check ends with the original "push 7; ret" of the branch that skips the pan (0x395CF).
        for (std::size_t n = 0; n < 4; ++n) CHECK(pan.patched[pan.patch_size - 4 + n] == pan.original[1 + n]);
    }

    // 2. All original: switching on writes all, switching off writes nothing.
    {
        const auto look = original_look();
        const auto on = Patches::plan_round(look, true, true);
        CHECK(writes_all(on));
        CHECK(!Patches::plan_round(look, false, true).writes() && Patches::confirmed(look, false) && !Patches::confirmed(look, true));
    }

    // 3. All patched: the reverse.
    {
        const auto look = patched_look();
        const auto off = Patches::plan_round(look, false, true);
        CHECK(writes_all(off));
        CHECK(!Patches::plan_round(look, true, true).writes() && Patches::confirmed(look, true) && !Patches::confirmed(look, false));
    }

    // 4. Mixed: only the sites that are not in the wanted state are written.
    for (std::size_t done = 0; done < kSiteCount; ++done) {
        auto look = original_look();
        set_site(look, done, true);
        const auto on = Patches::plan_round(look, true, true);
        const auto off = Patches::plan_round(look, false, true);
        CHECK(on.refusal == Refusal::None && off.refusal == Refusal::None);
        for (std::size_t i = 0; i < kSiteCount; ++i) CHECK(on.write[i] == (i != done) && off.write[i] == (i == done));
    }

    // 5. Any foreign byte, in the patch or around it, refuses the whole round.
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        const auto at = Patches::patch_index(kSites[i]);
        for (std::size_t n = 0; n < kSites[i].window_size; ++n) {
            auto look = original_look();
            look.windows[i][n] ^= 0x01;
            CHECK(refuses(look, Refusal::ForeignCode));
        }
        // Half of each: neither the original nor the patched bytes.
        auto look = original_look();
        look.windows[i][at] = kSites[i].patched[0];
        CHECK(refuses(look, Refusal::ForeignCode));
    }

    // 6. Another program, another size, or unreadable memory refuses.
    {
        auto look = original_look(); look.program_hash ^= 1;
        CHECK(refuses(look, Refusal::WrongProgram));
        look = original_look(); look.code_size += 1;
        CHECK(refuses(look, Refusal::WrongSize));
        look = original_look(); look.windows_read = false;
        CHECK(refuses(look, Refusal::Unreadable));
        look = original_look(); look.header_read = false;
        CHECK(refuses(look, Refusal::Unreadable));
    }

    // 7. Code writes switched off: nothing is written, but a state already reached still counts.
    {
        const auto p = Patches::plan_round(original_look(), true, false);
        CHECK(p.refusal == Refusal::CodeWritesOff && !p.writes());
        CHECK(Patches::plan_round(patched_look(), true, false).refusal == Refusal::None);
    }

    // 8. Writes and rollback.
    {
        struct Call { std::size_t site; bool patched; };
        const auto run = [](const Plan& plan, bool want, std::size_t fails, std::array<Call, 2 * kSiteCount>& calls, std::size_t& n) {
            n = 0;
            return Patches::run_writes(plan, want, [&](std::size_t i, bool patched) {
                calls[n++] = {i, patched};
                return i != fails || patched != want;
            }, [] { return false; });
        };
        std::array<Call, 2 * kSiteCount> calls{};
        std::size_t n = 0;
        const auto on = Patches::plan_round(original_look(), true, true);
        auto out = run(on, true, kSiteCount, calls, n);
        CHECK(!out.failed && n == kSiteCount);
        for (std::size_t i = 0; i < n; ++i) CHECK(calls[i].site == i && calls[i].patched);
        // A later write fails: the ones before it are put back, the ones after it never written.
        for (std::size_t fails = 1; fails < kSiteCount; ++fails) {
            out = run(on, true, fails, calls, n);
            CHECK(out.failed && n == 2 * fails + 1);
            for (std::size_t i = 0; i < kSiteCount; ++i) CHECK(out.rolled_back[i] == (i < fails));
            for (std::size_t i = 0; i < fails; ++i) CHECK(calls[fails + 1 + i].site == i && !calls[fails + 1 + i].patched);
        }
        // The first write fails: nothing else is touched.
        out = run(on, true, 0, calls, n);
        CHECK(out.failed && !out.rolled_back[0] && !out.rolled_back[1] && n == 1);
        // A restore that fails once still restores the other sites.
        const auto off = Patches::plan_round(patched_look(), false, true);
        out = run(off, false, 0, calls, n);
        CHECK(out.failed && n == kSiteCount && calls[n - 1].site == n - 1 && !calls[n - 1].patched && !out.rolled_back[0]);
        // A page protection left unrestored by the first write stops the rest, the rollback included.
        for (const bool want : {true, false}) {
            const auto plan = want ? on : off;
            n = 0;
            out = Patches::run_writes(plan, want, [&](std::size_t i, bool patched) {
                calls[n++] = {i, patched};
                return true;
            }, [&] { return n > 0; });
            CHECK(out.failed && n == 1 && !out.rolled_back[0]);
        }
        // A refused plan writes nothing.
        out = run(Patches::plan_round(original_look(), true, false), true, kSiteCount, calls, n);
        CHECK(!out.failed && n == 0);
    }

    // 9. Off: what is left to clean up in the program we patched.
    {
        const Tracked tracked{kProgram, kCode};
        CHECK(Patches::cleanup_step(Tracked{}, patched_look(), true) == Cleanup::Done);
        CHECK(Patches::cleanup_step(tracked, patched_look(), true) == Cleanup::Write);
        CHECK(Patches::cleanup_step(tracked, original_look(), true) == Cleanup::Done);
        auto mixed = original_look(); set_site(mixed, 1, true);
        CHECK(Patches::cleanup_step(tracked, mixed, true) == Cleanup::Write);
        auto foreign = patched_look(); foreign.windows[0][0] ^= 1;
        CHECK(Patches::cleanup_step(tracked, foreign, true) == Cleanup::Wait);
        // Unreadable: worth waiting for only while the story still runs that program.
        CHECK(Patches::cleanup_step(tracked, Look{}, true) == Cleanup::Wait);
        CHECK(Patches::cleanup_step(tracked, Look{}, false) == Cleanup::Done);
    }

    // 10. Program changed: the old patch is gone with it, and the new code needs patching.
    {
        const Tracked tracked{kProgram, kCode};
        auto moved = original_look(); moved.code_base = kCode + 0x1000;
        CHECK(!Patches::same_code(tracked, kProgram, moved) && !Patches::same_code(tracked, kProgram + 8, original_look()));
        CHECK(Patches::same_code(tracked, kProgram, patched_look()));
        CHECK(Patches::cleanup_step(tracked, moved, true) == Cleanup::Done);
        CHECK(Patches::plan_round(moved, true, true).writes());
        auto other = original_look(); other.program_hash = 0x12345678u; other.windows_read = false;
        CHECK(Patches::cleanup_step(tracked, other, true) == Cleanup::Done);
    }

    // 11. The delivery log: one line per new spot, only for values that make sense.
    {
        Delivery d;
        CHECK(!loggable(d));
        d.type = 2;
        CHECK(!loggable(d));  // all zeros: never searched
        d.spot = {10.0f, -20.0f, 3.0f};
        CHECK(loggable(d));
        for (const std::int32_t type : {-1, 4}) {
            auto bad = d; bad.type = type;
            CHECK(!loggable(bad));
        }
        auto bad = d; bad.center[1] = std::numeric_limits<float>::quiet_NaN();
        CHECK(!loggable(bad));
        bad = d; bad.heading = std::numeric_limits<float>::infinity();
        CHECK(!loggable(bad));
        CHECK(new_spot(Delivery{}, d) && !new_spot(d, d));
        auto next = d; next.center = {1.0f, 2.0f, 3.0f};
        CHECK(!new_spot(d, next));
        next = d; next.spot[0] += 1.0f;
        CHECK(new_spot(d, next));
        next = d; next.type = 1;
        CHECK(new_spot(d, next));
    }

    // 12. The ranked candidates of a ready search.
    {
        static_assert(kSearchTask == 0x218 && kTaskCenter == 24 && kTaskRanked == 128 && kTaskReady == 220);
        Ranking r;
        CHECK(FakeTask(3, 4).ranking(r) == nullptr);
        CHECK(r.count == 3 && r.shown() == 3 && r.center[0] == 100.0f && r.center[2] == 3.0f);
        CHECK(r.best[1].position[0] == 111.0f && r.best[1].heading == 1.5f && r.best[1].score == 0.9f - 0.01f &&
              r.best[1].type == 1);
        // More than the log shows, and none.
        CHECK(FakeTask(40, 64).ranking(r) == nullptr && r.count == 40 && r.shown() == kMaxLogged);
        CHECK(FakeTask(0, 0).ranking(r) == nullptr && r.count == 0 && r.shown() == 0);
        // Counts and arrays that cannot be right.
        CHECK(FakeTask(-1, 4).ranking(r) != nullptr && FakeTask(41, 64).ranking(r) != nullptr);
        CHECK(FakeTask(5, 4).ranking(r) != nullptr);
        const auto broken = [&r](auto&& change) { FakeTask f(3, 4); change(f); return f.ranking(r) != nullptr; };
        CHECK(broken([](FakeTask& f) { FakeTask::put(f.array, 16, std::int32_t{32}); }));
        CHECK(broken([](FakeTask& f) { FakeTask::put(f.record, 16, kSearchTypeHash ^ 1); }));
        CHECK(broken([](FakeTask& f) { FakeTask::put(f.task, 128, std::uint64_t{0}); }));
        CHECK(broken([](FakeTask& f) { FakeTask::put(f.list, 8, std::uint64_t{0}); }));
        CHECK(broken([](FakeTask& f) { FakeTask::put(f.task, 24, std::numeric_limits<float>::infinity()); }));
        for (const std::int32_t type : {-1, 4})
            CHECK(broken([type](FakeTask& f) { FakeTask::put(f.array, 0x28 + 48 + 36, type); }));
        for (const std::size_t field : {0, 4, 8, 32})
            CHECK(broken([field](FakeTask& f) {
                FakeTask::put(f.array, 0x28 + 48 + field, std::numeric_limits<float>::quiet_NaN());
            }));
        // A bad value past the count does not matter.
        CHECK(!broken([](FakeTask& f) { FakeTask::put(f.array, 0x28 + 3 * 48 + 36, std::int32_t{99}); }));
    }

    // 13. Following the searches, one look per tick.
    {
        const auto is = [](const SearchEvents& e, bool rejected, bool started, bool ranked) {
            return e.rejected == rejected && e.started == started && e.ranked == ranked;
        };
        SearchWatch w;
        CHECK(is(watch_search(w, 0, false, false), false, false, false));
        CHECK(is(watch_search(w, 0, true, false), false, true, false));
        CHECK(is(watch_search(w, 0, true, false), false, false, false));
        CHECK(is(watch_search(w, 0, true, true), false, false, true));
        CHECK(is(watch_search(w, 0, true, true), false, false, false));  // listed once
        // Every candidate blocked: the counter rises while the old search is still there.
        CHECK(is(watch_search(w, 1, true, true), true, false, false));
        const auto next = watch_search(w, 1, true, false);
        CHECK(is(next, false, true, false) && !next.repeated);
        // Nothing found: the task is replaced, or gone for a tick.
        CHECK(is(watch_search(w, 2, true, false), true, true, false));
        CHECK(is(watch_search(w, 3, false, false), true, false, false));
        CHECK(is(watch_search(w, 3, true, false), false, true, false));
        CHECK(is(watch_search(w, 3, true, true), false, false, true));
        // Rejected by the walking route: a new search with the same number.
        const auto again = watch_search(w, 3, true, false);
        CHECK(is(again, false, true, false) && again.repeated);
        // A new order resets the counter.
        CHECK(is(watch_search(w, 0, false, false), false, false, false));
        const auto fresh = watch_search(w, 0, true, false);
        CHECK(is(fresh, false, true, false) && !fresh.repeated);
        // Ranked and blocked between two looks: the list belongs to the attempt before.
        const auto e = watch_search(w, 1, true, true);
        CHECK(is(e, true, false, true) && e.ranked_attempt == 0);
        // Switched on in the middle of a delivery: nothing was rejected.
        SearchWatch late;
        CHECK(is(watch_search(late, 4, true, true), false, false, true));
    }

    // 14. Orders: one start and one end each, and the spot is still known after the service's reset.
    {
        static_assert(kStoredSpot == 0xA8 && kStoredHeading == 0xF0 && kStoredType == 0xF4 && kDeliveredAt == 0xB8);
        OrderWatch w;
        Delivery idle;
        idle.stored_spot = {1.0f, 2.0f, 3.0f};
        idle.stored_type = 1;
        auto e = watch_order(w, idle);
        CHECK(!e.started && !e.ended);
        auto busy = idle;
        busy.flags = kOrderFlag;
        e = watch_order(w, busy);
        CHECK(e.started && !e.ended && w.stored_before == idle.stored_spot);
        busy.center = {10.0f, 20.0f, 3.0f};
        busy.flags |= kCourierFailedFlag;
        busy.attempt = 2;
        e = watch_order(w, busy);
        CHECK(!e.started && !e.ended);
        // The reset clears spot, center and flags, and stores the spot.
        Delivery after;
        after.stored_spot = {12.0f, 21.0f, 3.0f};
        after.stored_type = 0;
        after.stored_heading = 1.25f;
        CHECK(!delivered(after));
        after.delivered_at = {11.0f, 20.0f, 3.0f};
        CHECK(delivered(after));
        e = watch_order(w, after);
        CHECK(!e.started && e.ended);
        const auto stored = stored_delivery(w, after);
        CHECK(loggable(stored) && stored.type == 0 && stored.spot == after.stored_spot && stored.heading == 1.25f &&
              stored.center == busy.center && stored.attempt == 2 && (stored.flags & kCourierFailedFlag) != 0);
        CHECK(new_spot(Delivery{}, stored) && !new_spot(stored, stored));
        e = watch_order(w, after);
        CHECK(!e.started && !e.ended);
        // No spot: the reset stores the cleared fields. A new order forgets the last one's flags.
        CHECK(watch_order(w, [] { Delivery d; d.flags = kOrderFlag; return d; }()).started);
        CHECK(w.attempt == 0 && w.flags == kOrderFlag && w.center == (std::array<float, 3>{}));
        CHECK(watch_order(w, Delivery{}).ended && !loggable(stored_delivery(w, Delivery{})));
    }

    // 15. Which path chose the spot.
    {
        const auto is = [](const Delivery& d, const OrderWatch& w, const char* text) {
            return std::strcmp(chosen_by(d, w), text) == 0;
        };
        OrderWatch w;
        w.stored_before = {5.0f, 6.0f, 7.0f};
        Delivery d;
        d.type = 2; d.heading = kPresetHeading; d.spot = {1.0f, 2.0f, 3.0f};
        CHECK(is(d, w, "the search"));
        d.flags = kNoSearchFlag;
        CHECK(is(d, w, "a preset place"));
        d.type = 1; d.heading = 0.5f;
        CHECK(is(d, w, "the car's own position"));
        d.spot = w.stored_before;
        CHECK(is(d, w, "the car's stored spot"));
        // The kept spot is blocked, and the game searches with the flag still set.
        note_search(w, d, SearchEvents{});
        CHECK(is(d, w, "the car's stored spot"));
        SearchEvents search;
        search.started = true;
        note_search(w, d, search);
        CHECK(is(d, w, "the search"));
        // The next order starts clean, and a search before the flag does not count.
        d.flags = kOrderFlag;
        CHECK(watch_order(w, d).started);
        note_search(w, d, search);
        d.flags |= kNoSearchFlag;
        d.spot = {1.0f, 2.0f, 3.0f};
        CHECK(is(d, w, "the car's own position"));
    }

    std::puts("scooter_delivery: all checks passed");
    return 0;
}
