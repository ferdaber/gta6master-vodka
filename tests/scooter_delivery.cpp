#include "scooter_delivery.hpp"

#include <cstdio>
#include <limits>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

using namespace scooter_delivery;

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
        look.windows[i][patch_index(site) + n] = patched ? site.patched[n] : site.original[n];
}

Look patched_look() {
    auto look = original_look();
    set_site(look, 0, true);
    set_site(look, 1, true);
    return look;
}

bool refuses(const Look& look, Refusal refusal) {
    for (const bool want : {false, true}) {
        const auto p = plan_round(look, want, true);
        if (p.refusal != refusal || p.writes() || confirmed(look, want)) return false;
    }
    return true;
}

}  // namespace

int main() {
    // 1. Offsets and patches (VM field +N is at object + 8 + N).
    static_assert(kRequestFlags == 0x68 && kSpot == 0x78 && kSpotType == 0x88 && kHeading == 0xEC && kAttempt == 0xF8 &&
                  kSearchCenter == 0x138);
    static_assert(patch_index(kSites[0]) == 17 && patch_index(kSites[1]) == 20);
    static_assert(classify_site(kSites[0], kSites[0].window) == SiteState::Original);

    // 2. All original: switching on writes both, switching off writes nothing.
    {
        const auto look = original_look();
        const auto on = plan_round(look, true, true);
        CHECK(on.refusal == Refusal::None && on.write[0] && on.write[1]);
        CHECK(!plan_round(look, false, true).writes() && confirmed(look, false) && !confirmed(look, true));
    }

    // 3. All patched: the reverse.
    {
        const auto look = patched_look();
        const auto off = plan_round(look, false, true);
        CHECK(off.refusal == Refusal::None && off.write[0] && off.write[1]);
        CHECK(!plan_round(look, true, true).writes() && confirmed(look, true) && !confirmed(look, false));
    }

    // 4. Mixed: only the site that is not in the wanted state is written.
    for (std::size_t done = 0; done < kSiteCount; ++done) {
        auto look = original_look();
        set_site(look, done, true);
        const auto on = plan_round(look, true, true);
        CHECK(on.refusal == Refusal::None && !on.write[done] && on.write[1 - done]);
        const auto off = plan_round(look, false, true);
        CHECK(off.refusal == Refusal::None && off.write[done] && !off.write[1 - done]);
    }

    // 5. Any foreign byte, in the patch or around it, refuses the whole round.
    for (std::size_t i = 0; i < kSiteCount; ++i) {
        const auto at = patch_index(kSites[i]);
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
        const auto p = plan_round(original_look(), true, false);
        CHECK(p.refusal == Refusal::CodeWritesOff && !p.writes());
        CHECK(plan_round(patched_look(), true, false).refusal == Refusal::None);
    }

    // 8. Writes and rollback.
    {
        struct Call { std::size_t site; bool patched; };
        const auto run = [](const Plan& plan, bool want, std::size_t fails, std::array<Call, 4>& calls, std::size_t& n) {
            n = 0;
            return run_writes(plan, want, [&](std::size_t i, bool patched) {
                calls[n++] = {i, patched};
                return i != fails || patched != want;
            }, [] { return false; });
        };
        std::array<Call, 4> calls{};
        std::size_t n = 0;
        const auto on = plan_round(original_look(), true, true);
        auto out = run(on, true, kSiteCount, calls, n);
        CHECK(!out.failed && n == 2 && calls[0].patched && calls[1].patched);
        // The second write fails: the first is put back.
        out = run(on, true, 1, calls, n);
        CHECK(out.failed && out.rolled_back[0] && n == 3 && calls[2].site == 0 && !calls[2].patched);
        // The first write fails: nothing else is touched.
        out = run(on, true, 0, calls, n);
        CHECK(out.failed && !out.rolled_back[0] && !out.rolled_back[1] && n == 1);
        // A restore that fails once still restores the other site.
        const auto off = plan_round(patched_look(), false, true);
        out = run(off, false, 0, calls, n);
        CHECK(out.failed && n == 2 && calls[1].site == 1 && !calls[1].patched && !out.rolled_back[0]);
        // A page protection left unrestored by the first write stops the rest, the rollback included.
        for (const bool want : {true, false}) {
            const auto plan = want ? on : off;
            n = 0;
            out = run_writes(plan, want, [&](std::size_t i, bool patched) {
                calls[n++] = {i, patched};
                return true;
            }, [&] { return n > 0; });
            CHECK(out.failed && n == 1 && !out.rolled_back[0]);
        }
        // A refused plan writes nothing.
        out = run(plan_round(original_look(), true, false), true, kSiteCount, calls, n);
        CHECK(!out.failed && n == 0);
    }

    // 9. Off: what is left to clean up in the program we patched.
    {
        const Tracked tracked{kProgram, kCode};
        CHECK(cleanup_step(Tracked{}, patched_look(), true) == Cleanup::Done);
        CHECK(cleanup_step(tracked, patched_look(), true) == Cleanup::Write);
        CHECK(cleanup_step(tracked, original_look(), true) == Cleanup::Done);
        auto mixed = original_look(); set_site(mixed, 1, true);
        CHECK(cleanup_step(tracked, mixed, true) == Cleanup::Write);
        auto foreign = patched_look(); foreign.windows[0][0] ^= 1;
        CHECK(cleanup_step(tracked, foreign, true) == Cleanup::Wait);
        // Unreadable: worth waiting for only while the story still runs that program.
        CHECK(cleanup_step(tracked, Look{}, true) == Cleanup::Wait);
        CHECK(cleanup_step(tracked, Look{}, false) == Cleanup::Done);
    }

    // 10. Program changed: the old patch is gone with it, and the new code needs patching.
    {
        const Tracked tracked{kProgram, kCode};
        auto moved = original_look(); moved.code_base = kCode + 0x1000;
        CHECK(!same_code(tracked, kProgram, moved) && !same_code(tracked, kProgram + 8, original_look()));
        CHECK(same_code(tracked, kProgram, patched_look()));
        CHECK(cleanup_step(tracked, moved, true) == Cleanup::Done);
        CHECK(plan_round(moved, true, true).writes());
        auto other = original_look(); other.program_hash = 0x12345678u; other.windows_read = false;
        CHECK(cleanup_step(tracked, other, true) == Cleanup::Done);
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

    std::puts("scooter_delivery: all checks passed");
    return 0;
}
