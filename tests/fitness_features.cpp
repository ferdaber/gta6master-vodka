#include "fitness_features.hpp"

#include <array>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    // Multiplier validation, sanitization, and index mapping.
    CHECK(fitness_features::valid_multiplier(1));
    CHECK(fitness_features::valid_multiplier(2));
    CHECK(fitness_features::valid_multiplier(4));
    CHECK(fitness_features::valid_multiplier(8));
    CHECK(fitness_features::valid_multiplier(16));
    CHECK(!fitness_features::valid_multiplier(0));
    CHECK(!fitness_features::valid_multiplier(-2));
    CHECK(!fitness_features::valid_multiplier(3));
    CHECK(!fitness_features::valid_multiplier(32));

    CHECK(fitness_features::sanitize_multiplier(8) == 8);
    CHECK(fitness_features::sanitize_multiplier(0) == 1);
    CHECK(fitness_features::sanitize_multiplier(5) == 1);
    CHECK(fitness_features::sanitize_multiplier(99) == 1);

    CHECK(fitness_features::multiplier_index(1) == 0);
    CHECK(fitness_features::multiplier_index(2) == 1);
    CHECK(fitness_features::multiplier_index(4) == 2);
    CHECK(fitness_features::multiplier_index(8) == 3);
    CHECK(fitness_features::multiplier_index(16) == 4);
    CHECK(fitness_features::multiplier_index(7) == 0);

    // Tuning requirement scaling: positive requirements divide cleanly with a floor of 1;
    // max-level requirements (<= 0) and 1x pass through untouched.
    CHECK(fitness_features::scale_tuning_requirement(100, 1) == 100);
    CHECK(fitness_features::scale_tuning_requirement(100, 2) == 50);
    CHECK(fitness_features::scale_tuning_requirement(100, 4) == 25);
    CHECK(fitness_features::scale_tuning_requirement(100, 8) == 12);
    CHECK(fitness_features::scale_tuning_requirement(100, 16) == 6);
    CHECK(fitness_features::scale_tuning_requirement(10, 16) == 1);
    CHECK(fitness_features::scale_tuning_requirement(1, 16) == 1);
    CHECK(fitness_features::scale_tuning_requirement(0, 16) == 0);
    CHECK(fitness_features::scale_tuning_requirement(-5, 8) == -5);
    CHECK(fitness_features::scale_tuning_requirement(100, 0) == 100);

    // Timer list maintenance: selective stripping, tail compaction/zeroing, and need refresh.
    {
        std::array<fitness_features::TimerEntry, 7> timers{{
            {1000, 0}, // cardio decay
            {1010, 1}, // strength decay
            {1020, 2}, // unrelated timer
            {1030, 3}, // strength cooldown
            {1040, 4}, // cardio cooldown
            {1050, 8}, // meal timer
            {1060, 9}, // sleep timer
        }};

        // No-op when nothing enabled.
        fitness_features::TimerMaintenance none{};
        none.now_ts = 5000;
        const auto r0 = fitness_features::apply_timer_maintenance(timers.data(), timers.size(), none);
        CHECK(!r0.changed && r0.new_count == 7);

        // Strip only strength decay + cardio cooldown, and refresh meal only.
        fitness_features::TimerMaintenance partial{};
        partial.strip_strength_decay = true;
        partial.strip_cardio_cooldown = true;
        partial.refresh_meal = true;
        partial.now_ts = 5000;
        const auto r1 = fitness_features::apply_timer_maintenance(timers.data(), timers.size(), partial);
        CHECK(r1.changed && r1.new_count == 5);
        CHECK(timers[0].id == 0 && timers[0].timestamp == 1000);
        CHECK(timers[1].id == 2 && timers[1].timestamp == 1020);
        CHECK(timers[2].id == 3 && timers[2].timestamp == 1030);
        CHECK(timers[3].id == 8 && timers[3].timestamp == 5000);
        CHECK(timers[4].id == 9 && timers[4].timestamp == 1060);
        // Compacted tail slots are zeroed.
        CHECK(timers[5].id == 0 && timers[5].timestamp == 0);
        CHECK(timers[6].id == 0 && timers[6].timestamp == 0);

        // Re-running with same state is a no-op (meal already at now_ts).
        const auto r2 = fitness_features::apply_timer_maintenance(timers.data(), r1.new_count, partial);
        CHECK(!r2.changed && r2.new_count == 5);

        // Strip remaining decay/cooldown and refresh sleep.
        fitness_features::TimerMaintenance rest{};
        rest.strip_cardio_decay = true;
        rest.strip_strength_cooldown = true;
        rest.refresh_sleep = true;
        rest.now_ts = 6000;
        const auto r3 = fitness_features::apply_timer_maintenance(timers.data(), r1.new_count, rest);
        CHECK(r3.changed && r3.new_count == 3);
        CHECK(timers[0].id == 2 && timers[0].timestamp == 1020);
        CHECK(timers[1].id == 8 && timers[1].timestamp == 5000);
        CHECK(timers[2].id == 9 && timers[2].timestamp == 6000);
        CHECK(timers[3].id == 0 && timers[3].timestamp == 0);
        CHECK(timers[4].id == 0 && timers[4].timestamp == 0);
    }

    // Empty / null timer list edge cases.
    {
        fitness_features::TimerMaintenance all{};
        all.strip_cardio_decay = true;
        const auto r_null = fitness_features::apply_timer_maintenance(nullptr, 3, all);
        CHECK(!r_null.changed && r_null.new_count == 0);
        fitness_features::TimerEntry single{100, 0};
        const auto r_zero = fitness_features::apply_timer_maintenance(&single, 0, all);
        CHECK(!r_zero.changed && r_zero.new_count == 0);
    }

    // Vtable slot reader.
    {
        struct VtableEntry {
            std::uint32_t offset;
            std::uint32_t flags;
        };
        const VtableEntry vtable[]{
            {0x00000000u, 0x000000FFu}, // sentinel
            {0x00000000u, 0x00000000u}, // zero offset
            {0x0006E8B0u, 0x00000000u}, // valid slot
            {0x0006F320u, 0x00000001u}, // valid slot with non-sentinel flag
        };
        std::uint32_t out = 0xDEADBEEFu;
        CHECK(!fitness_features::read_vtable_method_offset(nullptr, 4, 2, out));
        CHECK(!fitness_features::read_vtable_method_offset(vtable, 4, 4, out));
        CHECK(!fitness_features::read_vtable_method_offset(vtable, 4, 0, out));
        CHECK(!fitness_features::read_vtable_method_offset(vtable, 4, 1, out));
        CHECK(fitness_features::read_vtable_method_offset(vtable, 4, 2, out) && out == 0x0006E8B0u);
        CHECK(fitness_features::read_vtable_method_offset(vtable, 4, 3, out) && out == 0x0006F320u);
    }

    return 0;
}
