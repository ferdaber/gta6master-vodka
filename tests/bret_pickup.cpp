#include "bret_pickup.hpp"

#include <cstdio>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

using namespace bret_pickup;

struct Run {
    Outcome outcome;
    std::size_t queries;
    int clears;
};

// Answers the queries in order; `clear_works` is what clear() returns.
Run run(const std::vector<Query>& answers, bool clear_works = true) {
    Run result{};
    result.outcome = check([&] { return answers.at(result.queries++); }, [&] { ++result.clears; return clear_works; });
    return result;
}

}  // namespace

int main() {
    // 1. No cooldown: nothing is cleared.
    auto r = run({Query::Inactive});
    CHECK(r.outcome == Outcome::NoCooldown && r.queries == 1 && r.clears == 0);

    // 2. A cooldown is cleared once, and the second query decides whether that worked.
    r = run({Query::Active, Query::Inactive});
    CHECK(r.outcome == Outcome::Cleared && r.queries == 2 && r.clears == 1);
    r = run({Query::Active, Query::Active});
    CHECK(r.outcome == Outcome::NotCleared && r.queries == 2 && r.clears == 1);

    // 3. A fault ends the check at once.
    r = run({Query::Faulted});
    CHECK(r.outcome == Outcome::Faulted && r.queries == 1 && r.clears == 0);
    r = run({Query::Active}, false);
    CHECK(r.outcome == Outcome::Faulted && r.queries == 1 && r.clears == 1);
    r = run({Query::Active, Query::Faulted});
    CHECK(r.outcome == Outcome::Faulted && r.clears == 1);

    // 4. Logging: every cleared cooldown, a failed clear once per change, nothing without a cooldown.
    CHECK(should_log(Outcome::Cleared, Outcome::NoCooldown));
    CHECK(should_log(Outcome::Cleared, Outcome::Cleared));
    CHECK(should_log(Outcome::NotCleared, Outcome::NoCooldown));
    CHECK(should_log(Outcome::NotCleared, Outcome::Cleared));
    CHECK(!should_log(Outcome::NotCleared, Outcome::NotCleared));
    CHECK(!should_log(Outcome::NoCooldown, Outcome::NotCleared));
    CHECK(should_log(Outcome::Faulted, Outcome::NoCooldown));

    std::puts("bret_pickup: all checks passed");
    return 0;
}
