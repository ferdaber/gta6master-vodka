#include "scooter_bros.hpp"

#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace scooter_bros;

    // 1. Offsets: VM field +N is at object + 8 + N (re-kit/reports/scooter-bros-premium-credits.md).
    static_assert(kServiceSave == 0x28 && kServicePremium == 0x108 && kServiceLastUse == 0x10C && kServiceUsed == 0x110);
    static_assert(kSavePremium == 0x08 && kSaveUsed == 0x10);

    Snapshot full;
    full.premium = 1'700'000'000;
    full.has_save = true;
    full.save_premium = full.premium;

    // 2. Premium on and nothing used: leave it alone.
    CHECK(decide(full) == Action::Nothing);
    {
        auto s = full; s.has_save = false; s.save_premium = 0;
        CHECK(decide(s) == Action::Nothing);
    }

    // 3. Not bought yet: buy it, whatever the credit count says.
    {
        Snapshot s;
        CHECK(decide(s) == Action::BuyPremium);
        s.has_save = true;
        CHECK(decide(s) == Action::BuyPremium);
        s.used = 2; s.save_used = 2;
        CHECK(decide(s) == Action::BuyPremium);
        s.has_save = false;
        CHECK(decide(s) == Action::BuyPremium);
    }

    // 4. Any credit used, in the object or its save copy, is refilled; that includes a heat or impound
    // request (used = the day's maximum, 3 or 5).
    for (int used = 1; used <= 5; ++used) {
        auto s = full; s.used = used; s.save_used = used;
        CHECK(decide(s) == Action::Refill);
        s.save_used = 0;
        CHECK(decide(s) == Action::Refill);
        s.used = 0; s.save_used = used;
        CHECK(decide(s) == Action::Refill);
    }
    {
        auto s = full; s.has_save = false; s.used = 3;
        CHECK(decide(s) == Action::Refill);
    }

    // 5. Values that cannot be the service are never written to.
    {
        auto s = full; s.used = -1;
        CHECK(decide(s) == Action::Implausible);
        s = full; s.used = kMaxUsed + 1;
        CHECK(decide(s) == Action::Implausible);
        s = full; s.used = kMaxUsed;
        CHECK(decide(s) == Action::Refill);
        // The save copy must carry the same Premium stamp (the game's setter writes both).
        s = full; s.save_premium = full.premium + 1;
        CHECK(decide(s) == Action::Implausible);
        s = full; s.save_premium = 0;
        CHECK(decide(s) == Action::Implausible);
        s = full; s.save_used = -3;
        CHECK(decide(s) == Action::Implausible);
        s = full; s.save_used = kMaxUsed + 1;
        CHECK(decide(s) == Action::Implausible);
        // Not bought, but a save copy that claims it is: not ours to touch.
        Snapshot t; t.has_save = true; t.save_premium = 5;
        CHECK(decide(t) == Action::Implausible);
    }

    std::puts("scooter_bros: all checks passed");
    return 0;
}
