#pragma once

#include "i18n.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace world_features {

enum class RandomWorldFeature { Police, Trains, Boats };
enum class WorldDensity { Traffic, Pedestrians, AmbientPedestrians };

struct WorldState {
    int hour{-1};
    int minute{-1};
    int milliseconds_per_game_minute{-1};
    std::vector<std::uint32_t> weather_types;
};

bool clock_available() noexcept;
bool clock_hold_enabled() noexcept;
bool clock_pause_available() noexcept;
bool clock_pause_enabled() noexcept;
bool clock_speed_available() noexcept;
bool time_scale_available() noexcept;
// Game speed (SET_TIME_SCALE). The menu slider and Lua set the target at any time; while the
// switch is on, the script-thread tick applies it, verifies it by readback and re-applies it
// when the game changes it. Turning it off restores the value the game had before.
inline constexpr float kMinTimeScale = 0.1f;
// The game takes the minimum of its time-scale requests and caps the result at 1.0, so
// SET_TIME_SCALE only covers slow motion. Above 1 the game time scale stays at 1 and
// game_speed_hook multiplies the scale of the game timers instead.
inline constexpr float kMaxNativeTimeScale = 1.0f;
inline constexpr float kMaxTimeScale = 2.0f;
[[nodiscard]] bool time_scale_enabled() noexcept;
// The slider's upper limit: 2 when game_speed_hook is available, otherwise 1.
[[nodiscard]] float time_scale_max() noexcept;
// Menu thread, every loop iteration: sets the game_speed_hook factor from the switch and the
// target. Returns false when a speed above 1 could not be applied (the target is reset to 1).
bool sync_time_scale_hook() noexcept;
bool set_time_scale_enabled(bool enabled) noexcept;
[[nodiscard]] float time_scale_target() noexcept;
void set_time_scale_target(float scale) noexcept;
bool weather_available() noexcept;
void refresh();
std::optional<WorldState> state();
bool set_clock(int hour, int minute);
bool set_clock_hold(bool enabled, int hour, int minute);
[[nodiscard]] bool clock_sync_available() noexcept;
[[nodiscard]] bool clock_sync_enabled() noexcept;
bool set_clock_sync_enabled(bool enabled) noexcept;
bool set_clock_paused(bool paused);
bool set_clock_speed(float multiplier);
bool restore_clock_speed();
void tick();
bool set_weather(std::uint32_t hash);
bool restore_weather();
[[nodiscard]] bool weather_hold_available() noexcept;
[[nodiscard]] bool weather_hold_enabled() noexcept;
bool set_weather_hold_enabled(bool enabled, std::uint32_t hash) noexcept;
[[nodiscard]] bool wind_direction_available() noexcept;
bool set_wind_direction(float direction);
[[nodiscard]] bool random_weather_available() noexcept;
bool set_random_weather();
[[nodiscard]] bool clear_weather_override_available() noexcept;
bool clear_weather_override();
[[nodiscard]] bool gravity_level_available() noexcept;
bool set_gravity_level(std::int32_t level);
[[nodiscard]] bool game_pause_available() noexcept;
[[nodiscard]] bool game_paused() noexcept;
bool set_game_paused(bool paused);
[[nodiscard]] bool far_lights_available() noexcept;
[[nodiscard]] bool far_lights_disabled() noexcept;
bool set_far_lights_disabled(bool disabled);
i18n::Text weather_name(std::uint32_t hash) noexcept;
// The game's own name for a weather type ("am_clear"), or nullptr when it is not a known one.
const char* weather_internal_name(std::uint32_t hash) noexcept;
// SET_WEATHER_TYPE's hash of a weather type name (lower-case joaat).
std::uint32_t weather_hash_from_name(std::string_view name) noexcept;
[[nodiscard]] bool random_world_feature_available(RandomWorldFeature feature) noexcept;
[[nodiscard]] bool random_world_feature_enabled(RandomWorldFeature feature) noexcept;
bool set_random_world_feature_enabled(RandomWorldFeature feature, bool enabled);
[[nodiscard]] bool world_density_available(WorldDensity density) noexcept;
[[nodiscard]] bool world_density_enabled(WorldDensity density) noexcept;
void set_world_density_enabled(WorldDensity density, bool enabled) noexcept;
void set_world_density_multiplier(WorldDensity density, float multiplier) noexcept;
void restore_temporary_settings();

} // namespace world_features
