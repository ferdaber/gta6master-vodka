#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

// "Deposit all cash" (Player tab, "Money"): the ATM's own deposit, for everything the character carries
// (spec: re-kit/reports/cash-and-buckme-limits.md, "ATM deposit"). The ATM screen (17ca1d94:f_08865f) moves
// money with one transfer between two inventory locations, so the cash is taken and the balance raised
// together. This header holds the numbers and the decision, without any game access; player_progress.cpp
// makes the calls.
namespace cash_deposit {

// The player's wallet component, 08d17348:T21417. Its layout up to the entity (VM +0) is the one the tools
// component has, so tool_unlocks finds the player's.
inline constexpr std::uint64_t kWalletTypeHash = 0xBB63CC8B863F88E8ull;

// Functions of 08d17348 that take the wallet first.
inline constexpr std::uint32_t kCashFunction = 0x43F0CDu;      // i32 (wallet, item): cash on hand
inline constexpr std::uint32_t kCheckingFunction = 0x43E7C9u;  // i32 (wallet, item): BuckMe checking
inline constexpr std::uint32_t kLimitFunction = 0x43FAC7u;     // i32 (wallet, location, item): -1 = no limit
// (wallet, amount, from, to, item, reason, 0, 0, 3, 0), as the ATM calls it.
inline constexpr std::uint32_t kTransferFunction = 0x96EEABu;

inline constexpr std::uint32_t kCashItem = 0x7C407083u;          // joaat("currency_cash")
inline constexpr std::uint32_t kOnHandLocation = 0x7B78A969u;
inline constexpr std::uint32_t kCheckingLocation = 0x33D93B8Cu;  // joaat("bank_checking")
inline constexpr std::uint32_t kAtmReason = 0xDFADCFB3u;

enum class Step : std::uint8_t {
    Deposit,    // move `amount`
    NoCash,
    Full,       // the account has no room
    NoAccount,  // the game gives the account a limit of 0
    Invalid,    // the values make no sense: nothing is moved
};

struct Plan {
    Step step{Step::Invalid};
    std::int64_t amount{};  // to deposit
    std::int64_t left{};    // cash that stays on hand
    std::int64_t limit{};   // the account's limit
};

// How much to deposit: all the cash, or what the account has room for. As at the ATM, a limit of -1 counts as
// the largest 32-bit amount, which is also all the balance functions can report.
[[nodiscard]] constexpr Plan plan(std::int64_t cash, std::int64_t balance, std::int64_t limit) noexcept {
    constexpr std::int64_t most = (std::numeric_limits<std::int32_t>::max)();
    Plan out;
    out.limit = limit == -1 ? most : limit;
    if (cash < 0 || cash > most || balance < 0 || balance > most || limit < -1 || limit > most) return out;
    out.left = cash;
    if (limit == 0) { out.step = Step::NoAccount; return out; }
    if (cash == 0) { out.step = Step::NoCash; return out; }
    const std::int64_t room = out.limit - balance;
    if (room <= 0) { out.step = Step::Full; return out; }
    out.step = Step::Deposit;
    out.amount = (std::min)(cash, room);
    out.left = cash - out.amount;
    return out;
}

// A script i32 result: only the low half of the slot counts. False when the function returned nothing.
[[nodiscard]] constexpr bool decode_amount(bool finished, std::uint64_t slot, std::uint64_t no_result,
                                           std::int64_t& amount) noexcept {
    if (!finished || slot == no_result) return false;
    amount = static_cast<std::int32_t>(static_cast<std::uint32_t>(slot));
    return true;
}

enum class Progress : std::uint8_t { Waiting, Done, TimedOut };
inline constexpr std::uint64_t kConfirmMs = 10000;

// Done only when the money left the pocket AND reached the account. Cash picked up or spent meanwhile must not
// hide that, so the cash only has to be lower than before.
[[nodiscard]] constexpr Progress confirm(std::int64_t cash_before, std::int64_t cash_now, std::int64_t bank_before,
                                         std::int64_t bank_now, std::int64_t amount, std::uint64_t waited_ms) noexcept {
    if (cash_now >= 0 && bank_now >= 0 && cash_now < cash_before && bank_now >= bank_before + amount) return Progress::Done;
    return waited_ms > kConfirmMs ? Progress::TimedOut : Progress::Waiting;
}

}  // namespace cash_deposit
