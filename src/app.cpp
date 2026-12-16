#include "ipc.hpp"
#include "game_features.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "lua_scripts.hpp"
#include "native_invoker.hpp"
#include "world_features.hpp"
#include "trainer_features.hpp"
#include "player_progress.hpp"
#include "vehicle_spawn.hpp"
#include "vehicle_paint.hpp"
#include "focus_lock.hpp"
#include "fitness_features.hpp"
#include "cheat_features.hpp"
#include "host_input.hpp"
#include "menu_search.hpp"
#include "hotkeys.hpp"

#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <optional>
#include <string_view>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <unordered_map>
#include <atomic>
#include <array>

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using Microsoft::WRL::ComPtr;
using i18n::Text;

struct WeaponPreset {
    std::uint32_t key;
    const char* name;
    int category;
};

constexpr WeaponPreset weapon_presets[]{
#include "weapon_catalog.inc"
};

// Indexed by WeaponPreset::category (weapon_catalog.inc).
constexpr Text weapon_categories[]{
    Text::WeaponCategoryPistols, Text::WeaponCategoryRevolvers, Text::WeaponCategorySubmachineGuns,
    Text::WeaponCategoryShotguns, Text::WeaponCategoryAssaultRifles, Text::WeaponCategoryTacticalRifles,
    Text::WeaponCategorySniperRifles, Text::WeaponCategoryMachineGuns, Text::WeaponCategoryLaunchers,
    Text::WeaponCategoryExplosives, Text::WeaponCategorySpecial, Text::WeaponCategoryMelee,
    Text::WeaponCategorySports, Text::WeaponCategoryEquipment,
};
constexpr int weapon_explosive_category = 9;
// ImGui drag-and-drop payload type for reordering saved locations (at most 32 characters).
constexpr char kLocationDragPayload[] = "gta6master.saved_location";
// hotkeys.hpp spells the virtual-key codes out so it builds without Windows.h.
static_assert(hotkeys::kInsert == VK_INSERT && hotkeys::kHome == VK_HOME && hotkeys::kEnd == VK_END &&
    hotkeys::kDelete == VK_DELETE && hotkeys::kPageUp == VK_PRIOR && hotkeys::kPageDown == VK_NEXT &&
    hotkeys::kNumpad0 == VK_NUMPAD0 && hotkeys::kF5 == VK_F5 && hotkeys::kF10 == VK_F10);
using hotkeys::HotkeyAction;
// Settings tab labels, indexed by HotkeyAction. Action hotkeys are named "<option name> key".
constexpr Text hotkey_labels[]{Text::MenuHotkeyPrimary, Text::MenuHotkeySecondary, Text::WaypointHotkey,
    Text::GameSpeedHotkey, Text::ClearWantedHotkey, Text::BringSecondCharacterHotkey,
    Text::CopyCoordinatesHotkey, Text::GoToCoordinatesHotkey};
static_assert(std::size(hotkey_labels) == hotkeys::kActionCount);

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(size - 1));
    return result;
}

std::wstring wide_text(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

// On/off options that can be starred as favorites and switched on at startup.
// The id is persisted in the registry; never rename an existing id.
enum class Option {
    GodMode, KeepVitals, DisableSpecialAbility, OneShotKill, TeleportGun, AutoWalk, DrunkEffect,
    FirstPerson, InfiniteFocus, FastRun, NoGravity, EntityNoGravity, NoRagdoll, Invisible,
    InfiniteBreath, Noclip, AutoHeal, NoDamage, FreezePosition, NoCollision, OnlyPlayerDamage,
    InfiniteStamina, NeverWanted, DisableWantedSystem, EveryoneIgnore, PoliceIgnore,
    AutoRepair, InfiniteFuel, AutoUpright, VehicleNoGravity, VehicleInvisible, BulletproofTyres,
    VehicleInvincible, Nitro, InfiniteAmmoAllWeapons, KeepWeaponsOnDeath, AutoRefillAmmo,
    InfiniteAmmoClip, InfiniteAmmo, AutoWaypoint, FollowSystemClock, ClockPause, RandomPedsFlee,
    NoRandomPolice, NoRandomTrains, NoRandomBoats, PauseGame, Blackout, GameSpeed,
    DisableStrengthDecay, DisableCardioDecay, DisableHunger, DisableTiredness,
    DisableStrengthCooldown, DisableCardioCooldown,
    CheatsKeepSavingAndProgress, CheatsUnlockBeforeStoryEnd, CheatsUnlockAll, Count
};

struct OptionSpec {
    Option option;
    const char* id;
    Text label;
    bool (*available)();
    bool (*enabled)();
    bool (*set)(bool);
};

namespace gf = game_features;
namespace tf = trainer_features;
namespace wf = world_features;
using tf::Toggle;
using gf::PlayerPolicy;
using wf::RandomWorldFeature;

#define TRAINER_TOGGLE(option, id, label, toggle) \
    {option, id, label, [] { return tf::available(toggle); }, [] { return tf::enabled(toggle); }, \
        [](bool value) { return tf::set_enabled(toggle, value); }}
#define POLICY_TOGGLE(option, id, label, policy) \
    {option, id, label, [] { return gf::player_policy_available(policy); }, \
        [] { return gf::player_policy_enabled(policy); }, \
        [](bool value) { return gf::set_player_policy_enabled(policy, value); }}
#define RANDOM_WORLD_TOGGLE(option, id, label, feature) \
    {option, id, label, [] { return wf::random_world_feature_available(feature); }, \
        [] { return wf::random_world_feature_enabled(feature); }, \
        [](bool value) { return wf::set_random_world_feature_enabled(feature, value); }}

constexpr OptionSpec option_specs[]{
    {Option::GodMode, "god_mode", Text::GodMode, [] { return gf::invincibility_available(); },
        [] { return gf::invincibility_enabled(); },
        [](bool value) { return value == gf::invincibility_enabled() || gf::toggle_invincibility(); }},
    {Option::KeepVitals, "keep_vitals", Text::KeepVitalsFull, [] { return gf::keep_vitals_available(); },
        [] { return gf::keep_vitals_enabled(); }, [](bool value) { return gf::set_keep_vitals_enabled(value); }},
    {Option::DisableSpecialAbility, "disable_special_ability", Text::DisableSpecialAbility,
        [] { return gf::special_ability_disable_available(); }, [] { return gf::special_ability_disabled(); },
        [](bool value) { return gf::set_special_ability_disabled(value); }},
    {Option::OneShotKill, "one_shot_kill", Text::OneShotKill,
        [] { return gf::shooting_modifiers_available() || gf::one_shot_kill_enabled(); },
        [] { return gf::one_shot_kill_enabled(); }, [](bool value) { return gf::set_one_shot_kill_enabled(value); }},
    {Option::TeleportGun, "teleport_gun", Text::TeleportGun,
        [] { return gf::shooting_modifiers_available() || gf::teleport_gun_enabled(); },
        [] { return gf::teleport_gun_enabled(); }, [](bool value) { return gf::set_teleport_gun_enabled(value); }},
    {Option::AutoWalk, "auto_walk", Text::AutoWalk, [] { return gf::auto_walk_available(); },
        [] { return gf::auto_walk_enabled(); }, [](bool value) { return gf::set_auto_walk_enabled(value); }},
    {Option::DrunkEffect, "drunk_effect", Text::DrunkEffect, [] { return gf::drunk_effect_available(); },
        [] { return gf::drunk_effect_enabled(); }, [](bool value) { return gf::set_drunk_effect_enabled(value); }},
    {Option::FirstPerson, "first_person", Text::FirstPersonCamera, [] { return gf::first_person_available(); },
        [] { return gf::first_person_enabled(); }, [](bool value) { return gf::set_first_person_enabled(value); }},
    {Option::InfiniteFocus, "infinite_focus", Text::InfiniteFocus,
        [] { return native_invoker::ready() && focus_lock::available(); }, [] { return focus_lock::enabled(); },
        [](bool value) {
            if (focus_lock::set_enabled(value)) return true;
            gf::report_status(Text::InfiniteFocusFailed);
            return false;
        }},
    {Option::FastRun, "fast_run", Text::FastRun,
        [] { return gf::move_rate_available() && !gf::fast_run_pending(); },
        [] { return gf::fast_run_enabled(); }, [](bool value) { return gf::set_fast_run_enabled(value); }},
    {Option::NoGravity, "no_gravity", Text::NoGravity,
        [] { return gf::no_gravity_available() && !gf::no_gravity_pending(); },
        [] { return gf::no_gravity_enabled(); }, [](bool value) { return gf::set_no_gravity_enabled(value); }},
    TRAINER_TOGGLE(Option::EntityNoGravity, "entity_no_gravity", Text::EntityNoGravity, Toggle::EntityGravity),
    TRAINER_TOGGLE(Option::NoRagdoll, "no_ragdoll", Text::NoRagdoll, Toggle::NoRagdoll),
    TRAINER_TOGGLE(Option::Invisible, "invisible", Text::Invisible, Toggle::Invisible),
    TRAINER_TOGGLE(Option::InfiniteBreath, "infinite_breath", Text::InfiniteBreath, Toggle::InfiniteBreath),
    TRAINER_TOGGLE(Option::Noclip, "noclip", Text::Noclip, Toggle::Noclip),
    TRAINER_TOGGLE(Option::AutoHeal, "auto_heal", Text::AutoHeal, Toggle::AutoHeal),
    TRAINER_TOGGLE(Option::NoDamage, "no_damage", Text::NoDamage, Toggle::NoDamage),
    TRAINER_TOGGLE(Option::FreezePosition, "freeze_position", Text::FreezePosition, Toggle::FreezePosition),
    TRAINER_TOGGLE(Option::NoCollision, "no_collision", Text::NoCollision, Toggle::NoCollision),
    TRAINER_TOGGLE(Option::OnlyPlayerDamage, "only_player_damage", Text::OnlyPlayerDamage, Toggle::OnlyPlayerDamage),
    {Option::InfiniteStamina, "infinite_stamina", Text::InfiniteStamina, [] { return gf::stamina_available(); },
        [] { return gf::infinite_stamina_enabled(); }, [](bool value) { return gf::set_infinite_stamina(value); }},
    {Option::NeverWanted, "never_wanted", Text::EnableNeverWanted,
        [] { return gf::never_wanted_available() && !gf::never_wanted_pending(); },
        [] { return gf::never_wanted_enabled(); },
        [](bool value) { return value == gf::never_wanted_enabled() || gf::toggle_never_wanted(); }},
    POLICY_TOGGLE(Option::DisableWantedSystem, "disable_wanted_system", Text::DisableWantedSystem,
        PlayerPolicy::DisableWanted),
    POLICY_TOGGLE(Option::EveryoneIgnore, "everyone_ignore", Text::EveryoneIgnorePlayer, PlayerPolicy::EveryoneIgnore),
    POLICY_TOGGLE(Option::PoliceIgnore, "police_ignore", Text::PoliceIgnorePlayer, PlayerPolicy::PoliceIgnore),
    TRAINER_TOGGLE(Option::AutoRepair, "auto_repair", Text::AutoRepair, Toggle::AutoRepair),
    {Option::InfiniteFuel, "infinite_fuel", Text::InfiniteFuel,
        [] { return gf::vehicle_controls_available() &&
            (gf::infinite_fuel_available() || gf::infinite_fuel_enabled()); },
        [] { return gf::infinite_fuel_enabled(); }, [](bool value) { return gf::set_infinite_fuel_enabled(value); }},
    {Option::AutoUpright, "auto_upright", Text::AutoUprightVehicle,
        [] { return gf::vehicle_controls_available() &&
            (gf::auto_upright_available() || gf::auto_upright_enabled()); },
        [] { return gf::auto_upright_enabled(); }, [](bool value) { return gf::set_auto_upright_enabled(value); }},
    {Option::VehicleNoGravity, "vehicle_no_gravity", Text::VehicleNoGravity,
        [] { return gf::vehicle_no_gravity_available() && !gf::vehicle_no_gravity_pending(); },
        [] { return gf::vehicle_no_gravity_enabled(); },
        [](bool value) { return gf::set_vehicle_no_gravity_enabled(value); }},
    TRAINER_TOGGLE(Option::VehicleInvisible, "vehicle_invisible", Text::VehicleInvisible, Toggle::VehicleInvisible),
    TRAINER_TOGGLE(Option::BulletproofTyres, "bulletproof_tyres", Text::BulletproofTyres, Toggle::BulletproofTyres),
    TRAINER_TOGGLE(Option::VehicleInvincible, "vehicle_invincible", Text::VehicleInvincibility,
        Toggle::VehicleInvincible),
    TRAINER_TOGGLE(Option::Nitro, "nitro", Text::Nitro, Toggle::Nitro),
    {Option::InfiniteAmmoAllWeapons, "infinite_ammo_all", Text::InfiniteAmmoAllWeapons,
        [] { return gf::all_weapons_ammo_available(); }, [] { return gf::all_weapons_ammo_enabled(); },
        [](bool value) { return gf::set_all_weapons_ammo_enabled(value); }},
    {Option::KeepWeaponsOnDeath, "keep_weapons_on_death", Text::KeepWeaponsOnDeath,
        [] { return gf::keep_weapons_on_death_available(); }, [] { return gf::keep_weapons_on_death_enabled(); },
        [](bool value) { return gf::set_keep_weapons_on_death_enabled(value); }},
    {Option::AutoRefillAmmo, "auto_refill_ammo", Text::AutoRefillAmmo, [] { return gf::auto_refill_available(); },
        [] { return gf::auto_refill_enabled(); }, [](bool value) { return gf::set_auto_refill_enabled(value); }},
    {Option::InfiniteAmmoClip, "infinite_ammo_clip", Text::InfiniteAmmoClip,
        [] { return gf::infinite_ammo_available(); }, [] { return gf::infinite_ammo_enabled(); },
        [](bool value) { return gf::set_infinite_ammo(value); }},
    {Option::InfiniteAmmo, "infinite_ammo", Text::InfiniteAmmo, [] { return gf::reference_infinite_ammo_available(); },
        [] { return gf::reference_infinite_ammo_enabled(); },
        [](bool value) { return gf::set_reference_infinite_ammo_enabled(value); }},
    {Option::AutoWaypoint, "auto_waypoint", Text::AutoWaypoint,
        [] { return gf::waypoint_teleport_available() || gf::auto_waypoint_enabled(); },
        [] { return gf::auto_waypoint_enabled(); }, [](bool value) { return gf::set_auto_waypoint_enabled(value); }},
    {Option::FollowSystemClock, "follow_system_clock", Text::FollowSystemClock, [] { return wf::clock_available(); },
        [] { return wf::clock_sync_enabled(); }, [](bool value) { return wf::set_clock_sync_enabled(value); }},
    {Option::ClockPause, "clock_pause", Text::ClockPause, [] { return wf::clock_pause_available(); },
        [] { return wf::clock_pause_enabled(); }, [](bool value) { return wf::set_clock_paused(value); }},
    {Option::RandomPedsFlee, "random_peds_flee", Text::RandomPedsFlee, [] { return gf::random_peds_flee_available(); },
        [] { return gf::random_peds_flee_enabled(); }, [](bool value) { return gf::set_random_peds_flee_enabled(value); }},
    RANDOM_WORLD_TOGGLE(Option::NoRandomPolice, "no_random_police", Text::NoRandomPolice, RandomWorldFeature::Police),
    RANDOM_WORLD_TOGGLE(Option::NoRandomTrains, "no_random_trains", Text::NoRandomTrains, RandomWorldFeature::Trains),
    RANDOM_WORLD_TOGGLE(Option::NoRandomBoats, "no_random_boats", Text::NoRandomBoats, RandomWorldFeature::Boats),
    {Option::PauseGame, "pause_game", Text::PauseGame, [] { return wf::game_pause_available(); },
        [] { return wf::game_paused(); }, [](bool value) { return wf::set_game_paused(value); }},
    {Option::Blackout, "blackout", Text::Blackout, [] { return wf::far_lights_available(); },
        [] { return wf::far_lights_disabled(); }, [](bool value) { return wf::set_far_lights_disabled(value); }},
    {Option::GameSpeed, "game_speed", Text::GameSpeedEnabled, [] { return wf::time_scale_available(); },
        [] { return wf::time_scale_enabled(); }, [](bool value) { return wf::set_time_scale_enabled(value); }},
    {Option::DisableStrengthDecay, "disable_strength_decay", Text::FitnessDisableStrengthDecay,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableStrengthDecay); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableStrengthDecay, value); }},
    {Option::DisableCardioDecay, "disable_cardio_decay", Text::FitnessDisableCardioDecay,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableCardioDecay); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableCardioDecay, value); }},
    {Option::DisableHunger, "disable_hunger", Text::FitnessDisableHunger,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableHunger); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableHunger, value); }},
    {Option::DisableTiredness, "disable_tiredness", Text::FitnessDisableTiredness,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableTiredness); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableTiredness, value); }},
    {Option::DisableStrengthCooldown, "disable_strength_cooldown", Text::FitnessDisableStrengthCooldown,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableStrengthCooldown); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableStrengthCooldown, value); }},
    {Option::DisableCardioCooldown, "disable_cardio_cooldown", Text::FitnessDisableCardioCooldown,
        fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableCardioCooldown); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableCardioCooldown, value); }},
    {Option::CheatsKeepSavingAndProgress, "cheats_keep_saving_and_progress", Text::CheatsKeepSavingAndProgress,
        cheat_features::available,
        [] { return cheat_features::toggle_enabled(cheat_features::Toggle::KeepSavingAndProgress); },
        [](bool value) { return cheat_features::set_toggle(cheat_features::Toggle::KeepSavingAndProgress, value); }},
    {Option::CheatsUnlockBeforeStoryEnd, "cheats_unlock_before_story_end", Text::CheatsUnlockBeforeStoryEnd,
        cheat_features::available,
        [] { return cheat_features::toggle_enabled(cheat_features::Toggle::UnlockBeforeStoryEnd); },
        [](bool value) { return cheat_features::set_toggle(cheat_features::Toggle::UnlockBeforeStoryEnd, value); }},
    {Option::CheatsUnlockAll, "cheats_unlock_all", Text::CheatsUnlockAll,
        cheat_features::available,
        [] { return cheat_features::toggle_enabled(cheat_features::Toggle::UnlockAll); },
        [](bool value) { return cheat_features::set_toggle(cheat_features::Toggle::UnlockAll, value); }},
};

