#pragma once

#include "i18n.hpp"
#include "native_invoker.hpp"
#include <cstdint>
#include <optional>
#include <string_view>

namespace trainer_features {

enum class Toggle {
    NoRagdoll, Invisible, AutoHeal, NoDamage, FreezePosition, NoCollision, OnlyPlayerDamage,
    InfiniteBreath, BulletproofTyres,
    VehicleInvincible, AutoRepair, Nitro, VehicleInvisible, EntityGravity, Count
};
struct alignas(16) Vector3 { float x{}, y{}, z{}, reserved{}; };
struct VehicleEngineCondition { float current{}, maximum{}; };

bool available(Toggle feature) noexcept;
bool enabled(Toggle feature) noexcept;
bool set_enabled(Toggle feature, bool value);
bool armour_available() noexcept;
bool refill_armour();
bool tracker_available() noexcept;
bool tracker_pending() noexcept;
bool remove_vehicle_tracker();
// True while person spawning is switched off (CREATE_PED crashes the game); ped_spawn_available() is false then.
bool ped_spawn_off() noexcept;
bool ped_spawn_available() noexcept;
bool spawn_ped(std::string_view model_key_hex);
bool spawn_player_clone_available() noexcept;
bool spawn_player_clone();
bool ped_spawn_pending() noexcept;
// True after CREATE_PED faulted in this session; spawning stays off until the game restarts.
bool ped_spawn_blocked() noexcept;
std::size_t spawned_ped_count() noexcept;
bool delete_spawned_peds();
void set_menu_window(void* window) noexcept;
std::optional<float> current_vehicle_speed_kmh() noexcept;
std::optional<VehicleEngineCondition> current_vehicle_engine_condition() noexcept;
void tick(); // Game script thread only.
void restore(); // Game script thread only.

bool teleport_available() noexcept;
bool teleport_busy() noexcept;
bool teleport_undo_available() noexcept;
bool undo_teleport(native_invoker::Ped ped, native_invoker::Entity entity);
// approach > 0 lands that many metres short of the position, on the side the player comes from,
// facing it. Used for map activities, which the game cancels when the player appears on them.
// keep_undo leaves the position that "undo teleport" goes back to as it is.
i18n::Text begin_teleport(native_invoker::Ped ped, native_invoker::Entity entity,
    Vector3 position, float heading, bool ground, float approach = 0.0f, bool keep_undo = false);
bool cancel_teleport();
// Waypoint landing checks. Both are on by default; the menu thread sets them from its preferences
// and the next ground teleport reads them on the game script thread.
void set_water_avoidance_disabled(bool disabled) noexcept;
bool water_avoidance_disabled() noexcept;
void set_street_finding_disabled(bool disabled) noexcept;
bool street_finding_disabled() noexcept;
// Counts finished teleports (any result) and keeps the latest result, so a caller can tell whether
// the teleport it started arrived, timed out or was cancelled. Game script thread only.
std::uint32_t teleport_finish_count() noexcept;
i18n::Text last_teleport_result() noexcept;

} // namespace trainer_features
