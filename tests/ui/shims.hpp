#pragma once

// Fixed values for what the menu normally reads from the running game.
//
// Each shim namespace pulls in the real module and replaces a few functions; the #defines at the
// end make app.cpp use the shims. Everything not listed is the real code. Add a function here only
// when the menu shows a live value, or when available() needs more than Native handlers (game
// memory, code patterns) and the option would otherwise be greyed out in the "live" state.

#include "../../src/builtin_cheats.hpp"
#include "../../src/cheat_features.hpp"
#include "../../src/fitness_features.hpp"
#include "../../src/game_features.hpp"
#include "../../src/logger.hpp"
#include "../../src/player_progress.hpp"
#include "../../src/ride_skip.hpp"
#include "../../src/mission_save.hpp"
#include "../../src/scooter_bros.hpp"
#include "../../src/scooter_delivery.hpp"
#include "../../src/bret_pickup.hpp"
#include "../../src/bret_lucia.hpp"
#include "../../src/tool_unlocks.hpp"
#include "../../src/pns_unlocks.hpp"
#include "../../src/trainer_features.hpp"
#include "../../src/vehicle_paint.hpp"
#include "../../src/vehicle_spawn.hpp"
#include "../../src/world_features.hpp"
#include "fake_runtime.hpp"

#include <optional>
#include <string>
#include <vector>

