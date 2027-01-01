#pragma once

#include "i18n.hpp"
#include "saved_locations.hpp"

#include <cstdint>
#include <optional>
#include <functional>
#include <string>

namespace game_features {

enum class PlayerPolicy { EveryoneIgnore, PoliceIgnore };

struct PlayerHealth {
    std::int32_t current;
    std::int32_t maximum;
    std::optional<float> stamina;
    std::optional<float> maximum_stamina;
};

struct Position {
    float x{};
    float y{};
    float z{};
};

bool queue_action(i18n::Text queued_status, std::function<i18n::Text()> action);
// True while queue_action would reject a new request (one player action runs at a time).
[[nodiscard]] bool queue_busy() noexcept;
void report_status(i18n::Text value);
// For a message with values in it: `logged` goes to the log, as the message itself is only a format there.
void report_status(i18n::Text value, const std::string& logged);
void tick();
// Queues the cleanup for the script thread; false when it has not run within the time limit.
bool shutdown(unsigned long time_limit_ms);
[[nodiscard]] bool vehicle_controls_available() noexcept;
[[nodiscard]] bool kill_vehicle_engine_available() noexcept;
bool kill_current_vehicle_engine();
[[nodiscard]] bool break_vehicle_doors_available() noexcept;
bool break_current_vehicle_doors();
bool clean_current_vehicle();
bool dirty_current_vehicle();
bool upright_current_vehicle();
[[nodiscard]] bool auto_upright_available() noexcept;
[[nodiscard]] bool auto_upright_enabled() noexcept;
bool set_auto_upright_enabled(bool enabled) noexcept;
[[nodiscard]] bool location_controls_available() noexcept;
bool save_current_location(std::string name);
bool remove_saved_location(std::string name);
bool teleport_to_location(saved_locations::Location location);
[[nodiscard]] bool stamina_modifiers_available() noexcept;
bool set_stamina_modifiers(float depletion, float recharge);
bool reset_stamina_modifiers();
[[nodiscard]] bool focus_depletion_available() noexcept;
bool set_focus_depletion(float multiplier);
bool reset_focus_depletion();
[[nodiscard]] bool infinite_ammo_available() noexcept;
[[nodiscard]] bool infinite_ammo_enabled() noexcept;
bool set_infinite_ammo(bool enabled);
[[nodiscard]] bool infinite_focus_available() noexcept;
[[nodiscard]] bool infinite_focus_enabled() noexcept;
bool set_infinite_focus_enabled(bool enabled);
[[nodiscard]] bool reference_infinite_ammo_available() noexcept;
[[nodiscard]] bool reference_infinite_ammo_enabled() noexcept;
bool set_reference_infinite_ammo_enabled(bool enabled);
[[nodiscard]] bool health_available() noexcept;
void refresh_player_health();
[[nodiscard]] std::optional<PlayerHealth> player_health();
[[nodiscard]] bool set_player_max_health_available() noexcept;
bool set_player_max_health(std::int32_t maximum);
[[nodiscard]] bool set_health_recharge_multiplier_available() noexcept;
bool set_health_recharge_multiplier(float multiplier);
[[nodiscard]] bool set_player_opacity_available() noexcept;
bool set_player_opacity(int alpha);
[[nodiscard]] bool vitals_available() noexcept;
[[nodiscard]] bool restore_all_available() noexcept;
bool restore_all();
[[nodiscard]] bool keep_vitals_available() noexcept;
[[nodiscard]] bool keep_vitals_enabled() noexcept;
bool set_keep_vitals_enabled(bool enabled);
[[nodiscard]] bool secondary_player_available() noexcept;
bool bring_secondary_player(float distance);
bool teleport_to_secondary_player();
[[nodiscard]] bool drunk_effect_available() noexcept;
[[nodiscard]] bool drunk_effect_enabled() noexcept;
bool set_drunk_effect_enabled(bool enabled);
[[nodiscard]] bool first_person_available() noexcept;
[[nodiscard]] bool first_person_enabled() noexcept;
bool set_first_person_enabled(bool enabled);
[[nodiscard]] bool suicide_player_available() noexcept;
bool suicide_player();
[[nodiscard]] bool extinguish_player_available() noexcept;
bool extinguish_player();
[[nodiscard]] bool player_sweat_available() noexcept;
bool set_player_sweat(float sweat);
[[nodiscard]] bool vehicle_repair_available() noexcept;
bool repair_current_vehicle();
[[nodiscard]] bool vehicle_fuel_value_available() noexcept;
bool set_current_vehicle_fuel_value(float value);
[[nodiscard]] bool infinite_fuel_available() noexcept;
[[nodiscard]] bool infinite_fuel_enabled() noexcept;
bool set_infinite_fuel_enabled(bool enabled) noexcept;
[[nodiscard]] bool extinguish_vehicle_available() noexcept;
bool extinguish_current_vehicle();
[[nodiscard]] bool burst_vehicle_tyres_available() noexcept;
bool burst_current_vehicle_tyres();
[[nodiscard]] bool explode_vehicle_available() noexcept;
bool explode_current_vehicle();
[[nodiscard]] bool mark_vehicle_owned_available() noexcept;
bool mark_current_vehicle_owned();
[[nodiscard]] bool player_policy_available(PlayerPolicy policy) noexcept;
[[nodiscard]] bool player_policy_enabled(PlayerPolicy policy) noexcept;
bool set_player_policy_enabled(PlayerPolicy policy, bool enabled);
[[nodiscard]] bool weapon_acquisition_available() noexcept;
[[nodiscard]] bool weapon_acquisition_pending() noexcept;
bool acquire_weapon(std::uint32_t weapon);
[[nodiscard]] bool weapon_equip_available() noexcept;
bool equip_weapon(std::uint32_t weapon);
[[nodiscard]] bool invincibility_available() noexcept;
[[nodiscard]] bool invincibility_enabled() noexcept;
bool toggle_invincibility();
[[nodiscard]] bool stamina_available() noexcept;
[[nodiscard]] bool infinite_stamina_enabled() noexcept;
bool set_infinite_stamina(bool enabled);
[[nodiscard]] bool wanted_level_available() noexcept;
void refresh_player_wanted_level();
[[nodiscard]] std::optional<int> player_wanted_level();
// The game's maximum wanted level, read with the current one (refresh_player_wanted_level).
[[nodiscard]] std::optional<int> player_max_wanted_level();
bool clear_wanted_level();
bool set_wanted_level(int level);
bool set_max_wanted_level(int level);
[[nodiscard]] bool never_wanted_available() noexcept;
[[nodiscard]] bool never_wanted_enabled() noexcept;
[[nodiscard]] bool never_wanted_pending() noexcept;
bool toggle_never_wanted();
[[nodiscard]] bool waypoint_teleport_available() noexcept;
bool teleport_to_waypoint();
[[nodiscard]] bool auto_waypoint_enabled() noexcept;
bool set_auto_waypoint_enabled(bool enabled) noexcept;
[[nodiscard]] bool clear_waypoint_available() noexcept;
bool clear_waypoint();
[[nodiscard]] bool coordinate_teleport_available() noexcept;
bool teleport_current_target(float x, float y, float z);
[[nodiscard]] bool set_target_heading_available() noexcept;
bool set_current_target_heading(float degrees);
void refresh_current_target_position();
[[nodiscard]] std::optional<Position> current_target_position();
[[nodiscard]] bool teleport_undo_available() noexcept;
bool undo_last_teleport();
[[nodiscard]] i18n::Text status() noexcept;

} // namespace game_features