#undef TRAINER_TOGGLE
#undef POLICY_TOGGLE
#undef RANDOM_WORLD_TOGGLE

constexpr bool option_specs_ordered() {
    if (std::size(option_specs) != static_cast<std::size_t>(Option::Count)) return false;
    for (std::size_t i = 0; i < std::size(option_specs); ++i)
        if (static_cast<std::size_t>(option_specs[i].option) != i) return false;
    return true;
}
static_assert(option_specs_ordered(), "option_specs must list every Option in enum order");

// Favorites that "Turn on favorite options on startup" never switches on.
// They stay in the Favorites list and can still be switched by hand.
// To exempt another option, add it here.
constexpr Option autostart_excluded_options[]{
    Option::GameSpeed,
};

constexpr bool autostart_allowed(Option option) {
    return std::find(std::begin(autostart_excluded_options), std::end(autostart_excluded_options), option) ==
        std::end(autostart_excluded_options);
}
static_assert(!autostart_allowed(Option::GameSpeed));

// Menu tabs in display order. Search results and jumps refer to tabs by this value.
enum class MenuTab { Favorites, Player, Attributes, Vehicle, Weapons, Map, World, Session, Logs, Scripts, Settings, Count };

constexpr Text menu_tab_labels[]{Text::FavoritesTab, Text::PlayerTab, Text::AttributesTab, Text::VehicleTab,
    Text::WeaponsTab, Text::MapTab, Text::WorldTab, Text::SessionTab, Text::LogsTab, Text::ScriptsTab,
    Text::SettingsTab};
static_assert(std::size(menu_tab_labels) == static_cast<std::size_t>(MenuTab::Count));

// Tabs the search indexes, in result order. Favorites comes last so options keep their own tab;
// Session and Logs have no controls.
constexpr MenuTab searchable_tabs[]{MenuTab::Player, MenuTab::Attributes, MenuTab::Vehicle, MenuTab::Weapons,
    MenuTab::Map, MenuTab::World, MenuTab::Scripts, MenuTab::Settings, MenuTab::Favorites};

constexpr std::size_t recent_search_limit = 8;

// A searchable control, recorded from the drawn tabs.
struct SearchEntry {
    MenuTab tab{};
    std::string label;
    std::string section;
    std::optional<Option> option{}; // Shown as a live checkbox in the results.
    std::string haystack{};         // Normalized label forms, one per line.
};

const OptionSpec& option_spec(Option option) {
    return option_specs[static_cast<std::size_t>(option)];
}

std::optional<Option> option_from_id(std::string_view id) {
    for (const auto& spec : option_specs)
        if (id == spec.id) return spec.option;
    return std::nullopt;
}

// The favorite option whose checkbox shows this text, if any.
std::optional<Option> option_from_label(Text label) {
    for (std::size_t i = 0; i < static_cast<std::size_t>(Option::Count); ++i)
        if (option_specs[i].label == label) return static_cast<Option>(i);
    return std::nullopt;
}

