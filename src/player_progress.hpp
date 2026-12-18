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
bool criminal_record_available() noexcept;
bool set_criminal_record(int character, int level);
bool cash_transactions_available() noexcept;
bool add_cash(std::int64_t amount);
bool cash_busy() noexcept;
void tick();
void shutdown();
}
