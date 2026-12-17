#include "ride_skip.hpp"

#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace ride_skip;

    Snapshot ready;
    ready.kind = 1;
    ready.state = kStateRiding;
    ready.has_ride = true;
    ready.ride_points_back = true;
    ready.prompt = 42;

    // 1. The gate: only a ride in progress with the prompt on and nothing blocking it is Ready.
    CHECK(evaluate(ready, false) == Gate::Ready);
    CHECK(evaluate(ready, true) == Gate::PromptOff);
    {
        auto s = ready; s.blocked = 1;
        CHECK(evaluate(s, false) == Gate::Blocked);
        s = ready; s.prompt = 0;
        CHECK(evaluate(s, false) == Gate::NoPrompt);
        s = ready; s.controller_flags = 0x81;
        CHECK(evaluate(s, false) == Gate::Skipping);
        s = ready; s.controller_flags = 0x80;
        CHECK(evaluate(s, false) == Gate::Ready);
        s = ready; s.has_ride = false;
        CHECK(evaluate(s, false) == Gate::NotRiding);
        s = ready; s.ride_points_back = false;
        CHECK(evaluate(s, false) == Gate::NotRiding);
        s = ready; s.kind = 4;
        CHECK(evaluate(s, false) == Gate::NotRiding);
        for (int state = 0; state <= 0xFF; ++state) {
            s = ready; s.state = static_cast<std::uint8_t>(state);
            CHECK((evaluate(s, false) == Gate::Ready) == (state == kStateRiding));
        }
        for (int kind = 0; kind <= kKindLast; ++kind) {
            s = ready; s.kind = kind;
            CHECK(evaluate(s, false) == Gate::Ready);
        }
    }

    // 2. Waits for the settle time, then fires once per ride.
    {
        Latch latch;
        CHECK(!latch.poll(Gate::Ready, 0));  // a clock at 0 is a valid start
        CHECK(!latch.poll(Gate::Ready, Latch::kSettleMs - 1));
        CHECK(latch.poll(Gate::Ready, Latch::kSettleMs));
        CHECK(!latch.poll(Gate::Ready, 100000));
        CHECK(!latch.poll(Gate::Skipping, 100250));
        CHECK(!latch.poll(Gate::Ready, 200000));  // still the same ride
        CHECK(!latch.poll(Gate::NotRiding, 200250));
        CHECK(!latch.poll(Gate::Ready, 300000));
        CHECK(latch.poll(Gate::Ready, 300000 + Latch::kSettleMs));
    }

    // 3. An interruption starts the wait again.
    {
        Latch latch;
        CHECK(!latch.poll(Gate::Ready, 1000));
        CHECK(!latch.poll(Gate::PromptOff, 2000));
        CHECK(!latch.poll(Gate::Ready, 3000));
        CHECK(!latch.poll(Gate::Ready, 4000));
        CHECK(latch.poll(Gate::Ready, 4500));
        // 4. A refused call may be tried again on the same ride, after another wait.
        latch.retry();
        CHECK(!latch.fired());
        CHECK(!latch.poll(Gate::Ready, 4750));
        CHECK(latch.poll(Gate::Ready, 6250));
    }
    std::puts("ride_skip: ok");
    return 0;
}