// Draws a clickable star; filled when the option is a favorite. Returns true when clicked.
bool favorite_star(bool favorite, const char* tooltip) {
    const float size = ImGui::GetFrameHeight();
    const bool clicked = ImGui::InvisibleButton("##favorite", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetTooltip("%s", tooltip);
    const auto min = ImGui::GetItemRectMin();
    const ImVec2 center(min.x + size * 0.5f, min.y + size * 0.5f);
    const float outer = size * 0.36f;
    const float inner = outer * 0.42f;
    ImVec2 points[10];
    for (int i = 0; i < 10; ++i) {
        const float angle = -1.5707963f + static_cast<float>(i) * 0.6283185f;
        const float radius = (i % 2 == 0) ? outer : inner;
        points[i] = ImVec2(center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius);
    }
    auto* draw = ImGui::GetWindowDrawList();
    if (favorite) {
        const ImU32 fill = ImGui::GetColorU32(hovered ? ImVec4(1.0f, 0.86f, 0.42f, 1.0f)
                                                      : ImVec4(0.96f, 0.76f, 0.26f, 1.0f));
        const ImVec2 pentagon[]{points[1], points[3], points[5], points[7], points[9]};
        draw->AddConvexPolyFilled(pentagon, 5, fill);
        for (int i = 0; i < 10; i += 2)
            draw->AddTriangleFilled(points[(i + 9) % 10], points[i], points[i + 1], fill);
    } else {
        const ImU32 line = ImGui::GetColorU32(hovered ? ImVec4(0.96f, 0.76f, 0.26f, 1.0f)
                                                      : ImVec4(0.40f, 0.46f, 0.54f, 1.0f));
        draw->AddPolyline(points, 10, line, ImDrawFlags_Closed, 1.3f);
    }
    return clicked;
}

#if defined(GTA6MASTER_TESTING)
std::atomic<bool> test_visibility_override{};
#endif

// Client rectangle of the menu's X button. The header strip is a drag area (HTCAPTION),
// so the button has to be excluded or it never receives the click.
RECT close_button_rect{};
RECT search_box_rect{};

LRESULT CALLBACK menu_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
#if defined(GTA6MASTER_TESTING)
    // Let the desktop smoke test toggle visibility without stealing the user's focus.
    if (message == WM_APP + 1) {
        const bool visible = !test_visibility_override.load();
        test_visibility_override.store(visible);
        ShowWindow(window, visible ? SW_SHOW : SW_HIDE);
        lua_scripts::emit_event(visible ? "menu.open" : "menu.close");
        return 0;
    }
#endif
    if (message == WM_NCHITTEST && GetPropW(window, L"gta6master.speedometer.overlay"))
        return HTTRANSPARENT;
    if (message == WM_NCHITTEST) {
        const LRESULT hit = DefWindowProcW(window, message, wparam, lparam);
        if (hit != HTCLIENT) return hit;
        POINT point{
            static_cast<short>(LOWORD(lparam)),
            static_cast<short>(HIWORD(lparam)),
        };
        if (!ScreenToClient(window, &point)) return hit;
        if (PtInRect(&close_button_rect, point) || PtInRect(&search_box_rect, point)) return hit;
        const int drag_height = MulDiv(48, static_cast<int>(GetDpiForWindow(window)),
            USER_DEFAULT_SCREEN_DPI);
        if (point.y >= 0 && point.y < drag_height) return HTCAPTION;
        return hit;
    }
    if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_KEYMENU) return 0;
    if (message == WM_CLOSE) {
        ShowWindow(window, SW_HIDE);
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
        return 1;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

class Menu {
public:
    explicit Menu(HINSTANCE instance) : instance_(instance) {}
    ~Menu() {
        trainer_features::set_menu_window(nullptr);
        if (dx11_ready_) ImGui_ImplDX11_Shutdown();
        if (win32_ready_) ImGui_ImplWin32_Shutdown();
        if (context_) ImGui::DestroyContext(context_);
        if (device_context_) device_context_->ClearState();
        if (window_) DestroyWindow(window_);
        if (class_registered_) UnregisterClassW(gta6master_window_class, instance_);
    }

    HWND window() const { return window_; }

    bool initialize(HWND game) {
        WNDCLASSW cls{};
        cls.lpfnWndProc = menu_proc;
        cls.hInstance = instance_;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = gta6master_window_class;
        class_registered_ = RegisterClassW(&cls) != 0;
        if (!class_registered_) return false;

        dpi_scale_ = static_cast<float>(GetDpiForWindow(game)) / USER_DEFAULT_SCREEN_DPI;
        if (dpi_scale_ <= 0) dpi_scale_ = 1.0f;
        width_ = std::min(static_cast<int>(840 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CXSCREEN) * 0.72f));
        height_ = std::min(static_cast<int>(780 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CYSCREEN) * 0.84f));
        load_preferences();
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW, gta6master_window_class,
            i18n::wide(language_, Text::AppTitle),
            WS_POPUP, 0, 0, width_, height_, game, nullptr, instance_, nullptr);
        if (!window_) return false;

        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window_;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        HRESULT result = create_device(D3D_DRIVER_TYPE_HARDWARE, desc);
        if (FAILED(result)) result = create_device(D3D_DRIVER_TYPE_WARP, desc);
        if (FAILED(result)) return false;

        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width_;
        buffer_height_ = height_;
        ComPtr<IDXGIFactory> factory;
        if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(&factory)))) {
            factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }

        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        menu_search::install(context_);
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        std::wstring windows_directory(MAX_PATH, L'\0');
        const UINT windows_directory_length = GetWindowsDirectoryW(
            windows_directory.data(), static_cast<UINT>(windows_directory.size()));
        if (windows_directory_length > 0 && windows_directory_length < windows_directory.size()) {
            windows_directory.resize(windows_directory_length);
            // ImGui 1.92 looks glyphs up in each merged source in order, so the first font sets the
            // look and later ones only fill in missing scripts. Japanese prefers a Japanese font
            // first, because Chinese fonts draw shared kanji with Chinese glyph shapes.
            const auto load_first = [&](std::initializer_list<const wchar_t*> files) {
                for (const auto* file : files) {
                    ImFontConfig font_config{};
                    font_config.Flags |= ImFontFlags_NoLoadError;
                    font_config.MergeMode = !io.Fonts->Sources.empty();
                    const auto font_path = utf8(windows_directory + L"\\Fonts\\" + file);
                    if (io.Fonts->AddFontFromFileTTF(font_path.c_str(), 16.0f, &font_config)) {
                        gta6master_log::write("Loaded menu font: " + utf8(file));
                        return true;
                    }
                }
                return false;
            };
            const bool japanese_first = i18n::resolve(i18n::load_preference()) == i18n::Language::Japanese;
            if (japanese_first) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            chinese_font_available_ = load_first({L"msyh.ttc", L"simsun.ttc"});
            if (!japanese_first) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            arabic_font_available_ = load_first({L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf"});
        }
        if (io.Fonts->Sources.empty()) {
            gta6master_log::write("No system menu font was found. ImGui will use its default font and English labels.");
        }
        refresh_language();
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.FontScaleDpi = dpi_scale_;
        style.FontSizeBase = 16.0f;
        style.WindowPadding = ImVec2(20, 16);
        style.ItemSpacing = ImVec2(10, 9);
        style.ItemInnerSpacing = ImVec2(8, 6);
        style.FramePadding = ImVec2(11, 7);
        style.IndentSpacing = 18;
        style.ScrollbarSize = 12;
        style.GrabMinSize = 12;
        style.FrameRounding = 6;
        style.WindowRounding = 12;
        style.ChildRounding = 8;
        style.PopupRounding = 7;
        style.ScrollbarRounding = 8;
        style.GrabRounding = 6;
        style.TabRounding = 6;
        style.WindowBorderSize = 1;
        style.ChildBorderSize = 1;
        style.FrameBorderSize = 0;
        style.Colors[ImGuiCol_Text] = ImVec4(0.91f, 0.94f, 0.98f, 1.0f);
        style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.54f, 0.63f, 1.0f);
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.067f, 0.086f, 1.0f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.071f, 0.086f, 0.110f, 1.0f);
        style.Colors[ImGuiCol_PopupBg] = ImVec4(0.086f, 0.102f, 0.129f, 0.98f);
        style.Colors[ImGuiCol_Border] = ImVec4(0.17f, 0.21f, 0.27f, 0.75f);
        style.Colors[ImGuiCol_Separator] = ImVec4(0.18f, 0.23f, 0.30f, 0.85f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.14f, 0.18f, 1.0f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.20f, 0.26f, 1.0f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.17f, 0.24f, 0.31f, 1.0f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.12f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.17f, 0.27f, 0.35f, 1.0f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.34f, 0.42f, 1.0f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.11f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.17f, 0.29f, 0.36f, 1.0f);
        style.Colors[ImGuiCol_Tab] = ImVec4(0.08f, 0.11f, 0.15f, 1.0f);
        style.Colors[ImGuiCol_TabHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_TabSelected] = ImVec4(0.13f, 0.22f, 0.29f, 1.0f);
        style.Colors[ImGuiCol_TabDimmed] = ImVec4(0.07f, 0.09f, 0.12f, 1.0f);
        style.Colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.10f, 0.16f, 0.21f, 1.0f);
        style.Colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.28f, 0.77f, 0.82f, 1.0f);
        style.Colors[ImGuiCol_CheckMark] = ImVec4(0.31f, 0.82f, 0.84f, 1.0f);
        style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.28f, 0.68f, 0.75f, 1.0f);
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.42f, 0.83f, 0.86f, 1.0f);
        style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.28f, 0.77f, 0.82f, 0.8f);
        style.ScaleAllSizes(dpi_scale_);
        win32_ready_ = ImGui_ImplWin32_Init(window_);
        dx11_ready_ = win32_ready_ && ImGui_ImplDX11_Init(device_.Get(), device_context_.Get());
        return dx11_ready_;
    }

    void run(HWND game, HANDLE stop) {
        // Held state of each hotkey on the previous pass, so a press fires once.
        std::array<bool, hotkeys::kActionCount> previous_down{};
        for (std::size_t i = 0; i < hotkeys::kActionCount; ++i) previous_down[i] = key_down(hotkeys_[i]);
        bool previous_escape = false;
        while (true) {
            const bool visible = IsWindowVisible(window_) != FALSE;
            const auto timeout = visible ? 12u : 30u;
            const DWORD wait = MsgWaitForMultipleObjects(1, &stop, FALSE, timeout, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED || !IsWindow(game)) break;
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) return;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            // Infinite Focus switched by a Lua script: the hook belongs to this thread.
            if (!focus_lock::apply_request()) game_features::report_status(Text::InfiniteFocusFailed);
            // Game speeds above 1x: the frame timer hook also belongs to this thread.
            if (!world_features::sync_time_scale_hook()) game_features::report_status(Text::GameSpeedFastFailed);
            // Fitness gain multipliers: the GetSkillTuning hook also belongs to this thread.
            if (!fitness_features::apply_hook_request()) game_features::report_status(Text::FitnessMultiplierFailed);
            // Built-in Cheats unlock hook also belongs to this thread.
            cheat_features::apply_hook_request();
            apply_autostart();
            poll_coordinate_copy();
            const auto foreground = GetForegroundWindow();
            std::array<bool, hotkeys::kActionCount> pressed{};
            for (std::size_t i = 0; i < hotkeys::kActionCount; ++i) {
                const bool down = key_down(hotkeys_[i]);
                pressed[i] = down && !previous_down[i];
                previous_down[i] = down;
            }
            const bool escape = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            const bool menu_pressed = pressed[static_cast<std::size_t>(HotkeyAction::MenuPrimary)] ||
                pressed[static_cast<std::size_t>(HotkeyAction::MenuSecondary)];
            const bool escape_pressed = escape && !previous_escape;
            previous_escape = escape;

            if (IsWindowVisible(window_) && overlay_active_) {
                if (menu_pressed && foreground == game) {
                    if (pause_game_before_menu(game)) previous_escape = true;
                    open(game);
                } else if (IsIconic(game) || foreground != game) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (IsWindowVisible(window_)) {
#if defined(GTA6MASTER_TESTING)
                const bool test_override = test_visibility_override.load();
#else
                constexpr bool test_override = false;
#endif
                // While a text field has focus, the menu keys (Insert, Home, End, Delete...) edit
                // the text instead of closing the menu. Esc still clears or closes.
                const bool typing = foreground == window_ && ImGui::GetIO().WantTextInput;
                // Esc clears an active search before it closes the menu.
                if (escape_pressed && foreground == window_ && consume_search_escape()) {
                    if (FAILED(draw())) break;
                } else if ((menu_pressed && !typing && (foreground == window_ || foreground == game)) ||
                    (escape_pressed && foreground == window_) || close_requested_) {
                    close_requested_ = false;
                    close(game);
                } else if (!test_override &&
                           (IsIconic(game) || (foreground != window_ && foreground != game))) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (foreground == game && !IsIconic(game)) {
                if (overlay_enabled_ && overlay_active_) {
                    show_speedometer_overlay(game);
                    if (FAILED(draw())) break;
                } else if (menu_pressed) {
                    if (pause_game_before_menu(game)) previous_escape = true;
                    open(game);
                } else {
                    // Action hotkeys fire only while the game is in front and the menu is closed.
                    for (std::size_t i = 0; i < hotkeys::kActionCount; ++i)
                        if (pressed[i]) run_hotkey_action(static_cast<HotkeyAction>(i));
                }
            }
        }
        close(game, false);
    }

private:
    // A key of None (0) is never down.
    static bool key_down(hotkeys::Key key) {
        return key != hotkeys::kNone && (GetAsyncKeyState(static_cast<int>(key)) & 0x8000) != 0;
    }

    // Menu thread, with the game in front and the menu closed. Menu keys are handled in run().
    void run_hotkey_action(HotkeyAction action) {
        switch (action) {
        case HotkeyAction::MenuPrimary:
        case HotkeyAction::MenuSecondary:
        case HotkeyAction::Count:
            break;
        case HotkeyAction::Waypoint:
            game_features::teleport_to_waypoint();
            break;
        case HotkeyAction::GameSpeed: {
            const auto& spec = option_spec(Option::GameSpeed);
            if (!spec.available()) {
                gta6master_log::write("Game speed hotkey: game speed is not available yet.");
                break;
            }
            const bool enable = !spec.enabled();
            gta6master_log::write(std::string("Game speed hotkey: turning game speed ") + (enable ? "on." : "off."));
            spec.set(enable);
            break;
        }
        case HotkeyAction::ClearWanted:
            gta6master_log::write("Clear wanted level hotkey pressed.");
            game_features::clear_wanted_level();
            break;
        case HotkeyAction::BringSecondCharacter:
            gta6master_log::write("Bring second character hotkey pressed.");
            game_features::bring_secondary_player(spawn_distance_);
            break;
        case HotkeyAction::CopyCoordinates:
            if (!game_features::coordinate_teleport_available()) {
                gta6master_log::write("Copy coordinates hotkey: coordinate teleport is not available yet.");
                break;
            }
            if (coordinate_copy_pending_) {
                gta6master_log::write("Copy coordinates hotkey: a coordinate copy is already pending.");
                break;
            }
            gta6master_log::write("Copy coordinates hotkey pressed.");
            request_copy_coordinates();
            break;
        case HotkeyAction::GoToCoordinates:
            poll_coordinate_copy();
            if (!game_features::coordinate_teleport_available()) {
                gta6master_log::write("Go to coordinates hotkey: coordinate teleport is not available yet.");
                break;
            }
            if (coordinate_copy_pending_) {
                gta6master_log::write("Go to coordinates hotkey: waiting for coordinate copy to finish.");
                break;
            }
            gta6master_log::write("Go to coordinates hotkey pressed.");
            game_features::teleport_current_target(coordinate_x_, coordinate_y_, coordinate_z_);
            break;
        }
    }

    void request_copy_coordinates() {
        if (!game_features::coordinate_teleport_available() || coordinate_copy_pending_) return;
        coordinate_copy_pending_ = true;
        coordinate_copy_started_ = GetTickCount64();
        game_features::refresh_current_target_position();
    }

    void poll_coordinate_copy() {
        if (!coordinate_copy_pending_) return;
        if (const auto position = game_features::current_target_position()) {
            coordinate_x_ = position->x;
            coordinate_y_ = position->y;
            coordinate_z_ = position->z;
            coordinate_copy_pending_ = false;
            char msg[128]{};
            std::snprintf(msg, sizeof(msg), "Copied target coordinates: %.1f, %.1f, %.1f.",
                coordinate_x_, coordinate_y_, coordinate_z_);
            gta6master_log::write(msg);
        } else if (GetTickCount64() - coordinate_copy_started_ > 2000) {
            coordinate_copy_pending_ = false;
            gta6master_log::write("Copy target coordinates timed out.");
        }
    }

    // "Pause the game before showing the trainer" is set in the loader's Options menu
    // (HKCU\Software\gta6master\AutoPauseGame). Read on every open so it applies at once.
    static bool auto_pause_enabled() {
        DWORD value{};
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"AutoPauseGame",
                   RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value != 0;
    }

    // Waits until the game has run `frames` script frames, but at least `min_ms` and at most
    // `max_ms`. The runner turns keys into pad input that the game samples once per frame, so a
    // fixed delay can end before the game has seen a key. Without the Native runtime (or when
    // the script thread stalls) this falls back to the time limits.
    static void wait_game_frames(int frames, DWORD min_ms, DWORD max_ms) {
        const auto start = GetTickCount64();
        int seen = 0;
        while (seen < frames && GetTickCount64() - start < max_ms) {
            auto done = std::make_shared<std::atomic<bool>>(false);
            if (!native_invoker::queue([done] { done->store(true, std::memory_order_release); })) break;
            while (!done->load(std::memory_order_acquire) && GetTickCount64() - start < max_ms) Sleep(5);
            if (done->load(std::memory_order_acquire)) ++seen;
        }
        const auto elapsed = GetTickCount64() - start;
        if (elapsed < min_ms) Sleep(static_cast<DWORD>(min_ms - elapsed));
    }

    // Taps Esc in the foreground window (the game). The key stays down until the game has run
    // a few frames, and the caller waits again after the release, because the game reads the
    // pad emulated by the runner on its own frame clock.
    static bool send_escape() {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = VK_ESCAPE;
        input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_ESCAPE, MAPVK_VK_TO_VSC));
        if (SendInput(1, &input, sizeof(input)) != 1) return false;
        wait_game_frames(3, 80, 400);
        input.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &input, sizeof(input));
        return true;
    }

    // Presses Esc in the game so it opens its pause menu, then keeps the game in front until it
    // has run a few frames after the release. If the trainer took focus earlier, the runner
    // stopped passing input to the game before the pause menu opened. Returns true when Esc
    // was sent.
    bool pause_game_before_menu(HWND game) {
        paused_by_menu_ = false;
        if (!auto_pause_enabled() || GetForegroundWindow() != game) return false;
        if (!send_escape()) {
            gta6master_log::write("Auto-pause: could not send Esc to the game.");
            return false;
        }
        wait_game_frames(6, 200, 800);
        paused_by_menu_ = true;
        gta6master_log::write("Auto-pause: sent Esc to the game before showing the menu.");
        return true;
    }

    // Undoes pause_game_before_menu when the menu closes: Esc again once the game has focus.
    void resume_game_after_menu(HWND game) {
        if (!paused_by_menu_) return;
        paused_by_menu_ = false;
        if (!IsWindow(game) || IsIconic(game)) return;
        Sleep(120); // Give the game a moment to take focus.
        if (GetForegroundWindow() != game) {
            gta6master_log::write("Auto-pause: the game is not in front after closing the menu, so it was not resumed.");
            return;
        }
        if (send_escape()) gta6master_log::write("Auto-pause: sent Esc to resume the game after closing the menu.");
        else gta6master_log::write("Auto-pause: could not send Esc to resume the game.");
    }

    // Falls back to English when the language's script has no loaded font. Latin languages also
    // need a system font: the ImGui default font lacks some accented letters (ő, ş and so on).
    void refresh_language() {
        const auto wanted = i18n::resolve(i18n::load_preference());
        bool drawable = !ImGui::GetIO().Fonts->Sources.empty();
        if (wanted == i18n::Language::SimplifiedChinese) drawable = chinese_font_available_;
        else if (wanted == i18n::Language::Japanese) drawable = japanese_font_available_ || chinese_font_available_;
        else if (wanted == i18n::Language::Arabic) drawable = arabic_font_available_;
        language_ = drawable ? wanted : i18n::Language::English;
    }

    void load_preferences() {
        DWORD value{};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedUnit",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 1)
            speed_unit_ = static_cast<int>(value);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedometerOverlay",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            overlay_enabled_ = value != 0;
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"TeleportDisableWaterAvoidance",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            water_avoidance_disabled_ = value != 0;
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"TeleportDisableStreetFinding",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            street_finding_disabled_ = value != 0;
        trainer_features::set_water_avoidance_disabled(water_avoidance_disabled_);
        trainer_features::set_street_finding_disabled(street_finding_disabled_);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"GameSpeed",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 10 && value <= 200)
            world_features::set_time_scale_target(static_cast<float>(value) / 100.0f);

        struct MultPref {
            const wchar_t* name;
            fitness_features::Skill skill;
        };
        constexpr MultPref mult_prefs[]{
            {L"FitnessStrengthMultiplier", fitness_features::Skill::Strength},
            {L"FitnessCardioMultiplier", fitness_features::Skill::Cardio},
            {L"FitnessFocusMultiplier", fitness_features::Skill::Focus},
        };
        for (const auto& pref : mult_prefs) {
            value = 0;
            size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", pref.name,
                    RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
                    fitness_features::valid_multiplier(static_cast<int>(value))) {
                fitness_features::set_multiplier(pref.skill, static_cast<int>(value));
            }
        }

        load_favorites();
        load_recent_searches();
        load_vehicle_lists();
        load_paint_preferences();
        load_hotkeys();
    }

    void load_hotkeys() {
        hotkeys::StoredValues stored{};
        for (std::size_t i = 0; i < hotkeys::kActionCount; ++i) {
            DWORD value{};
            DWORD value_size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", hotkeys::hotkey_specs[i].registry_name,
                    RRF_RT_REG_DWORD, nullptr, &value, &value_size) == ERROR_SUCCESS)
                stored[i] = value;
        }
        hotkeys_ = hotkeys::resolve(stored);
    }

    void save_preference(const wchar_t* name, DWORD value) {
        HKEY key{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, nullptr, 0,
                KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
            return;
        }
        const auto result = RegSetValueExW(key, name, 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
        if (result != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
    }

    // Stored as a percentage (10-200) so the registry value is easy to read.
    void save_game_speed() {
        save_preference(L"GameSpeed", static_cast<DWORD>(std::lround(world_features::time_scale_target() * 100.0f)));
    }

    void load_favorites() {
        favorites_.clear();
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites",
                RRF_RT_REG_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS && size > sizeof(wchar_t)) {
            std::wstring stored(size / sizeof(wchar_t), L'\0');
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites",
                    RRF_RT_REG_SZ, nullptr, stored.data(), &size) == ERROR_SUCCESS) {
                stored.resize(wcsnlen(stored.c_str(), stored.size()));
                const auto ids = utf8(stored);
                std::size_t start = 0;
                while (start <= ids.size()) {
                    const auto end = std::min(ids.find(',', start), ids.size());
                    if (const auto option = option_from_id(std::string_view(ids).substr(start, end - start));
                        option && !is_favorite(*option))
                        favorites_.push_back(*option);
                    start = end + 1;
                }
            }
        }
        DWORD value{};
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"FavoritesAutostart",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            favorites_autostart_ = value != 0;
        if (favorites_autostart_) {
            for (const auto option : favorites_) {
                if (autostart_allowed(option)) autostart_pending_.push_back({option});
                else gta6master_log::write(std::string("Favorites auto-start skips ") + option_spec(option).id +
                    ": this option is never turned on at startup.");
            }
            if (!autostart_pending_.empty())
                gta6master_log::write("Favorites auto-start: " + std::to_string(autostart_pending_.size()) +
                    " option(s) will be turned on when the game is ready.");
        }
    }

    void save_favorites() {
        std::wstring ids;
        for (const auto option : favorites_) {
            if (!ids.empty()) ids += L',';
            for (const char* c = option_spec(option).id; *c; ++c) ids += static_cast<wchar_t>(*c);
        }
        const auto bytes = static_cast<DWORD>((ids.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites", REG_SZ,
                ids.c_str(), bytes) != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference Favorites.");
    }

    // REG_MULTI_SZ, most recent first.
    void load_recent_searches() {
        recent_searches_.clear();
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches",
                RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
            return;
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches",
                RRF_RT_REG_MULTI_SZ, nullptr, stored.data(), &size) != ERROR_SUCCESS)
            return;
        stored.resize(size / sizeof(wchar_t));
        std::size_t start = 0;
        while (start < stored.size() && stored[start] != L'\0' && recent_searches_.size() < recent_search_limit) {
            const auto end = std::min(stored.find(L'\0', start), stored.size());
            recent_searches_.push_back(utf8(stored.substr(start, end - start)));
            start = end + 1;
        }
    }

    void save_recent_searches() {
        std::wstring data;
        for (const auto& entry : recent_searches_) {
            data += wide_text(entry);
            data += L'\0';
        }
        data += L'\0';
        const auto bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches", REG_MULTI_SZ,
                data.c_str(), bytes) != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference RecentSearches.");
    }

    bool is_favorite(Option option) const {
        return std::find(favorites_.begin(), favorites_.end(), option) != favorites_.end();
    }

    void toggle_favorite(Option option) {
        const auto found = std::find(favorites_.begin(), favorites_.end(), option);
        if (found == favorites_.end()) favorites_.push_back(option);
        else favorites_.erase(found);
        save_favorites();
    }

    bool autostart_pending(Option option) const {
        return std::any_of(autostart_pending_.begin(), autostart_pending_.end(),
            [option](const AutostartEntry& entry) { return entry.option == option; });
    }

    // Star + checkbox for a registered on/off option. Returns true when the checkbox was clicked.
    bool option_checkbox(Option option) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& spec = option_spec(option);
        ImGui::PushID(spec.id);
        const bool favorite = is_favorite(option);
        if (favorite_star(favorite, text(favorite ? Text::FavoriteRemove : Text::FavoriteAdd)))
            toggle_favorite(option);
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        bool value = spec.enabled();
        ImGui::BeginDisabled(!spec.available());
        const bool clicked = ImGui::Checkbox(text(spec.label), &value);
        if (clicked) spec.set(value);
        ImGui::EndDisabled();
        ImGui::PopID();
        return clicked;
    }

    // Section header inside a tab. The search shows it next to the controls below it.
    void section(const char* label) {
        ImGui::SeparatorText(label);
        menu_search::set_section(label);
    }

    // Menu thread: switches on favorites one at a time once the Native runtime is ready.
    void apply_autostart() {
        if (autostart_pending_.empty()) return;
        const auto now = GetTickCount64();
        if (!native_invoker::ready()) {
            autostart_ready_since_ = 0;
            return;
        }
        if (!autostart_ready_since_) autostart_ready_since_ = now;
        // Give the runtime a moment to settle after it reports ready.
        if (now - autostart_ready_since_ < 3000 || now < next_autostart_) return;
        next_autostart_ = now + 250;
        if (now - autostart_ready_since_ > 180000) {
            for (const auto& entry : autostart_pending_)
                gta6master_log::write(std::string("Favorites auto-start gave up on ") +
                    option_spec(entry.option).id + ": the option did not become available.");
            autostart_pending_.clear();
            return;
        }
        if (game_features::queue_busy()) return;
        for (auto entry = autostart_pending_.begin(); entry != autostart_pending_.end();) {
            const auto& spec = option_spec(entry->option);
            if (spec.enabled()) {
                gta6master_log::write(std::string("Favorites auto-start turned on ") + spec.id + ".");
                entry = autostart_pending_.erase(entry);
                continue;
            }
            if (entry->attempts >= 5) {
                gta6master_log::write(std::string("Favorites auto-start could not turn on ") + spec.id +
                    " after 5 attempts.");
                entry = autostart_pending_.erase(entry);
                continue;
            }
            if (now < entry->next_try || !spec.available()) {
                ++entry;
                continue;
            }
            ++entry->attempts;
            entry->next_try = now + 2000;
            // Most options go through the single-slot action queue: start one per pass.
            if (spec.set(true)) break;
            ++entry;
        }
    }

    HRESULT create_device(D3D_DRIVER_TYPE driver, const DXGI_SWAP_CHAIN_DESC& desc) {
        return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &desc, swap_chain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, device_context_.ReleaseAndGetAddressOf());
    }

    void open(HWND game) {
        trainer_features::set_menu_window(window_);
        close_requested_ = false;
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        overlay_active_ = false;
        RemovePropW(window_, L"gta6master.speedometer.overlay");
        set_window_interactive(true);
        if (!resize_window(width_, height_)) return;
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto& work = monitor.rcWork;
        const auto x = std::clamp((bounds.left + bounds.right - width_) / 2,
            work.left, std::max(work.left, work.right - width_));
        const auto y = std::clamp((bounds.top + bounds.bottom - height_) / 2,
            work.top, std::max(work.top, work.bottom - height_));
        SetWindowPos(window_, HWND_NOTOPMOST, x, y, width_, height_, SWP_SHOWWINDOW);
        SetForegroundWindow(window_);
        refresh_language();
        if (!was_open) lua_scripts::emit_event("menu.open");
        draw();
    }

    void close(HWND game, bool allow_overlay = true) {
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        if (was_open) lua_scripts::emit_event("menu.close");
        const bool had_focus = GetForegroundWindow() == window_;
        // Closed with Esc: wait (briefly) for the key to be released before the game gets focus
        // back, so the game does not read it as a press of its own.
        if (was_open && had_focus)
            for (int i = 0; i < 50 && (GetAsyncKeyState(VK_ESCAPE) & 0x8000); ++i) Sleep(10);
        if (allow_overlay && overlay_enabled_ && IsWindow(game) && !IsIconic(game)) {
            show_speedometer_overlay(game);
            if (had_focus) SetForegroundWindow(game);
        } else {
            overlay_active_ = false;
            if (had_focus && IsWindow(game)) SetForegroundWindow(game);
            ShowWindow(window_, SW_HIDE);
        }
        if (was_open) resume_game_after_menu(game);
    }

    void set_window_interactive(bool interactive) {
        auto extended_style = static_cast<LONG_PTR>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
        if (interactive) extended_style &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
        else extended_style |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style);
    }

    bool resize_window(int width, int height) {
        if (width == buffer_width_ && height == buffer_height_) return true;
        target_.Reset();
        device_context_->OMSetRenderTargets(0, nullptr, nullptr);
        if (FAILED(swap_chain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                DXGI_FORMAT_UNKNOWN, 0))) return false;
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width;
        buffer_height_ = height;
        return true;
    }

    void show_speedometer_overlay(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        const int overlay_width = static_cast<int>(320 * dpi_scale_);
        const int overlay_height = static_cast<int>(82 * dpi_scale_);
        if (!resize_window(overlay_width, overlay_height)) return;
        overlay_active_ = true;
        SetPropW(window_, L"gta6master.speedometer.overlay", reinterpret_cast<HANDLE>(1));
        set_window_interactive(false);
        const int x = bounds.left + (bounds.right - bounds.left - overlay_width) / 2;
        const int y = bounds.bottom - overlay_height - static_cast<int>(36 * dpi_scale_);
        SetWindowPos(window_, HWND_TOPMOST, x, y, overlay_width, overlay_height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void draw_weapon_acquisition() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponAcquireSection));
        const char* all_categories = text(Text::SpawnAllCategories);
        if (ImGui::BeginCombo(text(Text::WeaponCategory),
                weapon_category_ < 0 ? all_categories : text(weapon_categories[weapon_category_]))) {
            if (ImGui::Selectable(all_categories, weapon_category_ < 0)) weapon_category_ = -1;
            for (int i = 0; i < static_cast<int>(std::size(weapon_categories)); ++i) {
                if (ImGui::Selectable(text(weapon_categories[i]), weapon_category_ == i))
                    weapon_category_ = i;
            }
            ImGui::EndCombo();
        }
        weapon_filter_.Draw(text(Text::WeaponSearch));
        const auto matches = [this](const WeaponPreset& weapon) {
            return (weapon_category_ < 0 || weapon.category == weapon_category_) &&
                weapon_filter_.PassFilter(weapon.name);
        };
        if (selected_weapon_ && !matches(*selected_weapon_)) selected_weapon_ = nullptr;
        if (ImGui::BeginCombo(text(Text::WeaponSelection),
                selected_weapon_ ? selected_weapon_->name : text(Text::WeaponSelectPrompt),
                ImGuiComboFlags_HeightLarge)) {
            bool found = false;
            for (const auto& weapon : weapon_presets) {
                if (!matches(weapon)) continue;
                found = true;
                ImGui::PushID(&weapon);
                if (ImGui::Selectable(weapon.name, selected_weapon_ == &weapon)) selected_weapon_ = &weapon;
                if (selected_weapon_ == &weapon) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            if (!found) ImGui::TextDisabled("%s", text(Text::WeaponNoMatches));
            ImGui::EndCombo();
        }
        const int maximum_ammo = selected_weapon_ && selected_weapon_->category == weapon_explosive_category ? 99 : 999;
        weapon_ammo_amount_ = std::clamp(weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::SliderInt(text(Text::WeaponAmmoAmount), &weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_acquisition_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::AcquireWeapon)) && selected_weapon_)
            game_features::acquire_weapon(selected_weapon_->key,
                static_cast<std::uint32_t>(weapon_ammo_amount_));
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_equip_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::EquipWeapon)) && selected_weapon_)
            game_features::equip_weapon(selected_weapon_->key);
        ImGui::EndDisabled();
    }

    void draw_map() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportQuick));
        const auto now = GetTickCount64();
        if (now >= next_location_load_) {
            location_file_error_ = !saved_locations::load(locations_);
            next_location_load_ = now + 1000;
        }
        ImGui::BeginDisabled(!game_features::waypoint_teleport_available());
        if (ImGui::Button(text(Text::TeleportToWaypoint))) game_features::teleport_to_waypoint();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::teleport_undo_available() || trainer_features::teleport_busy());
        if (ImGui::Button(text(Text::UndoTeleport))) game_features::undo_last_teleport();
        ImGui::EndDisabled();
        if (trainer_features::teleport_busy() && ImGui::Button(text(Text::CancelTeleport)))
            trainer_features::cancel_teleport();
        ImGui::BeginDisabled(!game_features::clear_waypoint_available());
        if (ImGui::Button(text(Text::ClearWaypoint))) game_features::clear_waypoint();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoWaypoint);
        if (ImGui::Checkbox(text(Text::TeleportDisableWaterAvoidance), &water_avoidance_disabled_)) {
            trainer_features::set_water_avoidance_disabled(water_avoidance_disabled_);
            save_preference(L"TeleportDisableWaterAvoidance", water_avoidance_disabled_ ? 1u : 0u);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(Text::TeleportDisableWaterAvoidanceTooltip));
        if (ImGui::Checkbox(text(Text::TeleportDisableStreetFinding), &street_finding_disabled_)) {
            trainer_features::set_street_finding_disabled(street_finding_disabled_);
            save_preference(L"TeleportDisableStreetFinding", street_finding_disabled_ ? 1u : 0u);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(Text::TeleportDisableStreetFindingTooltip));
        section(text(Text::TeleportQuick));
        ImGui::SliderFloat(text(Text::TeleportStep), &teleport_step_, 1.0f, 500.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Forward));
        if (ImGui::Button(text(Text::TeleportForward)))
            game_features::step_current_target(game_features::PositionStep::Forward, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Up));
        if (ImGui::Button(text(Text::TeleportUp)))
            game_features::step_current_target(game_features::PositionStep::Up, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Down));
        if (ImGui::Button(text(Text::TeleportDown)))
            game_features::step_current_target(game_features::PositionStep::Down, teleport_step_);
        ImGui::EndDisabled();
        section(text(Text::TeleportCoordinates));
        ImGui::SliderFloat(text(Text::CoordinateX), &coordinate_x_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateY), &coordinate_y_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateZ), &coordinate_z_, -500.0f, 5000.0f, "%.1f");
        ImGui::BeginDisabled(!game_features::coordinate_teleport_available() || coordinate_copy_pending_);
        if (ImGui::Button(text(Text::CopyTargetCoordinates))) request_copy_coordinates();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ApplyCoordinates)))
            game_features::teleport_current_target(coordinate_x_, coordinate_y_, coordinate_z_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TargetHeading), &target_heading_, 0.0f, 359.0f, "%.0f°");
        ImGui::BeginDisabled(!game_features::set_target_heading_available());
        if (ImGui::Button(text(Text::ApplyTargetHeading)))
            game_features::set_current_target_heading(target_heading_);
        ImGui::EndDisabled();
        section(text(Text::SavedLocations));
        ImGui::InputText(text(Text::LocationName), location_name_, sizeof(location_name_));
        ImGui::BeginDisabled(!game_features::location_controls_available());
        if (ImGui::Button(text(Text::SaveCurrentLocation))) game_features::save_current_location(location_name_);
        ImGui::EndDisabled();
        if (location_file_error_) ImGui::TextWrapped("%s", text(Text::LocationFileFailed));
        std::optional<std::pair<std::string, std::size_t>> pending_move;
        if (ImGui::BeginListBox("##locations", ImVec2(-1, 160 * dpi_scale_))) {
            for (std::size_t index = 0; index < locations_.size(); ++index) {
                const auto& location = locations_[index];
                ImGui::PushID(static_cast<int>(index));
                if (ImGui::Selectable(location.name.c_str(), selected_location_ == location.name)) {
                    selected_location_ = location.name;
                }
                // Drag a row onto another row to move it there. The payload is the name, so a reload
                // of the file while dragging cannot move the wrong entry.
                if (ImGui::BeginDragDropSource()) {
                    selected_location_ = location.name;
                    ImGui::SetDragDropPayload(kLocationDragPayload, location.name.c_str(), location.name.size() + 1);
                    ImGui::TextUnformatted(location.name.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload(kLocationDragPayload);
                        payload && payload->DataSize > 0) {
                        const auto* name = static_cast<const char*>(payload->Data);
                        pending_move.emplace(std::string(name, strnlen(name, payload->DataSize)), index);
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::PopID();
            }
            ImGui::EndListBox();
        }
        if (pending_move) move_saved_location(pending_move->first, pending_move->second);
        if (locations_.size() > 1) ImGui::TextDisabled("%s", text(Text::SavedLocationsReorderHint));
        const auto selected = std::find_if(locations_.begin(), locations_.end(), [this](const auto& location) {
            return location.name == selected_location_;
        });
        const auto selected_index = static_cast<std::size_t>(selected - locations_.begin());
        ImGui::BeginDisabled(selected == locations_.end() || !game_features::location_controls_available());
        if (ImGui::Button(text(Text::TeleportSavedLocation)) && selected != locations_.end()) {
            game_features::teleport_to_location(*selected);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(selected == locations_.end());
        if (ImGui::Button(text(Text::DeleteSavedLocation))) game_features::remove_saved_location(selected_location_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(selected == locations_.end() || selected_index == 0);
        if (ImGui::Button(text(Text::MoveSavedLocationUp)) && selected != locations_.end() && selected_index > 0)
            move_saved_location(selected_location_, selected_index - 1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(selected == locations_.end() || selected_index + 1 >= locations_.size());
        if (ImGui::Button(text(Text::MoveSavedLocationDown)) && selected_index + 1 < locations_.size())
            move_saved_location(selected_location_, selected_index + 1);
        ImGui::EndDisabled();
    }

    // Reorders on the menu thread: it is file work only, and the list updates at once so a drag feels
    // immediate. The file is re-read under its lock before writing, as save() and remove() do.
    void move_saved_location(std::string name, std::size_t index) {
        if (!saved_locations::move_entry(locations_, name, index)) return;
        selected_location_ = name;
        if (saved_locations::move(name, index)) {
            gta6master_log::write("Moved saved location \"" + name + "\" to position " + std::to_string(index + 1) + ".");
            return;
        }
        gta6master_log::write("Could not move saved location \"" + name + "\": the locations file could not be updated.");
        game_features::report_status(Text::LocationFileFailed);
        next_location_load_ = 0;
    }

    void draw_world() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto now = GetTickCount64();
        if (now >= next_world_refresh_) {
            world_features::refresh();
            next_world_refresh_ = now + 500;
        }
        const auto state = world_features::state();
        section(text(Text::ClockControlSection));
        if (state && state->hour >= 0 && state->hour < 24 && state->minute >= 0 && state->minute < 60) {
            ImGui::Text(text(Text::GameClock), state->hour, state->minute);
        }
        ImGui::SliderInt(text(Text::ClockHour), &clock_hour_, 0, 23);
        ImGui::SliderInt(text(Text::ClockMinute), &clock_minute_, 0, 59);
        ImGui::BeginDisabled(!world_features::clock_available());
        if (ImGui::Button(text(Text::ApplyClock))) world_features::set_clock(clock_hour_, clock_minute_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockPlusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 1) % 24, state->minute);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockMinusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 23) % 24, state->minute);
        if (ImGui::BeginCombo(text(Text::ClockPreset), text(clock_preset_keys_[clock_preset_]))) {
            for (int preset = 0; preset < static_cast<int>(std::size(clock_preset_keys_)); ++preset) {
                if (ImGui::Selectable(text(clock_preset_keys_[preset]), clock_preset_ == preset))
                    clock_preset_ = preset;
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button(text(Text::ApplyClockPreset))) {
            static constexpr int preset_times[][2]{{6, 0}, {9, 0}, {12, 0}, {16, 0}, {19, 30}, {0, 0}};
            world_features::set_clock(preset_times[clock_preset_][0], preset_times[clock_preset_][1]);
        }
        bool hold_clock = world_features::clock_hold_enabled();
        if (ImGui::Checkbox(text(Text::ClockHold), &hold_clock))
            world_features::set_clock_hold(hold_clock, clock_hour_, clock_minute_);
        ImGui::EndDisabled();
        option_checkbox(Option::FollowSystemClock);
        option_checkbox(Option::ClockPause);
        section(text(Text::TimeModifiersSection));
        if (state && state->milliseconds_per_game_minute > 0)
            ImGui::Text(text(Text::ClockInterval), state->milliseconds_per_game_minute);
        ImGui::SliderFloat(text(Text::ClockSpeed), &clock_speed_, 0.1f, 30.0f, "%.1fx");
        ImGui::BeginDisabled(!world_features::clock_speed_available());
        if (ImGui::Button(text(Text::ApplyClockSpeed))) world_features::set_clock_speed(clock_speed_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreClockSpeed))) world_features::restore_clock_speed();
        ImGui::EndDisabled();
        section(text(Text::TimeScale));
        option_checkbox(Option::GameSpeed);
        // The slider changes the speed live while the switch is on; Ctrl+click to type a value.
        float game_speed = world_features::time_scale_target();
        if (ImGui::SliderFloat(text(Text::GameSpeedMultiplier), &game_speed, world_features::kMinTimeScale,
                world_features::time_scale_max(), "%.2fx", ImGuiSliderFlags_AlwaysClamp))
            world_features::set_time_scale_target(game_speed);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_game_speed();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::GameSpeedNormal))) {
            world_features::set_time_scale_target(1.0f);
            save_game_speed();
        }
        ImGui::TextWrapped("%s", text(!native_invoker::ready() || world_features::time_scale_max() > 1.0f ?
            Text::GameSpeedHelp : Text::GameSpeedFastUnavailable));
        section(text(Text::WorldDensitySection));
        ImGui::SliderFloat(text(Text::TrafficDensity), &traffic_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Traffic, traffic_density_);
        bool traffic_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Traffic);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Traffic));
        if (ImGui::Checkbox(text(Text::ApplyTrafficDensity), &traffic_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Traffic, traffic_density_enabled);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::PedestrianDensity), &pedestrian_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Pedestrians, pedestrian_density_);
        bool pedestrian_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Pedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Pedestrians));
        if (ImGui::Checkbox(text(Text::ApplyPedestrianDensity), &pedestrian_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Pedestrians, pedestrian_density_enabled);
        ImGui::EndDisabled();
        bool ambient_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::AmbientPedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::AmbientPedestrians));
        if (ImGui::Checkbox(text(Text::ApplyAmbientDensity), &ambient_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::AmbientPedestrians, ambient_density_enabled);
        ImGui::EndDisabled();
        option_checkbox(Option::RandomPedsFlee);
        section(text(Text::RandomWorldSection));
        for (const auto option : {Option::NoRandomPolice, Option::NoRandomTrains, Option::NoRandomBoats})
            option_checkbox(option);
        section(text(Text::WorldWeatherSection));
        if (state && !state->weather_types.empty()) {
            if (std::find(state->weather_types.begin(), state->weather_types.end(), selected_weather_) == state->weather_types.end()) {
                selected_weather_ = state->weather_types.front();
                if (world_features::weather_hold_enabled())
                    world_features::set_weather_hold_enabled(true, selected_weather_);
            }
            const auto label = [&](std::uint32_t hash) {
                char buffer[96]{};
                sprintf_s(buffer, "%s (0x%08X)", text(world_features::weather_name(hash)), hash);
                return std::string(buffer);
            };
            if (ImGui::BeginCombo(text(Text::WeatherType), label(selected_weather_).c_str())) {
                for (const auto hash : state->weather_types) {
                    if (ImGui::Selectable(label(hash).c_str(), selected_weather_ == hash)) {
                        selected_weather_ = hash;
                        if (world_features::weather_hold_enabled())
                            world_features::set_weather_hold_enabled(true, selected_weather_);
                    }
                }
                ImGui::EndCombo();
            }
            bool hold_weather = world_features::weather_hold_enabled();
            ImGui::BeginDisabled(!world_features::weather_hold_available());
            if (ImGui::Checkbox(text(Text::HoldWeather), &hold_weather))
                world_features::set_weather_hold_enabled(hold_weather, selected_weather_);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!world_features::weather_available());
            if (ImGui::Button(text(Text::ApplyWeather))) world_features::set_weather(selected_weather_);
            ImGui::EndDisabled();
        } else {
            ImGui::TextWrapped("%s", text(Text::WeatherUnavailable));
        }
        ImGui::BeginDisabled(!world_features::weather_available());
        if (ImGui::Button(text(Text::RestoreWeather))) world_features::restore_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::random_weather_available());
        if (ImGui::Button(text(Text::RandomWeather))) world_features::set_random_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::clear_weather_override_available());
        if (ImGui::Button(text(Text::ClearWeatherOverride))) world_features::clear_weather_override();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!world_features::wind_direction_available());
        ImGui::SliderFloat(text(Text::WindDirection), &wind_direction_, 0.0f, 6.28f, "%.2f rad");
        if (ImGui::Button(text(Text::ApplyWindDirection))) world_features::set_wind_direction(wind_direction_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::GravityLevel), text(gravity_level_keys_[gravity_level_]))) {
            for (int level = 0; level < static_cast<int>(std::size(gravity_level_keys_)); ++level) {
                if (ImGui::Selectable(text(gravity_level_keys_[level]), gravity_level_ == level))
                    gravity_level_ = level;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!world_features::gravity_level_available());
        if (ImGui::Button(text(Text::ApplyGravityLevel))) world_features::set_gravity_level(gravity_level_);
        ImGui::EndDisabled();
        option_checkbox(Option::PauseGame);
        option_checkbox(Option::Blackout);
        section(text(Text::WorldAreaSection));
        ImGui::SliderFloat(text(Text::WorldAreaRadius), &world_area_radius_, 5.0f, 300.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::world_clear_area_available());
        if (ImGui::Button(text(Text::ClearWorldArea)))
            game_features::clear_area_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_fires_available());
        if (ImGui::Button(text(Text::StopFiresInArea)))
            game_features::stop_fires_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::repair_nearby_vehicles_available());
        if (ImGui::Button(text(Text::RepairNearbyVehicles)))
            game_features::repair_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::launch_nearby_vehicles_available());
        if (ImGui::Button(text(Text::LaunchNearbyVehicles)))
            game_features::launch_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_nearby_vehicles_available());
        if (ImGui::Button(text(Text::ExplodeNearbyVehicles)))
            game_features::explode_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        section(text(Text::EffectsSection));
        ImGui::SliderFloat(text(Text::CameraShakeAmplitude), &camera_shake_amplitude_, 0.0f, 5.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_camera_shake_available());
        if (ImGui::Button(text(Text::ApplyCameraShake))) game_features::set_camera_shake(camera_shake_amplitude_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_camera_shaking_available());
        if (ImGui::Button(text(Text::StopCameraShake))) game_features::stop_camera_shaking();
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TimecycleStrength), &timecycle_strength_, 0.0f, 2.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_timecycle_strength_available());
        if (ImGui::Button(text(Text::ApplyTimecycleStrength)))
            game_features::set_timecycle_strength(timecycle_strength_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::clear_screen_effects_available());
        if (ImGui::Button(text(Text::ClearScreenEffects))) game_features::clear_screen_effects();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::skip_radio_station_available());
        if (ImGui::Button(text(Text::SkipRadioStation))) game_features::skip_radio_station();
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::ExplosionType), &world_explosion_type_, 0, 80);
        ImGui::BeginDisabled(!game_features::create_explosion_ahead_available());
        if (ImGui::Button(text(Text::ExplosionAhead)))
            game_features::create_explosion_ahead(world_explosion_type_);
        ImGui::EndDisabled();
    }

    void draw_player_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        const auto now = GetTickCount64();
        if (now >= next_health_refresh_) {
            game_features::refresh_player_health();
            game_features::refresh_player_wanted_level();
            next_health_refresh_ = now + 500;
        }
        section(text(Text::PlayerHealthSection));
        if (const auto health = game_features::player_health()) {
            ImGui::Text(text(Text::PlayerHealth), health->current, health->maximum);
            if (health->stamina && health->maximum_stamina) {
                ImGui::Text(text(Text::PlayerStamina), *health->stamina, *health->maximum_stamina);
            }
        }
        option_checkbox(Option::GodMode);
        ImGui::BeginDisabled(!game_features::health_available());
        if (ImGui::Button(text(Text::RestoreHealth))) game_features::restore_health();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vitals_available());
        if (ImGui::Button(text(Text::RestoreAllVitals))) game_features::restore_vitals();
        ImGui::EndDisabled();
        option_checkbox(Option::KeepVitals);
        ImGui::SliderInt(text(Text::VitalIndex), &player_vital_index_, 0, 5);
        ImGui::SliderFloat(text(Text::VitalFraction), &player_vital_fraction_, 0.0f, 1.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_player_vital_available());
        if (ImGui::Button(text(Text::ApplyVital)))
            game_features::set_player_vital(player_vital_index_, player_vital_fraction_);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::PlayerMaxHealth), &player_max_health_, 100, 10000);
        ImGui::BeginDisabled(!game_features::set_player_max_health_available());
        if (ImGui::Button(text(Text::ApplyPlayerMaxHealth)))
            game_features::set_player_max_health(player_max_health_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::HealthRechargeMultiplier), &health_recharge_multiplier_, 0.0f, 20.0f, "%.1fx");
        ImGui::BeginDisabled(!game_features::set_health_recharge_multiplier_available());
        if (ImGui::Button(text(Text::ApplyHealthRechargeMultiplier)))
            game_features::set_health_recharge_multiplier(health_recharge_multiplier_);
        ImGui::EndDisabled();
        section(text(Text::PlayerAppearanceSection));
        ImGui::SliderInt(text(Text::PlayerOpacity), &player_opacity_, 0, 255);
        ImGui::BeginDisabled(!game_features::set_player_opacity_available());
        if (ImGui::Button(text(Text::ApplyPlayerOpacity))) game_features::set_player_opacity(player_opacity_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::player_clean_available());
        if (ImGui::Button(text(Text::CleanPlayer))) game_features::clean_player();
        ImGui::EndDisabled();
        section(text(Text::PlayerAbilitiesSection));
        ImGui::BeginDisabled(!game_features::special_ability_activate_available());
        if (ImGui::Button(text(Text::ActivateSpecialAbility))) game_features::activate_special_ability();
        ImGui::EndDisabled();
        for (const auto option : {Option::DisableSpecialAbility, Option::OneShotKill, Option::TeleportGun,
                Option::AutoWalk, Option::DrunkEffect, Option::FirstPerson, Option::InfiniteFocus})
            option_checkbox(option);
        const bool focus_available = native_invoker::ready() && focus_lock::available();
        ImGui::TextWrapped("%s", text(focus_available ? Text::InfiniteFocusHelp : Text::InfiniteFocusUnavailable));
        section(text(Text::PlayerCombatSection));
        ImGui::BeginDisabled(!game_features::launch_upward_available());
        if (ImGui::Button(text(Text::LaunchUpward))) game_features::launch_upward();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::jump_player_available());
        if (ImGui::Button(text(Text::PlayerJump))) game_features::jump_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::suicide_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerSuicide))) game_features::suicide_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerExtinguish))) game_features::extinguish_player();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_accuracy_available());
        if (ImGui::SliderInt(text(Text::PlayerAccuracy), &player_accuracy_, 0, 100))
            game_features::set_player_accuracy(player_accuracy_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_sweat_available());
        if (ImGui::SliderFloat(text(Text::PlayerSweat), &player_sweat_, 0.0f, 100.0f, "%.0f"))
            game_features::set_player_sweat(player_sweat_);
        ImGui::EndDisabled();
        section(text(Text::PlayerMovementSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::MoveRate), &move_rate_, 0.2f, 5.0f, "%.1fx"))
            game_features::set_move_rate_multiplier(move_rate_);
        for (const auto option : {Option::FastRun, Option::NoGravity, Option::EntityNoGravity})
            option_checkbox(option);
        section(text(Text::PlayerProtectionSection));
        ImGui::BeginDisabled(!trainer_features::armour_available());
        if (ImGui::Button(text(Text::RefillArmour))) trainer_features::refill_armour();
        ImGui::EndDisabled();
        for (const auto option : {Option::NoRagdoll, Option::Invisible, Option::InfiniteBreath, Option::Noclip,
                Option::AutoHeal, Option::NoDamage, Option::FreezePosition, Option::NoCollision,
                Option::OnlyPlayerDamage})
            option_checkbox(option);
        if (trainer_features::enabled(trainer_features::Toggle::Noclip)) {
            if (ImGui::SliderFloat(text(Text::NoclipSpeed), &noclip_speed_, 1.0f, 100.0f, "%.1f"))
                trainer_features::set_noclip_speed(noclip_speed_);
            ImGui::TextWrapped("%s", text(Text::NoclipHelp));
        }
        const bool invincible = game_features::invincibility_enabled();
        ImGui::TextUnformatted(text(Text::Invincibility));
        ImGui::TextColored(invincible ? ImVec4(0.38f, 0.88f, 0.56f, 1.0f)
                                      : ImVec4(0.68f, 0.70f, 0.75f, 1.0f),
            "%s", text(invincible ? Text::On : Text::Off));
        ImGui::BeginDisabled(!game_features::invincibility_available());
        if (ImGui::Button(text(invincible ? Text::DisableInvincibility : Text::EnableInvincibility))) {
            game_features::toggle_invincibility();
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InvincibilityHelp));
        section(text(Text::PlayerActionsSection));
        section(text(Text::PedSpawnSection));
        if (trainer_features::ped_spawn_blocked())
            ImGui::TextWrapped("%s", text(Text::PedSpawnFaulted));
        ImGui::BeginDisabled(!trainer_features::spawn_player_clone_available() ||
            trainer_features::ped_spawn_pending() || trainer_features::ped_spawn_blocked());
        if (ImGui::Button(text(Text::PedCloneCurrent))) trainer_features::spawn_player_clone();
        ImGui::EndDisabled();
        ImGui::InputText(text(Text::PedModelName), ped_model_name_, sizeof(ped_model_name_));
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            trainer_features::ped_spawn_pending() || trainer_features::ped_spawn_blocked() ||
            ped_model_name_[0] == '\0');
        if (ImGui::Button(text(Text::PedSpawnButton)))
            trainer_features::spawn_ped(ped_model_name_);
        ImGui::EndDisabled();
        ImGui::Text(text(Text::PedSpawnCount),
            static_cast<unsigned>(trainer_features::spawned_ped_count()));
        ImGui::SameLine();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            (!trainer_features::ped_spawn_pending() && trainer_features::spawned_ped_count() == 0));
        if (ImGui::Button(text(Text::PedSpawnCleanup)))
            trainer_features::delete_spawned_peds();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::PedSpawnHelp));
        ImGui::Spacing();
        ImGui::BeginDisabled(!game_features::stamina_available());
        if (ImGui::Button(text(Text::RestoreStamina))) game_features::restore_stamina();
        ImGui::EndDisabled();
        ImGui::SameLine();
        option_checkbox(Option::InfiniteStamina);
        ImGui::TextWrapped("%s", text(Text::InfiniteStaminaHelp));
        ImGui::BeginDisabled(!game_features::get_unstuck_available());
        if (ImGui::Button(text(Text::GetUnstuck))) game_features::get_unstuck();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::GetUnstuckHelp));
        ImGui::BeginDisabled(!game_features::secondary_player_available());
        if (ImGui::Button(text(Text::BringSecondaryPlayer))) game_features::bring_secondary_player(spawn_distance_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::TeleportToSecondaryPlayer))) game_features::teleport_to_secondary_player();
        ImGui::EndDisabled();
        if (ImGui::CollapsingHeader(text(Text::StaminaModifiers))) {
            ImGui::SliderFloat(text(Text::StaminaDepletion), &stamina_depletion_, 0.0f, 5.0f, "%.2fx");
            ImGui::SliderFloat(text(Text::StaminaRecharge), &stamina_recharge_, 0.0f, 5.0f, "%.2fx");
            ImGui::BeginDisabled(!game_features::stamina_modifiers_available());
            if (ImGui::Button(text(Text::ApplyStaminaModifiers))) {
                game_features::set_stamina_modifiers(stamina_depletion_, stamina_recharge_);
            }
            ImGui::SameLine();
            if (ImGui::Button(text(Text::RestoreStaminaModifiers))) game_features::reset_stamina_modifiers();
            ImGui::EndDisabled();
        }
        section(text(Text::PlayerWantedSection));
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ClearWantedLevel))) game_features::clear_wanted_level();
        ImGui::EndDisabled();
        if (const auto wanted_level = game_features::player_wanted_level())
            ImGui::Text(text(Text::CurrentWantedLevel), *wanted_level);
        for (const auto option : {Option::NeverWanted, Option::DisableWantedSystem, Option::EveryoneIgnore,
                Option::PoliceIgnore})
            option_checkbox(option);
        ImGui::SliderInt(text(Text::WantedLevel), &wanted_level_, 0, 5);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::SetWantedLevel))) {
            game_features::set_wanted_level(wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::MaxWantedLevel), &max_wanted_level_, 0, 6);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ApplyWantedLevel))) {
            game_features::set_max_wanted_level(max_wanted_level_);
        }
        ImGui::EndDisabled();
        section(text(Text::PlayerEconomySection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::InputScalar(text(Text::CashAmount), ImGuiDataType_S64, &cash_amount_);
        ImGui::BeginDisabled(!player_progress::cash_transactions_available() ||
            player_progress::cash_busy() || cash_amount_ <= 0 || cash_amount_ > 10000000);
        if (ImGui::Button(text(Text::AddCash))) player_progress::add_cash(cash_amount_);
        ImGui::EndDisabled();
        section(text(Text::CheatsSection));
        for (const auto option : {
                Option::CheatsKeepSavingAndProgress,
                Option::CheatsUnlockBeforeStoryEnd,
                Option::CheatsUnlockAll}) {
            option_checkbox(option);
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", text(Text::CheatsHint));
        ImGui::PopTextWrapPos();
        const auto runtime_status = utf8(native_invoker::status());
        ImGui::TextWrapped(text(Text::NativeRuntime), runtime_status.c_str());
    }

    void draw_attributes_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerProgressSection));
        ImGui::TextWrapped("%s", text(Text::ProgressHelp));
        ImGui::RadioButton(text(Text::CharacterLucia), &progress_character_, 0);
        ImGui::SameLine();
        ImGui::RadioButton(text(Text::CharacterJason), &progress_character_, 1);
        const Text labels[]{Text::AttributeHealth, Text::AttributeStamina, Text::AttributeMelee, Text::AttributeFocus};
        for (int i = 0; i < 4; ++i)
            ImGui::SliderInt(text(labels[i]), &attribute_ranks_[progress_character_][i], 0, 100);
        ImGui::BeginDisabled(!player_progress::attributes_available());
        if (ImGui::Button(text(Text::ApplyAttributes)))
            player_progress::set_attributes(progress_character_, attribute_ranks_[progress_character_]);
        ImGui::EndDisabled();
        // Levels 0-3 are the game's Criminal Profile tiers from most to least violent; the slider shows the tier name.
        const Text criminal_tiers[]{Text::CriminalProfilePsycho, Text::CriminalProfileViolent,
            Text::CriminalProfileHardened, Text::CriminalProfileProfessional};
        auto& criminal_level = criminal_record_[progress_character_];
        criminal_level = std::clamp(criminal_level, 0, 3);
        ImGui::SliderInt(text(Text::CriminalRecord), &criminal_level, 0, 3, text(criminal_tiers[criminal_level]),
            ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
        ImGui::TextDisabled("%s", text(Text::CriminalProfileHint));
        ImGui::BeginDisabled(!player_progress::criminal_record_available());
        if (ImGui::Button(text(Text::ApplyCriminalRecord)))
            player_progress::set_criminal_record(progress_character_, criminal_record_[progress_character_]);
        ImGui::EndDisabled();

        section(text(Text::FitnessSection));
        const auto snap = fitness_features::character_snapshot(progress_character_);
        std::string_view char_name = text(progress_character_ == 0 ? Text::CharacterLucia : Text::CharacterJason);
        if (const auto hash = char_name.find("##"); hash != std::string_view::npos)
            char_name = char_name.substr(0, hash);
        const std::string char_display(char_name);
        char current_col_label[96];
        std::snprintf(current_col_label, sizeof(current_col_label), text(Text::FitnessColCurrent),
            char_display.c_str());
        const std::string current_col_id = std::string(current_col_label) + "###fitness_col_current";
        if (ImGui::BeginTable("FitnessSkillsTable", 4,
                ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn(text(Text::FitnessColSkill), ImGuiTableColumnFlags_WidthStretch, 0.20f);
            ImGui::TableSetupColumn(current_col_id.c_str(), ImGuiTableColumnFlags_WidthStretch, 0.36f);
            ImGui::TableSetupColumn(text(Text::FitnessColLevelUp), ImGuiTableColumnFlags_WidthStretch, 0.22f);
            ImGui::TableSetupColumn(text(Text::FitnessColMultiplier), ImGuiTableColumnFlags_WidthStretch, 0.22f);
            ImGui::TableHeadersRow();

            struct FitnessRow {
                fitness_features::Skill skill;
                Text label;
                const char* btn_id;
                const char* combo_id;
                const wchar_t* reg_name;
                int level;
                int max_level;
                int pips;
                bool has_pips;
                ImU32 pip_color;
            };
            const FitnessRow rows[]{
                {fitness_features::Skill::Strength, Text::FitnessSkillStrength, "###fitness_up_strength",
                    "##fitness_mult_strength", L"FitnessStrengthMultiplier",
                    snap.strength_level, snap.strength_max, snap.strength_pips, true, IM_COL32(232, 156, 184, 255)},
                {fitness_features::Skill::Cardio, Text::FitnessSkillCardio, "###fitness_up_cardio",
                    "##fitness_mult_cardio", L"FitnessCardioMultiplier",
                    snap.cardio_level, 3, snap.cardio_pips, true, IM_COL32(91, 214, 196, 255)},
                {fitness_features::Skill::Focus, Text::FitnessSkillFocus, "###fitness_up_focus",
                    "##fitness_mult_focus", L"FitnessFocusMultiplier",
                    snap.focus_level, 3, 0, false, 0},
            };

            const bool can_level = fitness_features::level_up_available() && snap.found;
            const bool can_mult = fitness_features::multiplier_available();
            const ImU32 empty_pip_col = IM_COL32(35, 45, 59, 255);

            for (const auto& row : rows) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(text(row.label));

                ImGui::TableSetColumnIndex(1);
                ImGui::AlignTextToFramePadding();
                if (!snap.found) {
                    ImGui::TextDisabled("-");
                } else {
                    char lvl_text[48];
                    std::snprintf(lvl_text, sizeof(lvl_text), text(Text::FitnessLevelFormat),
                        row.level + 1, row.max_level + 1);
                    ImGui::TextUnformatted(lvl_text);
                    if (row.level >= row.max_level) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("%s", text(Text::FitnessLevelMax));
                    } else if (row.has_pips) {
                        ImGui::SameLine();
                        const ImVec2 pos = ImGui::GetCursorScreenPos();
                        const float pip_w = 12.0f * dpi_scale_;
                        const float pip_h = 6.0f * dpi_scale_;
                        const float pip_gap = 3.0f * dpi_scale_;
                        const float y = pos.y + (ImGui::GetFrameHeight() - pip_h) * 0.5f;
                        auto* draw_list = ImGui::GetWindowDrawList();
                        for (int p = 0; p < 3; ++p) {
                            const float x = pos.x + static_cast<float>(p) * (pip_w + pip_gap);
                            draw_list->AddRectFilled(ImVec2(x, y), ImVec2(x + pip_w, y + pip_h),
                                p < row.pips ? row.pip_color : empty_pip_col, 2.0f * dpi_scale_);
                        }
                        ImGui::Dummy(ImVec2(3.0f * pip_w + 2.0f * pip_gap, ImGui::GetFrameHeight()));
                        ImGui::SameLine();
                        ImGui::TextDisabled("%d/3", row.pips);
                    }
                }

                ImGui::TableSetColumnIndex(2);
                const bool at_max = snap.found && row.level >= row.max_level;
                ImGui::BeginDisabled(!can_level || at_max);
                const std::string btn_label = std::string(text(Text::FitnessAddLevel)) + row.btn_id;
                if (ImGui::Button(btn_label.c_str()))
                    fitness_features::increase_level(progress_character_, row.skill);
                ImGui::EndDisabled();

                ImGui::TableSetColumnIndex(3);
                const int cur_mult = fitness_features::multiplier(row.skill);
                char preview[16];
                std::snprintf(preview, sizeof(preview), "%dx", cur_mult);
                ImGui::BeginDisabled(!can_mult);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo(row.combo_id, preview)) {
                    for (int m : fitness_features::kMultipliers) {
                        char item[16];
                        std::snprintf(item, sizeof(item), "%dx", m);
                        const bool selected = cur_mult == m;
                        if (ImGui::Selectable(item, selected)) {
                            if (fitness_features::set_multiplier(row.skill, m))
                                save_preference(row.reg_name, static_cast<DWORD>(m));
                        }
                        if (selected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
            }
            ImGui::EndTable();
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", text(Text::FitnessBothCharactersHint));
        ImGui::PopTextWrapPos();
        for (const auto option : {
                Option::DisableStrengthDecay, Option::DisableCardioDecay,
                Option::DisableHunger, Option::DisableTiredness,
                Option::DisableStrengthCooldown, Option::DisableCardioCooldown}) {
            option_checkbox(option);
        }

        section(text(Text::RelationshipPoints));
        ImGui::SliderInt(text(Text::RelationshipPoints), &relationship_points_, 0, 100);
        ImGui::BeginDisabled(!player_progress::relationship_available());
        if (ImGui::Button(text(Text::ApplyRelationship))) player_progress::set_relationship(relationship_points_);
        ImGui::EndDisabled();
    }

    // Vehicle browser: Favorites, Recent, All and the catalog's classes on the left, the matching
    // vehicles on the right. Favorites and recent spawns are stored as model keys, so they survive
    // catalog changes; a key missing from the catalog shows as hex until the runtime scan finds it.
    struct SpawnRow {
        std::uint64_t model{};
        std::size_t preset{};
    };

    std::string vehicle_name(std::uint64_t model, std::size_t preset) const {
        if (preset) return vehicle_spawn::preset_name(preset, language_);
        char key[24];
        std::snprintf(key, sizeof(key), "0x%016llX", static_cast<unsigned long long>(model));
        return key;
    }

    void sort_by_name(std::vector<SpawnRow>& rows) const {
        std::sort(rows.begin(), rows.end(), [this](const SpawnRow& a, const SpawnRow& b) {
            return vehicle_name(a.model, a.preset) < vehicle_name(b.model, b.preset);
        });
    }

    bool favorites_tab_visible() const { return !favorites_.empty() || !vehicle_favorites_.empty(); }

    // Favorites tab: one button per favorite vehicle, wrapped to the page width. Spawns with the
    // Vehicle tab's distance, enter and unlocked settings.
    void draw_favorite_vehicles() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::FavoriteVehiclesSection));
        if (vehicle_favorites_.empty()) {
            ImGui::TextDisabled("%s", text(Text::FavoriteVehiclesEmpty));
            return;
        }
        std::vector<SpawnRow> rows;
        for (const auto model : vehicle_favorites_) rows.push_back({model, vehicle_spawn::find_preset(model)});
        sort_by_name(rows);
        const bool can_spawn = vehicle_spawn::available() && !vehicle_spawn::busy() && !vehicle_spawn::unlock_pending();
        const auto& style = ImGui::GetStyle();
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const auto name = vehicle_name(row.model, row.preset);
            const float width = ImGui::CalcTextSize(name.c_str()).x + style.FramePadding.x * 2.0f;
            if (i > 0 && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
            ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
            ImGui::BeginDisabled(!can_spawn);
            if (ImGui::Button(name.c_str())) spawn_vehicle_model(row.model);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) : name.c_str(),
                    text(Text::FavoriteVehicleTooltip));
            if (ImGui::BeginPopupContextItem("##favorite_vehicle_menu")) {
                if (ImGui::MenuItem(text(Text::FavoriteRemove))) toggle_vehicle_favorite(row.model);
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::BeginDisabled(!can_spawn);
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
    }

    void spawn_vehicle_model(std::uint64_t model) {
        if (!vehicle_spawn::spawn_model(model, spawn_distance_, spawn_enter_vehicle_, spawn_unlocked_)) return;
        if (!model) return;
        recent_vehicles_.erase(std::remove(recent_vehicles_.begin(), recent_vehicles_.end(), model),
            recent_vehicles_.end());
        recent_vehicles_.insert(recent_vehicles_.begin(), model);
        if (recent_vehicles_.size() > recent_vehicle_limit) recent_vehicles_.resize(recent_vehicle_limit);
        save_model_list(L"RecentVehicles", recent_vehicles_);
    }

    bool is_vehicle_favorite(std::uint64_t model) const {
        return std::find(vehicle_favorites_.begin(), vehicle_favorites_.end(), model) != vehicle_favorites_.end();
    }

    void toggle_vehicle_favorite(std::uint64_t model) {
        const auto found = std::find(vehicle_favorites_.begin(), vehicle_favorites_.end(), model);
        const bool add = found == vehicle_favorites_.end();
        if (add) vehicle_favorites_.push_back(model);
        else vehicle_favorites_.erase(found);
        save_model_list(L"VehicleFavorites", vehicle_favorites_);
        gta6master_log::write(std::string(add ? "Vehicle favorite added: " : "Vehicle favorite removed: ") +
            vehicle_name(model, vehicle_spawn::find_preset(model)));
    }

    // REG_SZ of comma-separated hex model keys.
    static std::vector<std::uint64_t> load_model_list(const wchar_t* name, std::size_t limit) {
        std::vector<std::uint64_t> models;
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr, nullptr,
                &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
            return models;
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr,
                stored.data(), &size) != ERROR_SUCCESS)
            return models;
        stored.resize(wcsnlen(stored.c_str(), stored.size()));
        std::size_t start = 0;
        while (start < stored.size() && models.size() < limit) {
            const auto end = std::min(stored.find(L',', start), stored.size());
            const auto item = stored.substr(start, end - start);
            wchar_t* parsed_end{};
            const auto model = std::wcstoull(item.c_str(), &parsed_end, 16);
            if (model && parsed_end && *parsed_end == L'\0' &&
                std::find(models.begin(), models.end(), model) == models.end())
                models.push_back(model);
            start = end + 1;
        }
        return models;
    }

    static void save_model_list(const wchar_t* name, const std::vector<std::uint64_t>& models) {
        std::wstring data;
        for (const auto model : models) {
            wchar_t key[24];
            std::swprintf(key, std::size(key), L"0x%016llX", static_cast<unsigned long long>(model));
            if (!data.empty()) data += L',';
            data += key;
        }
        const auto bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, REG_SZ, data.c_str(), bytes) !=
                ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
    }

    void load_vehicle_lists() {
        vehicle_favorites_ = load_model_list(L"VehicleFavorites", 512);
        recent_vehicles_ = load_model_list(L"RecentVehicles", recent_vehicle_limit);
        spawn_view_ = vehicle_favorites_.empty() ? spawn_view_all : spawn_view_favorites;
    }

    static vehicle_paint::Color paint_color(const float (&rgb)[3]) {
        const auto byte = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
        return {byte(rgb[0]), byte(rgb[1]), byte(rgb[2])};
    }
    static DWORD paint_dword(const float (&rgb)[3]) {
        const auto c = paint_color(rgb);
        return (DWORD{c.r} << 16) | (DWORD{c.g} << 8) | c.b;
    }
    static void set_paint(float (&rgb)[3], DWORD value) {
        rgb[0] = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
        rgb[1] = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
        rgb[2] = static_cast<float>(value & 0xFF) / 255.0f;
    }

    void sync_spawn_paint() {
        vehicle_paint::set_spawn_paint(paint_spawned_, paint_color(paint_primary_), paint_color(paint_secondary_),
            paint_secondary_enabled_);
    }

    void save_paint_preferences() {
        save_preference(L"PaintPrimary", paint_dword(paint_primary_));
        save_preference(L"PaintSecondary", paint_dword(paint_secondary_));
        save_preference(L"PaintSecondaryEnabled", paint_secondary_enabled_ ? 1u : 0u);
        save_preference(L"PaintSpawnedVehicles", paint_spawned_ ? 1u : 0u);
        sync_spawn_paint();
    }

    void load_paint_preferences() {
        const auto load = [](const wchar_t* name) -> std::optional<DWORD> {
            DWORD value{};
            DWORD size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_DWORD, nullptr, &value,
                    &size) != ERROR_SUCCESS)
                return std::nullopt;
            return value;
        };
        if (const auto value = load(L"PaintPrimary"); value && *value <= 0xFFFFFF) set_paint(paint_primary_, *value);
        if (const auto value = load(L"PaintSecondary"); value && *value <= 0xFFFFFF) set_paint(paint_secondary_, *value);
        if (const auto value = load(L"PaintSecondaryEnabled")) paint_secondary_enabled_ = *value != 0;
        if (const auto value = load(L"PaintSpawnedVehicles")) paint_spawned_ = *value != 0;
        sync_spawn_paint();
    }

    void draw_vehicle_paint() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        struct Preset {
            Text name;
            DWORD rgb;
        };
        static constexpr Preset presets[]{
            {Text::PaintPresetRed, 0xC81414}, {Text::PaintPresetOrange, 0xE6640A}, {Text::PaintPresetYellow, 0xF0C814},
            {Text::PaintPresetLime, 0x78C81E}, {Text::PaintPresetGreen, 0x146E28}, {Text::PaintPresetTeal, 0x14A0A0},
            {Text::PaintPresetBlue, 0x1E46C8}, {Text::PaintPresetNavy, 0x0F1E4B}, {Text::PaintPresetPurple, 0x6E28B4},
            {Text::PaintPresetPink, 0xE65AA0}, {Text::PaintPresetWhite, 0xF0F0F0}, {Text::PaintPresetSilver, 0x9BA0A5},
            {Text::PaintPresetBlack, 0x0C0C0E},
        };
        const ImGuiColorEditFlags edit_flags = ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB;
        ImGui::ColorEdit3(text(Text::PaintPrimary), paint_primary_, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_paint_preferences();
        ImGui::BeginDisabled(!paint_secondary_enabled_);
        ImGui::ColorEdit3(text(Text::PaintSecondary), paint_secondary_, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_paint_preferences();
        ImGui::EndDisabled();
        if (ImGui::Checkbox(text(Text::PaintSecondaryEnabled), &paint_secondary_enabled_)) save_paint_preferences();

        const float swatch = ImGui::GetFrameHeight();
        const float right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (std::size_t i = 0; i < std::size(presets); ++i) {
            ImGui::PushID(static_cast<int>(i));
            float rgb[3];
            set_paint(rgb, presets[i].rgb);
            if (ImGui::ColorButton("##paint_preset", ImVec4(rgb[0], rgb[1], rgb[2], 1.0f),
                    ImGuiColorEditFlags_NoTooltip, ImVec2(swatch, swatch))) {
                std::copy(std::begin(rgb), std::end(rgb), paint_primary_);
                save_paint_preferences();
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                std::copy(std::begin(rgb), std::end(rgb), paint_secondary_);
                paint_secondary_enabled_ = true;
                save_paint_preferences();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s (#%06lX)\n%s", text(presets[i].name), static_cast<unsigned long>(presets[i].rgb),
                    text(Text::PaintPresetsTooltip));
            ImGui::PopID();
            const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + swatch;
            if (i + 1 < std::size(presets) && next < right_edge) ImGui::SameLine();
        }

        const bool available = vehicle_paint::available();
        ImGui::BeginDisabled(!available || game_features::queue_busy());
        // queue_action reports its own refusal in the footer.
        if (ImGui::Button(text(Text::PaintApply)))
            vehicle_paint::paint_current(paint_color(paint_primary_), paint_color(paint_secondary_),
                paint_secondary_enabled_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PaintRestore))) vehicle_paint::restore_current();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!available);
        if (ImGui::Checkbox(text(Text::PaintSpawned), &paint_spawned_)) save_paint_preferences();
        ImGui::EndDisabled();

        switch (vehicle_paint::catalog_state()) {
        case vehicle_paint::CatalogState::Ready:
            ImGui::TextDisabled(text(Text::PaintCatalogCount), static_cast<unsigned>(vehicle_paint::catalog_count()));
            break;
        case vehicle_paint::CatalogState::Loading: ImGui::TextDisabled("%s", text(Text::PaintCatalogLoading)); break;
        case vehicle_paint::CatalogState::Failed: ImGui::TextDisabled("%s", text(Text::PaintCatalogFailed)); break;
        default: ImGui::TextDisabled("%s", text(Text::PaintCatalogNotLoaded)); break;
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", text(Text::PaintHelp));
        ImGui::PopTextWrapPos();
    }

    void draw_vehicle_browser() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const bool search_changed = ImGui::InputText(text(Text::SpawnSearch), spawn_search_, sizeof(spawn_search_));
        const auto model_count = vehicle_spawn::preset_count();
        const auto category_count = vehicle_spawn::category_count();
        std::vector<unsigned> category_matches(category_count);
        unsigned all_matches{};
        for (std::size_t i = 1; i < model_count; ++i) {
            if (!vehicle_spawn::preset_matches(i, spawn_search_)) continue;
            ++all_matches;
            ++category_matches[std::min(vehicle_spawn::preset_category(i), category_count - 1)];
        }
        const auto list_rows = [this](const std::vector<std::uint64_t>& models) {
            std::vector<SpawnRow> rows;
            for (const auto model : models) {
                const auto preset = vehicle_spawn::find_preset(model);
                if (preset ? vehicle_spawn::preset_matches(preset, spawn_search_) : !spawn_search_[0])
                    rows.push_back({model, preset});
            }
            return rows;
        };
        auto favorite_rows = list_rows(vehicle_favorites_);
        auto recent_rows = list_rows(recent_vehicles_);
        const auto view_count = [&](int view) -> unsigned {
            if (view == spawn_view_favorites) return static_cast<unsigned>(favorite_rows.size());
            if (view == spawn_view_recent) return static_cast<unsigned>(recent_rows.size());
            if (view == spawn_view_all) return all_matches;
            return category_matches[static_cast<std::size_t>(view)];
        };
        if (spawn_view_ >= static_cast<int>(category_count)) spawn_view_ = spawn_view_all;
        // A search that finds nothing in the open category looks through every vehicle instead.
        if (search_changed && spawn_search_[0] && !view_count(spawn_view_) && all_matches)
            spawn_view_ = spawn_view_all;
        ImGui::TextDisabled(text(Text::SpawnModelCount), all_matches, static_cast<unsigned>(model_count - 1));

        // The lists are left out of the menu search: they would add hundreds of vehicle names, and
        // the clipper would only report the rows visible in the off-screen window anyway.
        if (!search_indexing_) {
            const float row_height = ImGui::GetFrameHeight();
            const float pane_height = (row_height + ImGui::GetStyle().ItemSpacing.y) * 13.0f;
            ImGui::BeginChild("##spawn_categories", ImVec2(190.0f * dpi_scale_, pane_height), ImGuiChildFlags_Borders);
            const auto category_row = [&](int view, const char* name, bool always_enabled) {
                const auto count = view_count(view);
                char label[192];
                std::snprintf(label, sizeof(label), "%s (%u)###spawn_view_%d", name, count, view);
                ImGui::BeginDisabled(!always_enabled && !count && spawn_view_ != view);
                if (ImGui::Selectable(label, spawn_view_ == view)) spawn_view_ = view;
                ImGui::EndDisabled();
            };
            category_row(spawn_view_favorites, text(Text::SpawnFavoritesCategory), true);
            category_row(spawn_view_recent, text(Text::SpawnRecentCategory), true);
            ImGui::Separator();
            category_row(spawn_view_all, text(Text::SpawnAllCategories), true);
            for (std::size_t i = 0; i < category_count; ++i)
                category_row(static_cast<int>(i), text(vehicle_spawn::category_name(i)), false);
            ImGui::EndChild();
            ImGui::SameLine();

            std::vector<SpawnRow> rows;
            if (spawn_view_ == spawn_view_favorites) {
                rows = std::move(favorite_rows);
                sort_by_name(rows);
            } else if (spawn_view_ == spawn_view_recent) {
                rows = std::move(recent_rows);
            } else {
                for (std::size_t i = 1; i < model_count; ++i)
                    if ((spawn_view_ == spawn_view_all ||
                            vehicle_spawn::preset_category(i) == static_cast<std::size_t>(spawn_view_)) &&
                        vehicle_spawn::preset_matches(i, spawn_search_))
                        rows.push_back({vehicle_spawn::preset_model(i), i});
            }
            ImGui::BeginChild("##spawn_models", ImVec2(0.0f, pane_height), ImGuiChildFlags_Borders);
            if (rows.empty()) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", text(spawn_search_[0] ? Text::SpawnNoMatches :
                    spawn_view_ == spawn_view_favorites ? Text::SpawnFavoritesEmpty :
                    spawn_view_ == spawn_view_recent ? Text::SpawnRecentEmpty : Text::SpawnNoMatches));
                ImGui::PopTextWrapPos();
            }
            const bool show_category = spawn_view_ < 0;
            const auto& style = ImGui::GetStyle();
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.size()), row_height + style.ItemSpacing.y);
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    const auto& row = rows[static_cast<std::size_t>(r)];
                    ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
                    const bool favorite = is_vehicle_favorite(row.model);
                    if (favorite_star(favorite, text(favorite ? Text::FavoriteRemove : Text::FavoriteAdd)))
                        toggle_vehicle_favorite(row.model);
                    ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
                    const auto name = vehicle_name(row.model, row.preset);
                    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                    if (ImGui::Selectable(name.c_str(), spawn_model_ == row.model,
                            ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, row_height))) {
                        spawn_model_ = row.model;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) spawn_vehicle_model(row.model);
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) :
                            name.c_str(), text(Text::SpawnDoubleClickTooltip));
                    if (show_category && row.preset) {
                        const char* category = text(vehicle_spawn::category_name(vehicle_spawn::preset_category(row.preset)));
                        const auto min = ImGui::GetItemRectMin();
                        const auto category_size = ImGui::CalcTextSize(category);
                        const float name_end = min.x + ImGui::CalcTextSize(name.c_str()).x + style.ItemSpacing.x * 2.0f;
                        const float x = right - category_size.x - style.FramePadding.x;
                        if (x > name_end)
                            ImGui::GetWindowDrawList()->AddText(ImVec2(x, min.y + (row_height - category_size.y) * 0.5f),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled), category);
                    }
                    ImGui::PopID();
                }
            }
            ImGui::PopStyleVar();
            ImGui::EndChild();
        }

        const auto selected_preset = vehicle_spawn::find_preset(spawn_model_);
        const auto selected_name = spawn_model_ ? vehicle_name(spawn_model_, selected_preset) :
            std::string(text(Text::SpawnNoneSelected));
        ImGui::TextWrapped(text(Text::SpawnSelected), selected_name.c_str());
        ImGui::BeginDisabled(!vehicle_spawn::available() || vehicle_spawn::busy() || vehicle_spawn::unlock_pending());
        ImGui::BeginDisabled(!spawn_model_);
        if (ImGui::Button(text(Text::SpawnVehicle))) spawn_vehicle_model(spawn_model_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (spawn_model_) {
            const bool favorite = is_vehicle_favorite(spawn_model_);
            if (ImGui::Button(text(favorite ? Text::SpawnFavoriteRemoveSelected : Text::SpawnFavoriteAddSelected)))
                toggle_vehicle_favorite(spawn_model_);
            ImGui::SameLine();
        }
        if (ImGui::Button(text(Text::SpawnCopyCurrent))) spawn_vehicle_model(0);
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::SpawnDistance), &spawn_distance_, 1.0f, 50.0f, "%.0f");
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        ImGui::BeginDisabled(!vehicle_spawn::runtime_catalog_available() ||
            vehicle_spawn::runtime_catalog_refresh_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::RefreshRuntimeVehicleCatalog))) vehicle_spawn::refresh_runtime_catalog();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!vehicle_spawn::collect_nearby_vehicle_models_available());
        if (ImGui::Button(text(Text::CollectNearbyVehicleModels))) vehicle_spawn::collect_nearby_vehicle_models();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (vehicle_spawn::runtime_catalog_refresh_pending()) {
            ImGui::TextDisabled("%s", text(Text::RuntimeVehicleCatalogPending));
        } else {
            ImGui::TextDisabled(text(Text::RuntimeVehicleCatalogCount),
                static_cast<unsigned>(vehicle_spawn::runtime_catalog_count()));
        }
        ImGui::TextWrapped("%s", text(Text::SpawnBrowserHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnSpecialHelp));
    }

    void draw_vehicle_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleStatusSection));
        if (ImGui::Checkbox(text(Text::VehicleSpeedometerOverlay), &overlay_enabled_))
            save_preference(L"VehicleSpeedometerOverlay", overlay_enabled_ ? 1u : 0u);
        if (ImGui::BeginCombo(text(Text::VehicleSpeedUnit),
                text(speed_unit_ == 0 ? Text::Mph : Text::Kmh))) {
            if (ImGui::Selectable(text(Text::Mph), speed_unit_ == 0)) {
                speed_unit_ = 0;
                save_preference(L"VehicleSpeedUnit", 0);
            }
            if (ImGui::Selectable(text(Text::Kmh), speed_unit_ == 1)) {
                speed_unit_ = 1;
                save_preference(L"VehicleSpeedUnit", 1);
            }
            ImGui::EndCombo();
        }
        if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
            const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
            ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
        }
        if (const auto condition = trainer_features::current_vehicle_engine_condition())
            ImGui::Text(text(Text::VehicleEngineCondition), condition->current, condition->maximum,
                100.0f * condition->current / condition->maximum);
        section(text(Text::SpawnVehicleSection));
        draw_vehicle_browser();
        section(text(Text::PaintSection));
        draw_vehicle_paint();
        section(text(Text::VehicleMaintenanceSection));
        ImGui::BeginDisabled(!game_features::vehicle_repair_available());
        if (ImGui::Button(text(Text::RepairVehicle))) game_features::repair_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::burst_vehicle_tyres_available());
        if (ImGui::Button(text(Text::BurstVehicleTyres))) game_features::burst_current_vehicle_tyres();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_vehicle_available());
        if (ImGui::Button(text(Text::ExplodeVehicle))) game_features::explode_current_vehicle();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoRepair);
        ImGui::BeginDisabled(!trainer_features::tracker_available() || trainer_features::tracker_pending());
        if (ImGui::Button(text(Text::RemoveTracker))) trainer_features::remove_vehicle_tracker();
        ImGui::EndDisabled();
        if (trainer_features::tracker_pending()) ImGui::TextDisabled("%s", text(Text::TrackerPending));
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available() || vehicle_spawn::unlock_pending() ||
            vehicle_spawn::busy());
        if (ImGui::Button(text(Text::UnlockCurrentVehicle))) vehicle_spawn::unlock_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::warp_nearest_available() ||
            vehicle_spawn::warp_nearest_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::WarpNearestVehicle))) vehicle_spawn::warp_into_nearest_vehicle();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::WarpNearestVehicleHelp));
        section(text(Text::VehiclePerformanceSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::VehicleBoostSpeed), &vehicle_boost_speed_, 5.0f, 150.0f, "%.0f m/s"))
            game_features::set_vehicle_boost_speed(vehicle_boost_speed_);
        ImGui::BeginDisabled(!game_features::vehicle_boost_available());
        if (ImGui::Button(text(Text::VehicleBoost))) game_features::boost_current_vehicle();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::VehicleStop))) game_features::stop_current_vehicle();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_power_increase_available());
        if (ImGui::SliderFloat(text(Text::VehiclePowerIncrease), &vehicle_power_increase_, 0.5f, 10.0f, "%.1f"))
            game_features::set_vehicle_power_increase(vehicle_power_increase_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_max_speed_available());
        if (ImGui::SliderFloat(text(Text::VehicleMaxSpeed), &vehicle_max_speed_, 5.0f, 300.0f, "%.0f m/s"))
            game_features::set_vehicle_max_speed(vehicle_max_speed_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_steer_bias_available());
        if (ImGui::SliderFloat(text(Text::VehicleSteerBias), &vehicle_steer_bias_, -1.0f, 1.0f, "%.1f"))
            game_features::set_vehicle_steer_bias(vehicle_steer_bias_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::EngineOn))) game_features::set_vehicle_engine(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EngineOff))) game_features::set_vehicle_engine(false);
        ImGui::BeginDisabled(!game_features::kill_vehicle_engine_available());
        if (ImGui::Button(text(Text::KillVehicleEngine))) game_features::kill_current_vehicle_engine();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_fuel_value_available());
        if (ImGui::Button(text(Text::FillVehicleFuel))) game_features::set_current_vehicle_fuel_value(1.0f);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EmptyVehicleFuel))) game_features::set_current_vehicle_fuel_value(0.0f);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        option_checkbox(Option::InfiniteFuel);
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::CleanVehicle))) game_features::clean_current_vehicle();
        if (ImGui::Button(text(Text::DirtyVehicle))) game_features::dirty_current_vehicle();
        if (ImGui::Button(text(Text::UprightVehicle))) game_features::upright_current_vehicle();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoUpright);
        ImGui::BeginDisabled(!game_features::launch_vehicle_available());
        if (ImGui::Button(text(Text::LaunchVehicle))) game_features::launch_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::mark_vehicle_owned_available());
        if (ImGui::Button(text(Text::MarkVehicleOwned))) game_features::mark_current_vehicle_owned();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_vehicle_available());
        if (ImGui::Button(text(Text::VehicleExtinguish))) game_features::extinguish_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_handbrake_available());
        if (ImGui::Button(text(Text::HandbrakeOn))) game_features::set_vehicle_handbrake(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HandbrakeOff))) game_features::set_vehicle_handbrake(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_burnout_available());
        if (ImGui::Button(text(Text::BurnoutOn))) game_features::set_vehicle_burnout(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::BurnoutOff))) game_features::set_vehicle_burnout(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_alarm_available());
        if (ImGui::Button(text(Text::AlarmOn))) game_features::set_vehicle_alarm(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::AlarmOff))) game_features::set_vehicle_alarm(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_seatbelt_available());
        if (ImGui::Button(text(Text::SeatbeltOn))) game_features::set_vehicle_seatbelt(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::SeatbeltOff))) game_features::set_vehicle_seatbelt(false);
        ImGui::EndDisabled();
        section(text(Text::VehicleLightingDoorsSection));
        if (ImGui::BeginCombo(text(Text::VehicleLights), text(vehicle_light_mode_keys_[vehicle_light_mode_]))) {
            for (int mode = 0; mode < static_cast<int>(std::size(vehicle_light_mode_keys_)); ++mode) {
                if (ImGui::Selectable(text(vehicle_light_mode_keys_[mode]), vehicle_light_mode_ == mode))
                    vehicle_light_mode_ = mode;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::vehicle_lights_available());
        if (ImGui::Button(text(Text::ApplyVehicleLights)))
            game_features::set_vehicle_lights(vehicle_light_mode_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::VehicleDoorLock), text(vehicle_door_lock_keys_[vehicle_door_lock_]))) {
            for (int status = 0; status < static_cast<int>(std::size(vehicle_door_lock_keys_)); ++status) {
                if (ImGui::Selectable(text(vehicle_door_lock_keys_[status]), vehicle_door_lock_ == status))
                    vehicle_door_lock_ = status;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::set_vehicle_door_lock_available());
        if (ImGui::Button(text(Text::ApplyVehicleDoorLock)))
            game_features::set_vehicle_door_lock(vehicle_door_lock_);
        ImGui::EndDisabled();
        section(text(Text::VehicleDrivingSection));
        ImGui::BeginDisabled(!game_features::set_vehicle_fullbeam_available());
        if (ImGui::Checkbox(text(Text::VehicleFullbeam), &vehicle_fullbeam_))
            game_features::set_vehicle_fullbeam(vehicle_fullbeam_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_doors_available());
        if (ImGui::Button(text(Text::OpenVehicleDoors))) game_features::open_vehicle_doors();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::CloseVehicleDoors))) game_features::close_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::break_vehicle_doors_available());
        if (ImGui::Button(text(Text::BreakVehicleDoors))) game_features::break_current_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_hazards_available());
        if (ImGui::Button(text(Text::HazardsOn))) game_features::set_vehicle_hazards(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HazardsOff))) game_features::set_vehicle_hazards(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_interior_light_available());
        if (ImGui::Button(text(Text::InteriorLightOn))) game_features::set_vehicle_interior_light(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::InteriorLightOff))) game_features::set_vehicle_interior_light(false);
        ImGui::EndDisabled();
        option_checkbox(Option::VehicleNoGravity);
        option_checkbox(Option::VehicleInvisible);
        section(text(Text::VehicleProtectionSection));
        section(text(Text::VehicleExtrasSection));
        ImGui::SliderInt(text(Text::VehicleExtraId), &vehicle_extra_id_, 0, 14);
        ImGui::BeginDisabled(!game_features::vehicle_extra_available());
        if (ImGui::Button(text(Text::ToggleVehicleExtra)))
            game_features::toggle_vehicle_extra(vehicle_extra_id_);
        ImGui::EndDisabled();
        for (const auto option : {Option::BulletproofTyres, Option::VehicleInvincible, Option::Nitro})
            option_checkbox(option);
        ImGui::TextWrapped("%s", text(Text::NitroHelp));
    }

    void draw_weapons_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        draw_weapon_acquisition();
        section(text(Text::WeaponAmmoSection));
        const auto ammo_type_count = game_features::ammo_type_count();
        const auto ammo_type_label = game_features::ammo_type_name(ammo_type_index_);
        if (ImGui::BeginCombo(text(Text::AmmoType), ammo_type_label.empty() ? "" : ammo_type_label.data())) {
            for (std::size_t index = 0; index < ammo_type_count; ++index) {
                const auto label = game_features::ammo_type_name(index);
                if (ImGui::Selectable(label.data(), ammo_type_index_ == index)) ammo_type_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::SliderInt(text(Text::AmmoTypeAmount), &ammo_type_amount_, 0, 9999);
        ImGui::BeginDisabled(!game_features::set_ammo_by_type_available());
        if (ImGui::Button(text(Text::SetAmmoByType)))
            game_features::set_ammo_by_type(ammo_type_index_, ammo_type_amount_);
        ImGui::EndDisabled();
        const auto collection_count = game_features::weapon_collection_count();
        const auto collection_label = game_features::weapon_collection_name(weapon_collection_index_);
        if (ImGui::BeginCombo(text(Text::WeaponCollection), collection_label.empty() ? "" : collection_label.data())) {
            for (std::size_t index = 0; index < collection_count; ++index) {
                const auto label = game_features::weapon_collection_name(index);
                if (ImGui::Selectable(label.data(), weapon_collection_index_ == index))
                    weapon_collection_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::give_weapon_collection_available());
        if (ImGui::Button(text(Text::GiveWeaponCollection)))
            game_features::give_weapon_collection(weapon_collection_index_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_collection_scan_available() ||
            game_features::weapon_collection_scan_pending());
        if (ImGui::Button(text(Text::GiveLargestWeaponCollection))) game_features::give_largest_weapon_collection();
        ImGui::EndDisabled();
        if (game_features::weapon_collection_scan_pending())
            ImGui::TextWrapped("%s", text(Text::WeaponCollectionScanning));
        section(text(Text::WeaponActionsSection));
        ImGui::BeginDisabled(!game_features::ammo_refill_available());
        if (ImGui::Button(text(Text::RefillCurrentWeapon))) game_features::refill_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::fill_best_weapon_clip_available());
        if (ImGui::Button(text(Text::FillBestWeaponClip))) game_features::fill_best_weapon_clip();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_drop_available());
        if (ImGui::Button(text(Text::DropCurrentWeapon))) game_features::drop_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::remove_all_ammo_available());
        if (ImGui::Button(text(Text::RemoveAllAmmo))) game_features::remove_all_ammo();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::hide_carried_weapons_available());
        if (ImGui::Button(text(Text::HideCarriedWeapons))) game_features::hide_carried_weapons();
        ImGui::EndDisabled();
        section(text(Text::WeaponModifiersSection));
        for (const auto option : {Option::InfiniteAmmoAllWeapons, Option::KeepWeaponsOnDeath,
                Option::AutoRefillAmmo, Option::InfiniteAmmoClip, Option::InfiniteAmmo})
            option_checkbox(option);
    }

    void draw_favorites_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        draw_favorite_vehicles();
        ImGui::Spacing();
        if (ImGui::Checkbox(text(Text::FavoritesAutostart), &favorites_autostart_)) {
            save_preference(L"FavoritesAutostart", favorites_autostart_ ? 1u : 0u);
            // The setting applies to the next start; unticking it also cancels a start in progress.
            if (!favorites_autostart_) autostart_pending_.clear();
        }
        ImGui::TextWrapped("%s", text(Text::FavoritesAutostartHelp));
        section(text(Text::FavoritesSection));
        // Copy: clicking a star edits favorites_ while it is drawn.
        const auto favorites = favorites_;
        for (const auto option : favorites) {
            option_checkbox(option);
            if (autostart_pending(option)) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", text(Text::FavoritesAutostartWaiting));
            }
        }
        ImGui::Spacing();
        ImGui::TextDisabled("%s", text(Text::FavoritesHelp));
    }

    void draw_session_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        ImGui::TextUnformatted(text(Text::QqGroup));
        ImGui::Text("Runner PID  %lu", GetCurrentProcessId());
        const auto path = gta6master_log::file_path();
        if (!path.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted(text(Text::LogFile));
            const auto log_path = utf8(path);
            ImGui::TextWrapped("%s", log_path.c_str());
        }
    }

    void draw_logs_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto lines = gta6master_log::recent();
        ImGui::BeginChild("Log output", ImVec2(0, 0), ImGuiChildFlags_Borders);
        for (const auto& line : lines) {
            ImGui::TextWrapped("%s", line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

    void draw_scripts_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        lua_scripts::draw_manager_tab(language_);
    }

    void draw_settings_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        // Key names for the combos; None is translated, the key names are not.
        const std::string none = text(Text::HotkeyNone);
        const char* names[std::size(hotkeys::key_names)];
        std::copy(std::begin(hotkeys::key_names), std::end(hotkeys::key_names), names);
        names[0] = none.c_str();
        bool hotkey_conflict = false;
        for (const auto& row : hotkeys::hotkey_specs) {
            const auto index = static_cast<std::size_t>(row.action);
            // A required hotkey does not offer None, so its combo starts at the second entry.
            const int first = row.required ? 1 : 0;
            int selected = static_cast<int>(hotkeys::option_index(hotkeys_[index])) - first;
            if (ImGui::Combo(text(hotkey_labels[index]), &selected, names + first,
                    static_cast<int>(std::size(names)) - first)) {
                const auto key = hotkeys::key_options[static_cast<std::size_t>(selected + first)];
                if (hotkeys::can_assign(hotkeys_, row.action, key)) {
                    hotkeys_[index] = key;
                    save_preference(row.registry_name, key);
                } else hotkey_conflict = true;
            }
        }
        if (hotkey_conflict) ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
            "%s", text(Text::HotkeyConflict));
        ImGui::TextWrapped("%s", text(Text::HotkeyHelp));
    }

    void draw_tab_contents(MenuTab tab) {
        switch (tab) {
        case MenuTab::Favorites: draw_favorites_tab(); break;
        case MenuTab::Player: draw_player_tab(); break;
        case MenuTab::Attributes: draw_attributes_tab(); break;
        case MenuTab::Vehicle: draw_vehicle_tab(); break;
        case MenuTab::Weapons: draw_weapons_tab(); break;
        case MenuTab::Map: draw_map(); break;
        case MenuTab::World: draw_world(); break;
        case MenuTab::Session: draw_session_tab(); break;
        case MenuTab::Logs: draw_logs_tab(); break;
        case MenuTab::Scripts: draw_scripts_tab(); break;
        case MenuTab::Settings: draw_settings_tab(); break;
        case MenuTab::Count: break;
        }
    }

    // Draws the searchable tabs once, off screen, and records their labelled widgets. Runs when
    // the search box is focused, so the index follows the language and the current game state.
    void rebuild_search_index() {
        search_index_dirty_ = false;
        std::unordered_map<std::string, Text> keys;
        for (std::size_t i = 0; i < static_cast<std::size_t>(Text::Count); ++i) {
            const auto key = static_cast<Text>(i);
            keys.emplace(std::string(menu_search::visible_label(i18n::utf8(language_, key))), key);
        }
        const auto& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(-4.0f * io.DisplaySize.x - 1000.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        constexpr auto index_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
        ImGui::Begin("##search_index", nullptr, index_flags);
        menu_search::begin_capture();
        search_indexing_ = true;
        for (const auto tab : searchable_tabs) {
            if (tab == MenuTab::Favorites && !favorites_tab_visible()) continue;
            ImGui::PushID(static_cast<int>(tab));
            menu_search::set_scope(static_cast<int>(tab));
            draw_tab_contents(tab);
            ImGui::PopID();
        }
        search_indexing_ = false;
        auto items = menu_search::end_capture();
        ImGui::End();

        search_index_.clear();
        search_index_.reserve(items.size());
        for (auto& item : items) {
            SearchEntry entry{static_cast<MenuTab>(item.tab), std::move(item.label), std::move(item.section)};
            // Match the label as shown, as typed (Arabic is drawn shaped and reordered) and in English.
            entry.haystack = menu_search::normalize(entry.label);
            if (const auto found = keys.find(entry.label); found != keys.end()) {
                entry.option = option_from_label(found->second);
                const auto logical = utf8(i18n::wide(language_, found->second));
                entry.haystack += '\n';
                entry.haystack += menu_search::normalize(menu_search::visible_label(logical));
                if (language_ != i18n::Language::English) {
                    entry.haystack += '\n';
                    entry.haystack += menu_search::normalize(
                        menu_search::visible_label(i18n::utf8(i18n::Language::English, found->second)));
                }
            }
            search_index_.push_back(std::move(entry));
        }
        if (search_index_.size() != search_index_logged_) {
            search_index_logged_ = search_index_.size();
            gta6master_log::write("Menu search indexed " + std::to_string(search_index_.size()) + " controls.");
        }
    }

    static int search_box_callback(ImGuiInputTextCallbackData* data) {
        auto* menu = static_cast<Menu*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
            // With an empty box the rows are recent searches, and none is picked until an arrow key.
            const int first = data->BufTextLen == 0 ? -1 : 0;
            const int last = std::max(first, menu->search_row_count_ - 1);
            const int step = data->EventKey == ImGuiKey_UpArrow ? -1 : 1;
            menu->search_cursor_ = std::clamp(menu->search_cursor_ + step, first, last);
            menu->search_cursor_moved_ = true;
        }
        return 0;
    }

    void draw_search_box(float width) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (search_clear_request_) {
            search_clear_request_ = false;
            // Esc: drop the box's own copy of the text, which ImGui would otherwise restore.
            if (ImGui::GetActiveID() == ImGui::GetID("##global_search")) ImGui::ClearActiveID();
        }
        if (search_focus_request_) {
            search_focus_request_ = false;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(width);
        search_enter_ = ImGui::InputTextWithHint("##global_search", text(Text::SearchHint), search_query_,
            sizeof(search_query_), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
            &Menu::search_box_callback, this);
        search_box_active_ = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) search_index_dirty_ = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !search_box_active_)
            ImGui::SetTooltip("%s", text(Text::SearchTooltip));
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        search_box_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
            static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
        if (search_last_query_ != search_query_) {
            search_last_query_ = search_query_;
            search_cursor_ = search_query_[0] ? 0 : -1;
        }
    }

    void remember_search() {
        menu_search::remember(recent_searches_, search_query_, recent_search_limit);
        save_recent_searches();
    }

    // Esc from run(): clears the search first, so a second Esc closes the menu.
    bool consume_search_escape() {
        if (search_query_[0] == '\0' && !search_box_active_) return false;
        search_query_[0] = '\0';
        search_clear_request_ = true;
        search_view_hold_ = false;
        return true;
    }

    // Replaces the tab bar while the search box has text, or while it is focused with recent searches.
    bool search_view_visible() const {
        if (search_query_[0] != '\0' || search_view_hold_) return true;
        return search_box_active_ && !recent_searches_.empty();
    }

    void draw_search_view() {
        const auto terms = menu_search::terms(search_query_);
        if (terms.empty()) draw_recent_searches();
        else draw_search_results(terms);
        search_cursor_moved_ = false;
        search_enter_ = false;
    }

    void draw_recent_searches() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        search_row_count_ = static_cast<int>(recent_searches_.size());
        search_cursor_ = std::clamp(search_cursor_, -1, search_row_count_ - 1);
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", text(Text::RecentSearches));
        const char* clear = text(Text::ClearRecentSearches);
        const float clear_width = ImGui::CalcTextSize(clear, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SameLine();
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - clear_width));
        if (ImGui::SmallButton(clear)) {
            recent_searches_.clear();
            save_recent_searches();
            search_cursor_ = -1;
            search_focus_request_ = true;
            gta6master_log::write("Menu search: recent searches cleared.");
            return;
        }
        ImGui::Separator();
        for (int i = 0; i < search_row_count_; ++i) {
            ImGui::PushID(i);
            const bool current = i == search_cursor_;
            if (ImGui::Selectable(recent_searches_[static_cast<std::size_t>(i)].c_str(), current) ||
                (current && search_enter_)) {
                const auto& entry = recent_searches_[static_cast<std::size_t>(i)];
                const auto length = std::min(entry.size(), sizeof(search_query_) - 1);
                entry.copy(search_query_, length);
                search_query_[length] = '\0';
                search_focus_request_ = true;
            }
            if (current && search_cursor_moved_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
            ImGui::PopID();
        }
    }

    void draw_search_results(const std::vector<std::string>& terms) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (search_index_.empty()) search_index_dirty_ = true;
        std::vector<const SearchEntry*> results;
        for (const auto& entry : search_index_)
            if (menu_search::matches(entry.haystack, terms)) results.push_back(&entry);
        // Labels that start with the first word come first; otherwise menu order.
        std::stable_partition(results.begin(), results.end(),
            [&terms](const SearchEntry* entry) { return entry->haystack.starts_with(terms.front()); });
        search_row_count_ = static_cast<int>(results.size());
        search_cursor_ = std::clamp(search_cursor_, 0, std::max(0, search_row_count_ - 1));
        if (results.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", search_index_.empty() ? "..." : text(Text::SearchNoMatches));
            return;
        }
        const auto& style = ImGui::GetStyle();
        for (int i = 0; i < search_row_count_; ++i) {
            const auto& entry = *results[static_cast<std::size_t>(i)];
            const bool current = i == search_cursor_;
            ImGui::PushID(i);
            const ImVec2 row_min = ImGui::GetCursorScreenPos();
            const float row_right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            float label_end{};
            if (entry.option) {
                const auto& spec = option_spec(*entry.option);
                bool toggled = option_checkbox(*entry.option);
                if (current && search_enter_ && spec.available()) {
                    spec.set(!spec.enabled());
                    toggled = true;
                    search_focus_request_ = true;
                }
                label_end = ImGui::GetItemRectMax().x;
                if (current) {
                    ImGui::GetWindowDrawList()->AddRectFilled(row_min,
                        ImVec2(row_min.x + ImGui::GetContentRegionAvail().x, ImGui::GetItemRectMax().y),
                        ImGui::GetColorU32(ImGuiCol_Header, 0.6f), style.FrameRounding);
                }
                if (toggled) {
                    remember_search();
                    gta6master_log::write(std::string("Menu search: switched ") + spec.id +
                        (spec.enabled() ? " on." : " off."));
                }
            } else {
                if (ImGui::Selectable(entry.label.c_str(), current) || (current && search_enter_))
                    jump_to_search_result(entry);
                label_end = row_min.x + ImGui::CalcTextSize(entry.label.c_str()).x;
            }
            if (current && search_cursor_moved_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
            // Where the control lives, dimmed and right-aligned: "Tab / Section".
            std::string crumb(menu_search::visible_label(text(menu_tab_labels[static_cast<int>(entry.tab)])));
            if (!entry.section.empty()) crumb += "  /  " + entry.section;
            const float crumb_width = ImGui::CalcTextSize(crumb.c_str()).x;
            const float window_x = ImGui::GetWindowPos().x - ImGui::GetScrollX();
            ImGui::SameLine(std::max(row_right - crumb_width, label_end - window_x + style.ItemSpacing.x * 2.0f));
            ImGui::TextDisabled("%s", crumb.c_str());
            ImGui::PopID();
        }
    }

    void jump_to_search_result(const SearchEntry& entry) {
        remember_search();
        menu_search::request_jump(static_cast<int>(entry.tab), entry.label);
        select_tab_ = entry.tab;
        search_query_[0] = '\0';
        search_clear_request_ = true;
        gta6master_log::write("Menu search: opened \"" + entry.label + "\".");
    }

    HRESULT draw() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        if (overlay_active_) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr auto overlay_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
            ImGui::Begin("gta6master-speedometer", nullptr, overlay_flags);
            if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
                const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
                ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
            } else {
                ImGui::TextDisabled("%s", text(Text::SpeedometerNoVehicle));
            }
            if (const auto condition = trainer_features::current_vehicle_engine_condition()) {
                const auto percent = std::min(100, static_cast<int>(
                    condition->current * 100.0f / condition->maximum + 0.5f));
                ImGui::SameLine();
                ImGui::Text(text(Text::VehicleEnginePercent), percent);
            }
            ImGui::End();
            ImGui::Render();
            constexpr float overlay_background[] = {0.071f, 0.078f, 0.094f, 1.0f};
            device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
            device_context_->ClearRenderTargetView(target_.Get(), overlay_background);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            return swap_chain_->Present(0, 0);
        }
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings;
        if (search_index_dirty_) rebuild_search_index();
        ImGui::Begin("gta6master", nullptr, flags);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) search_focus_request_ = true;
        const auto& style = ImGui::GetStyle();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.43f, 0.85f, 0.87f, 1.0f));
        ImGui::TextUnformatted(text(Text::AppTitle));
        ImGui::PopStyleColor();
        // Search box after the title; close button in the top-right corner with the hotkey hint
        // to its left. The hint gives way when the window is too narrow for both.
        const float close_size = ImGui::GetFrameHeight();
        const float close_x = ImGui::GetWindowWidth() - style.WindowPadding.x - close_size;
        ImGui::SameLine(0.0f, style.ItemSpacing.x * 3.0f);
        const float search_x = ImGui::GetCursorPosX();
        const float hint_x = close_x - style.ItemSpacing.x - ImGui::CalcTextSize(text(Text::MenuHotkeys)).x;
        float search_width = std::min(300.0f * dpi_scale_, hint_x - style.ItemSpacing.x * 3.0f - search_x);
        const bool show_hint = search_width >= 160.0f * dpi_scale_;
        if (!show_hint) search_width = std::min(300.0f * dpi_scale_, close_x - style.ItemSpacing.x - search_x);
        // A click on the search view takes the focus from the box, and with an empty box that would
        // hide the recent searches before the click reaches them. Hold the view from the first
        // frame of the click, using where the view was drawn last frame.
        if (search_view_shown_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            search_view_rect_.Contains(ImGui::GetIO().MousePos))
            search_view_hold_ = true;
        draw_search_box(std::max(60.0f * dpi_scale_, search_width));
        if (show_hint) {
            ImGui::SameLine(hint_x);
            ImGui::TextDisabled("%s", text(Text::MenuHotkeys));
        }
        ImGui::SameLine(close_x);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.20f, 0.20f, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
        if (ImGui::Button("X###CloseMenu", ImVec2(close_size, close_size))) close_requested_ = true;
        ImGui::PopStyleColor(3);
        {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            close_button_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
                static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(Text::CloseMenu));
        ImGui::Separator();
        const float footer_height = 38.0f * dpi_scale_;
        const float page_height = std::max(140.0f,
            ImGui::GetContentRegionAvail().y - footer_height - ImGui::GetStyle().ItemSpacing.y);
        ImGui::BeginChild("MenuPages", ImVec2(0.0f, page_height), ImGuiChildFlags_Borders);
        search_view_shown_ = search_view_visible();
        if (search_view_shown_) {
            const ImVec2 pos = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            search_view_rect_ = ImRect(pos.x, pos.y, pos.x + size.x, pos.y + size.y);
            draw_search_view();
        } else if (ImGui::BeginTabBar("Sections", ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i) {
                const auto tab = static_cast<MenuTab>(i);
                if (tab == MenuTab::Favorites && !favorites_tab_visible()) continue;
                const ImGuiTabItemFlags tab_flags = select_tab_ == tab ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(text(menu_tab_labels[i]), nullptr, tab_flags)) {
                    menu_search::set_scope(i);
                    draw_tab_contents(tab);
                    menu_search::set_scope(-1);
                    ImGui::EndTabItem();
                }
            }
            select_tab_ = MenuTab::Count;
            lua_scripts::draw_registered_tabs();
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::BeginChild("MenuStatus", ImVec2(0.0f, footer_height), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", text(game_features::status()));
        ImGui::EndChild();
        ImGui::End();
        if (search_view_hold_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) search_view_hold_ = false;
        ImGui::Render();

        constexpr float background[] = {0.071f, 0.078f, 0.094f, 1.0f};
        device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
        device_context_->ClearRenderTargetView(target_.Get(), background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return swap_chain_->Present(0, 0);
    }

    struct AutostartEntry {
        Option option;
        int attempts{};
        ULONGLONG next_try{};
    };

    HINSTANCE instance_;
    HWND window_{};
    std::vector<Option> favorites_;
    char search_query_[128]{};
    std::string search_last_query_;
    std::vector<std::string> recent_searches_;
    std::vector<SearchEntry> search_index_;
    std::size_t search_index_logged_{};
    bool search_index_dirty_{};
    bool search_box_active_{};
    bool search_focus_request_{};
    bool search_clear_request_{};
    bool search_view_hold_{};  // A click on the search view is in progress.
    bool search_view_shown_{}; // The search view replaced the tabs in the last frame,
    ImRect search_view_rect_{}; // at this screen rectangle.
    bool search_enter_{};      // Enter was pressed in the box this frame.
    bool search_cursor_moved_{};
    int search_cursor_{-1};    // Row picked with Up/Down; -1 for none.
    int search_row_count_{};
    MenuTab select_tab_{MenuTab::Count}; // Tab to open on the next frame after a jump.
    bool favorites_autostart_{};
    std::vector<AutostartEntry> autostart_pending_;
    ULONGLONG autostart_ready_since_{};
    ULONGLONG next_autostart_{};
    bool overlay_enabled_{};
    bool water_avoidance_disabled_{};
    bool street_finding_disabled_{};
    bool overlay_active_{};
    int wanted_level_{};
    int max_wanted_level_{5};
    int player_accuracy_{100};
    std::int64_t cash_amount_{999999};
    ULONGLONG next_health_refresh_{};
    ULONGLONG next_world_refresh_{};
    ULONGLONG next_location_load_{};
    std::vector<saved_locations::Location> locations_;
    std::string selected_location_;
    char location_name_[128]{};
    bool location_file_error_{};
    int clock_hour_{12};
    int clock_minute_{};
    int clock_preset_{};
    static constexpr Text clock_preset_keys_[]{Text::ClockPresetDawn, Text::ClockPresetMorning,
        Text::ClockPresetNoon, Text::ClockPresetAfternoon, Text::ClockPresetDusk, Text::ClockPresetMidnight};
    float wind_direction_{};
    float clock_speed_{1.0f};
    float world_area_radius_{30.0f};
    float teleport_step_{5.0f};
    float coordinate_x_{};
    float coordinate_y_{};
    float coordinate_z_{50.0f};
    float target_heading_{};
    bool coordinate_copy_pending_{};
    ULONGLONG coordinate_copy_started_{};
    int gravity_level_{};
    static constexpr Text gravity_level_keys_[]{Text::GravityNormal, Text::GravityLow,
        Text::GravityVeryLow, Text::GravityNone};
    float camera_shake_amplitude_{};
    float timecycle_strength_{1.0f};
    int world_explosion_type_{};
    float traffic_density_{1.0f};
    float pedestrian_density_{1.0f};
    float stamina_depletion_{1.0f};
    float noclip_speed_{10.0f};
    int progress_character_{};
    int attribute_ranks_[2][4]{{100, 100, 100, 100}, {100, 100, 100, 100}};
    int criminal_record_[2]{};
    int relationship_points_{50};
    static constexpr int spawn_view_favorites = -3;
    static constexpr int spawn_view_recent = -2;
    static constexpr int spawn_view_all = -1; // 0 and up: vehicle_spawn categories.
    static constexpr std::size_t recent_vehicle_limit = 12;
    int spawn_view_{spawn_view_all};
    std::uint64_t spawn_model_{}; // 0: nothing selected.
    std::vector<std::uint64_t> vehicle_favorites_;
    std::vector<std::uint64_t> recent_vehicles_;
    bool search_indexing_{};
    float paint_primary_[3]{0.78f, 0.08f, 0.08f};
    float paint_secondary_[3]{0.05f, 0.05f, 0.055f};
    bool paint_secondary_enabled_{};
    bool paint_spawned_{};
    char spawn_search_[128]{};
    char ped_model_name_[64]{};
    float spawn_distance_{6.0f};
    float vehicle_boost_speed_{40.0f};
    float vehicle_power_increase_{1.0f};
    float vehicle_max_speed_{80.0f};
    float vehicle_steer_bias_{};
    bool spawn_enter_vehicle_{};
    bool spawn_unlocked_{};
    int speed_unit_{1};
    hotkeys::Bindings hotkeys_{hotkeys::resolve({})};
    bool close_requested_{}; // Set by the X button in draw(), handled by run().
    bool paused_by_menu_{};  // The menu sent Esc to pause the game when it opened.
    const WeaponPreset* selected_weapon_{};
    int weapon_category_{-1};
    int weapon_ammo_amount_{30};
    std::size_t ammo_type_index_{};
    int ammo_type_amount_{250};
    std::size_t weapon_collection_index_{1};
    ImGuiTextFilter weapon_filter_;
    float stamina_recharge_{1.0f};
    float move_rate_{1.5f};
    float player_sweat_{};
    int player_max_health_{200};
    float health_recharge_multiplier_{1.0f};
    int player_opacity_{255};
    int player_vital_index_{};
    float player_vital_fraction_{1.0f};
    int vehicle_extra_id_{};
    int vehicle_light_mode_{};
    int vehicle_door_lock_{};
    bool vehicle_fullbeam_{};
    static constexpr Text vehicle_light_mode_keys_[]{Text::VehicleLightsNormal, Text::VehicleLightsOff,
        Text::VehicleLightsOn, Text::VehicleLightsOnThree};
    static constexpr Text vehicle_door_lock_keys_[]{Text::VehicleDoorLockNone, Text::VehicleDoorLockUnlocked,
        Text::VehicleDoorLockLocked, Text::VehicleDoorLockPlayer, Text::VehicleDoorLockPlayerInside};
    std::uint32_t selected_weather_{};
    bool class_registered_{};
    bool win32_ready_{};
    bool dx11_ready_{};
    bool chinese_font_available_{};
    bool japanese_font_available_{};
    bool arabic_font_available_{};
    i18n::Language language_{i18n::Language::English};
    int width_{};
    int height_{};
    int buffer_width_{};
    int buffer_height_{};
    float dpi_scale_{};
    ImGuiContext* context_{};
    ComPtr<IDXGISwapChain> swap_chain_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> device_context_;
    ComPtr<ID3D11RenderTargetView> target_;
};

