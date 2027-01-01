#pragma once
#include <cstdint>

namespace player_progress {
bool attributes_available() noexcept;
bool set_attributes(int character, const int* ranks); // character: 0 Lucia, 1 Jason; four ranks.
bool relationship_available() noexcept;
bool set_relationship(int points);
// The lowest points of relationship grades 1, 2 and 3 (grade 0 starts at 0). The game shows grade N as N + 1
// pips. These are the values the trainer has always used (PS5 port notes); the game keeps its own in tunables.
inline constexpr int relationship_grade_start[3]{21, 61, 86};
constexpr int relationship_grade(int points) noexcept {
    return points < relationship_grade_start[0] ? 0 : points < relationship_grade_start[1] ? 1 :
        points < relationship_grade_start[2] ? 2 : 3;
}
// What the game has now, read on the script thread twice a second while the menu shows it (or a lock
// is on): NaN and -1 until read. The story's allowed range is -1 when the object can't be read.
float relationship_now() noexcept;
int relationship_low() noexcept;
int relationship_high() noexcept;
// Lock: puts the relationship back to the value last set (or the value when locked) within 2 s.
bool relationship_lock_enabled() noexcept;
bool set_relationship_lock(bool enabled);
// Criminal profile (ported from Kerosene, MIT). Profiles: 0 Professional, 1 Hardened, 2 Violent,
// 3 Psycho, 4 Irredeemable (a condition shown over the profile). Scores: -100 (Psycho) to 10.
constexpr int criminal_profile_count = 5;
constexpr int criminal_score_min = -100, criminal_score_max = 10;
bool criminal_record_available() noexcept;
bool set_criminal_record(int character, int level); // Lua: level 0 Psycho to 3 Professional.
int criminal_profile(int character) noexcept;        // -1 until read
float criminal_score(int character) noexcept;        // NaN until read
bool set_criminal_profile(int character, int profile);
bool set_criminal_score(int character, int score);
// Lock: puts the profile and score back within a second when the game moves them.
bool criminal_lock_enabled(int character) noexcept;
bool set_criminal_lock(int character, bool enabled);
// No money limit: raises what the pocket ($20,000) and the BuckMe tiers can hold (money_limits.hpp). Off and
// release put the game's limits back.
bool no_money_limit_available() noexcept;
bool no_money_limit_enabled() noexcept;
bool set_no_money_limit(bool enabled);
void sync_money_limit();    // Menu thread, every pass: it has to raise them while the game loads a save.
void release_money_limit(); // The same thread, before the trainer leaves.
bool cash_transactions_available() noexcept;
std::int64_t cash_limit() noexcept; // The most add_cash takes: more while the pocket's limit is raised.
bool add_cash(std::int64_t amount);
bool cash_busy() noexcept; // A cash or BuckMe transaction is waiting for the game.
// BuckMe, the bank account. The balance is refreshed once a second; -1 while it can't be read.
bool bank_available() noexcept;
std::int64_t bank_balance() noexcept;
std::int64_t bank_limit() noexcept;
bool add_bank(std::int64_t amount);
bool set_bank(std::int64_t target); // Only raises the balance: the game takes money out only when it's spent.
// Deposit all cash: what the ATM does with everything the current character carries, up to the account's limit
// (cash_deposit.hpp). The numbers of the last deposit are for the DepositAllDone and DepositAllLimit messages.
bool deposit_all_available() noexcept;
bool deposit_all_cash();
struct DepositAll { std::int64_t amount{}, limit{}, left{}; };
DepositAll last_deposit_all() noexcept;
void tick();
void shutdown();
}