namespace shim_game_features {
using namespace ::game_features;
inline std::optional<PlayerHealth> player_health() {
    if (!ui_preview::game_ready()) return std::nullopt;
    return PlayerHealth{164, 200, 71.0f, 100.0f};
}
inline std::optional<int> player_wanted_level() {
    return ui_preview::game_ready() ? std::optional<int>(2) : std::nullopt;
}
inline std::optional<int> player_max_wanted_level() {
    return ui_preview::game_ready() ? std::optional<int>(6) : std::nullopt;
}
inline std::optional<Position> current_target_position() {
    return ui_preview::game_ready() ? std::optional<Position>(Position{-1234.5f, 2345.6f, 31.2f}) : std::nullopt;
}
inline i18n::Text status() noexcept {
    return ui_preview::game_ready() ? i18n::Text::ModifiersApplied : i18n::Text::RuntimeStarting;
}
inline bool infinite_focus_available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_game_features

namespace shim_trainer_features {
using namespace ::trainer_features;
inline bool available(Toggle) noexcept { return ui_preview::game_ready(); }
// A few switches on, so checked boxes and the rows they reveal (the help under a switch) are drawn.
inline bool enabled(Toggle toggle) noexcept {
    return ui_preview::game_ready() && (toggle == Toggle::NoRagdoll ||
        toggle == Toggle::AutoRepair);
}
inline std::optional<float> current_vehicle_speed_kmh() noexcept {
    return ui_preview::game_ready() ? std::optional<float>(142.0f) : std::nullopt;
}
inline std::optional<VehicleEngineCondition> current_vehicle_engine_condition() noexcept {
    return ui_preview::game_ready() ? std::optional<VehicleEngineCondition>({870.0f, 1000.0f}) : std::nullopt;
}
} // namespace shim_trainer_features

namespace shim_fitness_features {
using namespace ::fitness_features;
inline bool multiplier_available() noexcept { return ui_preview::game_ready(); }
inline bool toggles_available() noexcept { return ui_preview::game_ready(); }
inline bool level_up_available() noexcept { return ui_preview::game_ready(); }
// One skill part way, one at its maximum, one at the start.
inline CharacterSnapshot character_snapshot(int) noexcept {
    if (!ui_preview::game_ready()) return {};
    return {true, 1, 3, 2, 3, 0, 0};
}
} // namespace shim_fitness_features

namespace shim_cheat_features {
using namespace ::cheat_features;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_cheat_features

namespace shim_builtin_cheats {
using namespace ::builtin_cheats;
inline bool game_cheats_available() noexcept { return ui_preview::game_ready(); }
inline bool vehicle_available() noexcept { return ui_preview::game_ready(); }
inline bool toggle_available(Toggle) noexcept { return ui_preview::game_ready(); }
inline bool action_available(Action) noexcept { return ui_preview::game_ready(); }
inline bool slot_cheats_available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_builtin_cheats

namespace shim_ride_skip {
using namespace ::ride_skip;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_ride_skip

namespace shim_scooter_bros {
using namespace ::scooter_bros;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_scooter_bros

namespace shim_scooter_delivery {
using namespace ::scooter_delivery;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_scooter_delivery

namespace shim_bret_pickup {
using namespace ::bret_pickup;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_bret_pickup

namespace shim_bret_lucia {
using namespace ::bret_lucia;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_bret_lucia

namespace shim_mission_save {
using namespace ::mission_save;
inline bool available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_mission_save

namespace shim_player_progress {
using namespace ::player_progress;
inline bool deposit_all_available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_player_progress

namespace shim_tool_unlocks {
using namespace ::tool_unlocks;
inline bool available() noexcept { return ui_preview::game_ready(); }
// Fixed answers for the picture: one tool of each kind the page can show.
inline Display status(Tool tool) noexcept {
    if (!ui_preview::game_ready()) return Display::Unavailable;
    return tool == Tool::KeyCloner ? Display::Owned : Display::NotOwned;
}
} // namespace shim_tool_unlocks

namespace shim_pns_unlocks {
using namespace ::pns_unlocks;
inline bool available() noexcept { return ui_preview::game_ready(); }
// Fixed answers for the picture: registration and selling unlocked, advanced trackers not yet.
inline Display status(Group group) noexcept {
    if (!ui_preview::game_ready()) return Display::Unavailable;
    return group == Group::RegistrationAndSelling ? Display::Unlocked : Display::NotUnlocked;
}
} // namespace shim_pns_unlocks

namespace shim_vehicle_spawn {
using namespace ::vehicle_spawn;
inline bool available() noexcept { return ui_preview::game_ready(); }
inline bool unlocked_spawn_available() noexcept { return ui_preview::game_ready(); }
inline bool game_placement_available() noexcept { return ui_preview::game_ready(); }
inline bool warp_nearest_available() noexcept { return ui_preview::game_ready(); }
inline bool runtime_catalog_available() noexcept { return ui_preview::game_ready(); }
inline bool collect_nearby_vehicle_models_available() noexcept { return ui_preview::game_ready(); }
} // namespace shim_vehicle_spawn

namespace shim_vehicle_paint {
using namespace ::vehicle_paint;
inline CatalogState catalog_state() noexcept {
    return ui_preview::game_ready() ? CatalogState::Ready : CatalogState::NotLoaded;
}
inline std::size_t catalog_count() noexcept { return ui_preview::game_ready() ? 4012 : 0; }
} // namespace shim_vehicle_paint

namespace shim_world_features {
using namespace ::world_features;
inline float time_scale_max() noexcept { return kMaxTimeScale; }
inline std::optional<WorldState> state() {
    if (!ui_preview::game_ready()) return std::nullopt;
    // joaat of clear, clouds, overcast, rain, thunder, foggy.
    return WorldState{14, 35, 2000, {0x36A83D84u, 0x30FDAF5Cu, 0xBB898D2Du, 0x54A69840u, 0xB677829Fu, 0xAE737644u}};
}
} // namespace shim_world_features

// Real log lines carry timestamps and the process id, which would make every comparison differ.
namespace shim_gta6master_log {
using namespace ::gta6master_log;
inline std::vector<std::string> recent(std::size_t = 160) {
    return {"12:00:01.120  gta6master session started in runner PID 4242.\n",
        "12:00:01.310  Loaded menu font: msyh.ttc\n",
        "12:00:04.870  Native runtime ready: 6000 handlers resolved from the Scarlett 1.0.2.1 image; "
        "the script update hook is installed and the first tick was received.\n",
        "12:00:09.004  Menu search indexed 214 controls.\n"};
}
inline std::wstring file_path() {
    return L"C:\\Users\\Player\\AppData\\Local\\gta6master\\logs\\gta6master-4242.log";
}
} // namespace shim_gta6master_log