DWORD run_session(HINSTANCE instance) {
    gta6master_log::initialize();
    gta6master_log::write("gta6master session started in runner PID " +
        std::to_string(GetCurrentProcessId()) + ".");
    const auto pid = GetCurrentProcessId();
    Handle map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, ipc_name(pid, L".state").c_str()));
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, ipc_name(pid, L".ready").c_str()));
    Handle stop(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, L".stop").c_str()));
    if (!map || !ready || !stop) {
        gta6master_log::write("Startup failed: loader IPC objects could not be opened.");
        gta6master_log::shutdown();
        return 1;
    }
    SessionView session(map.value, FILE_MAP_WRITE);
    if (!session.data) {
        gta6master_log::write("Startup failed: loader IPC memory could not be mapped.");
        gta6master_log::shutdown();
        return 1;
    }

    const auto report = [&](Startup status) {
        InterlockedExchange(&session.data->startup, static_cast<LONG>(status));
        SetEvent(ready.value);
    };
    const auto game = reinterpret_cast<HWND>(session.data->game_window);
    DWORD owner{};
    GetWindowThreadProcessId(game, &owner);
    if (owner != pid) {
        gta6master_log::write("Startup failed: game window owner does not match the runner PID.");
        report(Startup::InvalidWindow);
        gta6master_log::shutdown();
        return 1;
    }
    Menu menu(instance);
    if (!menu.initialize(game)) {
        gta6master_log::write("Startup failed: menu renderer initialization failed.");
        report(Startup::GraphicsError);
        gta6master_log::shutdown();
        return 1;
    }
    gta6master_log::write("gta6master menu initialized.");
    gta6master_log::install_exception_reporter();
    lua_scripts::initialize();
    if (!host_input::install(menu.window()))
        gta6master_log::write("Host foreground filter unavailable; the runner may keep reading input while the menu is focused.");
    report(Startup::Ready);
    // The loader can auto-inject before the game image is ready, so keep retrying for a while.
    std::atomic<bool> runtime_stop{};
    std::thread runtime_thread([&runtime_stop] {
        for (int attempt = 1; !native_invoker::initialize(); ++attempt) {
            if (attempt >= 60) {
                gta6master_log::write("Native runtime initialization gave up after 60 attempts.");
                return;
            }
            for (int slice = 0; slice < 30; ++slice) {
                if (runtime_stop.load()) return;
                Sleep(100);
            }
        }
    });
    menu.run(game, stop.value);
    runtime_stop.store(true);
    const bool host_input_restored = host_input::uninstall();
    lua_scripts::shutdown();
    if (runtime_thread.joinable()) runtime_thread.join();
    if (!game_features::shutdown()) gta6master_log::write("Timed out restoring temporary trainer settings before unload.");
    gta6master_log::write("gta6master menu session is stopping.");
    const bool stopped = native_invoker::shutdown() && host_input_restored;
    if (!stopped) gta6master_log::write("Hook shutdown failed; the DLL remains pinned.");
    gta6master_log::set_game_image(0, 0);
    gta6master_log::remove_exception_reporter();
    gta6master_log::shutdown();
    return stopped ? 0 : 2;
}

DWORD WINAPI session_thread(void* instance) {
    const auto module = static_cast<HINSTANCE>(instance);
    const auto result = run_session(module);
    if (result == 2) {
        HMODULE pinned{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&session_thread), &pinned);
    }
    FreeLibraryAndExitThread(module, result);
}

} // namespace

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Windows calls the worker after DLL_PROCESS_ATTACH returns. Keep all
        // window, graphics and session initialization outside the loader lock.
        const HANDLE thread = CreateThread(nullptr, 0, session_thread, instance, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
