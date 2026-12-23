#include "cash_deposit.hpp"

#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    using namespace cash_deposit;
    constexpr std::int64_t most = 2147483647;

    // 1. Everything fits, also when it fills the account to the dollar.
    auto p = plan(12340, 48250, 100000);
    CHECK(p.step == Step::Deposit && p.amount == 12340 && p.left == 0 && p.limit == 100000);
    p = plan(51750, 48250, 100000);
    CHECK(p.step == Step::Deposit && p.amount == 51750 && p.left == 0);

    // 2. Too much cash: only up to the limit, the rest stays.
    p = plan(60000, 48250, 100000);
    CHECK(p.step == Step::Deposit && p.amount == 51750 && p.left == 8250);
    p = plan(500, 99999, 100000);
    CHECK(p.step == Step::Deposit && p.amount == 1 && p.left == 499);

    // 3. No room (also a balance above the limit): nothing moves.
    CHECK(plan(500, 100000, 100000).step == Step::Full && plan(500, 100000, 100000).amount == 0);
    CHECK(plan(500, 100001, 100000).step == Step::Full && plan(500, 100001, 100000).left == 500);

    // 4. No cash, no account.
    CHECK(plan(0, 48250, 100000).step == Step::NoCash);
    CHECK(plan(0, 100000, 100000).step == Step::NoCash);
    CHECK(plan(500, 0, 0).step == Step::NoAccount && plan(500, 0, 0).amount == 0);

    // 5. No limit: the 32-bit maximum still holds.
    p = plan(1000000, 5000000, -1);
    CHECK(p.step == Step::Deposit && p.amount == 1000000 && p.left == 0 && p.limit == most);
    p = plan(1000, most - 10, -1);
    CHECK(p.step == Step::Deposit && p.amount == 10 && p.left == 990);
    CHECK(plan(1000, most, -1).step == Step::Full);

    // 6. Values that make no sense never move money.
    CHECK(plan(-1, 0, 100000).step == Step::Invalid);
    CHECK(plan(500, -1, 100000).step == Step::Invalid);
    CHECK(plan(500, 0, -2).step == Step::Invalid);
    CHECK(plan(most + 1, 0, 100000).step == Step::Invalid);

    // 7. Money is neither made nor lost, and the limit is never passed.
    for (std::int64_t cash = 1; cash < 40000; cash += 777)
        for (std::int64_t balance = 0; balance <= 16000; balance += 499) {
            const auto each = plan(cash, balance, 15000);
            CHECK(each.amount + each.left == cash && each.amount >= 0 && each.left >= 0);
            CHECK(balance > 15000 ? each.amount == 0 : balance + each.amount <= 15000);
        }

    // 8. Result slots: sign or zero extended, or nothing returned.
    constexpr std::uint64_t none = 0xBAD0BAD0BAD0BAD0ull;
    std::int64_t amount{};
    CHECK(decode_amount(true, 20000, none, amount) && amount == 20000);
    CHECK(decode_amount(true, 0xFFFFFFFFFFFFFFFFull, none, amount) && amount == -1);
    CHECK(decode_amount(true, 0x00000000FFFFFFFFull, none, amount) && amount == -1);
    CHECK(!decode_amount(true, none, none, amount) && !decode_amount(false, 20000, none, amount));

    // 9. Confirmed only when both sides moved.
    CHECK(confirm(500, 0, 100, 600, 500, 16) == Progress::Done);
    CHECK(confirm(500, 20, 100, 600, 500, 16) == Progress::Done);
    CHECK(confirm(500, 500, 100, 600, 500, 16) == Progress::Waiting);
    CHECK(confirm(500, 0, 100, 100, 500, 16) == Progress::Waiting);
    CHECK(confirm(500, 0, 100, 599, 500, kConfirmMs) == Progress::Waiting);
    CHECK(confirm(500, 500, 100, 600, 500, kConfirmMs + 1) == Progress::TimedOut);
    CHECK(confirm(500, -1, 100, 600, 500, 16) == Progress::Waiting);

    std::puts("cash_deposit: all checks passed");
    return 0;
}
