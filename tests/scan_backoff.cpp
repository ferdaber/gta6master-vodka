#include "scan_backoff.hpp"

#include <cstdio>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    using namespace scan_backoff;
    State s;
    CHECK(due(s, 0));
    CHECK(due(s, 1234));

    // interval_ms by miss count: 5, 5, 10, 20, 30, 30 s.
    const std::uint64_t by_misses[]{5000, 5000, 10000, 20000, 30000, 30000};
    for (std::uint32_t i = 0; i < 6; ++i) CHECK(interval_ms(i) == by_misses[i]);

    // A caller that scans whenever due waits 5, 10, 20, 30, 30 s after the 1st..5th miss.
    const std::uint64_t waits[]{5000, 10000, 20000, 30000, 30000};
    std::uint64_t now = 100000;
    CHECK(due(s, now));
    missed(s, now);
    for (const auto wait : waits) {
        CHECK(!due(s, now + wait - 1)); // not due one ms early
        CHECK(due(s, now + wait));
        now += wait;
        missed(s, now);
    }

    CHECK(interval_ms(0) == 5000);
    CHECK(interval_ms(1) == 5000);
    CHECK(interval_ms(2) == 10000);
    CHECK(interval_ms(3) == 20000);
    CHECK(interval_ms(4) == 30000);
    CHECK(interval_ms(1000) == 30000);

    // Reset makes it due at once, even right after a miss.
    State r;
    missed(r, 5000);
    missed(r, 10000);
    CHECK(!due(r, 10001));
    reset(r);
    CHECK(r.last_ms == 0 && r.misses == 0);
    CHECK(due(r, 10001));

    // A miss at time 0 is still distinguishable from never scanned.
    State z;
    missed(z, 0);
    CHECK(z.last_ms == 1);
    CHECK(!due(z, 2));

    // Saturation.
    State m;
    m.misses = UINT32_MAX;
    missed(m, 50);
    CHECK(m.misses == UINT32_MAX);
    CHECK(interval_ms(m.misses) == 30000);
    CHECK(!due(m, 50 + 29999));
    CHECK(due(m, 50 + 30000));

    if (failures) return 1;
    std::puts("scan_backoff: ok");
    return 0;
}
