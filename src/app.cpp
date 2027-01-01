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
#include "fitness_features.hpp"
#include "builtin_cheats.hpp"
#include "carried.hpp"
#include "build_list.hpp"
#include "ride_skip.hpp"
#include "mission_save.hpp"
#include "scooter_bros.hpp"
#include "scooter_delivery.hpp"
#include "bret_pickup.hpp"
#include "bret_lucia.hpp"
#include "tool_unlocks.hpp"
#include "pns_unlocks.hpp"
#include "loadout_anywhere_runtime.hpp"
#include "cheat_features.hpp"
#include "script_call.hpp"
#include "host_input.hpp"
#include "key_state.hpp"
#include "pad_filter.hpp"
#include "menu_search.hpp"
#include "hotkeys.hpp"
#include "ui_style.hpp"
#include "favorites.hpp"

#include <d3d11.h>
#include <xinput.h>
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
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <utility>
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

// Controller shortcut: hold RT (R2) and press D-pad Left to open or close the menu (RB + D-pad
// Left is the Kerosene mod's), B closes it, LB and RB switch tabs.
// D-pad Left does nothing on foot in the game. XInput is loaded on demand (like the ImGui
// backend), and a slot that reported no controller is only asked again every 2 s, because
// XInputGetState on an empty slot is slow. A PlayStation controller the runner reads over HID has
// no XInput device; the menu gets it from the game's own pad reading (pad_filter).
class Controller {
public:
    struct Buttons {
        bool toggle{};   // RT + D-pad Left went down this poll.
        bool back{};     // B went down this poll.
        int tab_step{};  // -1 or 1: LB or RB was tapped (released without another button).
        bool connected{};
        bool activity{};  // A button went down or the left stick moved this poll.
    };

    Buttons poll() {
        Buttons result;
        pad_ = XINPUT_GAMEPAD{};
        if (load()) {
            const auto now = GetTickCount64();
            for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
                auto& slot = slots_[user];
                if (!slot.connected && now < slot.next_probe) continue;
                XINPUT_STATE state{};
                if (get_state_(user, &state) != ERROR_SUCCESS) {
                    if (slot.connected) gta6master_log::write("Controller " + std::to_string(user) + " disconnected.");
                    slot.connected = false;
                    slot.next_probe = now + 2000;
                    continue;
                }
                if (!slot.connected) gta6master_log::write("Controller " + std::to_string(user) + " connected.");
                slot.connected = true;
                merge(state.Gamepad);
            }
        }
        // The pad the game reads (pad_filter): the runner may read a PlayStation pad itself, and
        // then no XInput controller exists for it.
        XINPUT_GAMEPAD game_pad{};
        const bool game_connected = pad_filter::latest(game_pad);
        if (game_connected) merge(game_pad);
        if (game_connected != game_pad_connected_) {
            gta6master_log::write(game_connected ? "Controller: the game's pad (GameInput) is available to the menu."
                                                 : "Controller: the game stopped reading a pad.");
            game_pad_connected_ = game_connected;
        }
        const WORD buttons = pad_.wButtons;
        result.connected = game_connected ||
            std::any_of(std::begin(slots_), std::end(slots_), [](const Slot& slot) { return slot.connected; });
        connected_ = result.connected;
        const bool toggle = pad_.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD && (buttons & XINPUT_GAMEPAD_DPAD_LEFT);
        const bool back = (buttons & XINPUT_GAMEPAD_B) != 0;
        result.toggle = toggle && !previous_toggle_;
        result.back = back && !previous_back_;
        previous_toggle_ = toggle;
        previous_back_ = back;
        if (bumper_released(lb_, buttons, XINPUT_GAMEPAD_LEFT_SHOULDER)) result.tab_step = -1;
        if (bumper_released(rb_, buttons, XINPUT_GAMEPAD_RIGHT_SHOULDER)) result.tab_step = 1;
        result.activity = (buttons & ~previous_buttons_) != 0 ||
            std::abs(static_cast<int>(pad_.sThumbLX)) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
            std::abs(static_cast<int>(pad_.sThumbLY)) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
        // The D-pad repeats at a pad-friendly pace: ImGui's own repeat (after 0.2 s, 25 steps a
        // second) ran through the list too fast. ImGui only ever sees single presses. Up and Down
        // (moving through a list) repeat faster than Left and Right (adjusting a slider).
        const auto now = GetTickCount64();
        for (std::size_t i = 0; i < std::size(kDpad); ++i) {
            const WORD mask = kDpad[i].second;
            if (!(buttons & mask)) continue;
            const bool vertical = (mask & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN)) != 0;
            if (!(previous_buttons_ & mask)) {
                dpad_pulses_ |= mask;
                dpad_next_[i] = now + (vertical ? kDpadVerticalDelayMs : kDpadRepeatDelayMs);
            } else if (now >= dpad_next_[i]) {
                dpad_pulses_ |= mask;
                dpad_next_[i] = now + (vertical ? kDpadVerticalIntervalMs : kDpadRepeatIntervalMs);
            }
        }
        previous_buttons_ = buttons;
        return result;
    }

    // Drops D-pad presses not yet given to ImGui (the open combo's D-pad Left is not a move).
    void discard_navigation() noexcept { dpad_pulses_ = 0; }

    [[nodiscard]] bool connected() const noexcept { return connected_; }

    // Feeds the merged pad of the last poll to ImGui. The Win32 backend's own gamepad code is
    // compiled out (IMGUI_IMPL_WIN32_DISABLE_GAMEPAD): it only reads XInput slot 0, and two
    // sources for the same keys would fight. Call between the backend's NewFrame and ImGui's.
    void feed_imgui(ImGuiIO& io, bool active) {
        const WORD pulses = std::exchange(dpad_pulses_, WORD{});
        if (!connected_) {
            io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
            return;
        }
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        const XINPUT_GAMEPAD pad = active ? pad_ : XINPUT_GAMEPAD{};  // Inactive: release every key.
        const auto button = [&](ImGuiKey key, WORD mask) { io.AddKeyEvent(key, (pad.wButtons & mask) != 0); };
        const auto analog = [&](ImGuiKey key, float value, float dead, float full) {
            const float normalized = std::clamp((value - dead) / (full - dead), 0.0f, 1.0f);
            io.AddKeyAnalogEvent(key, normalized > 0.10f, normalized);
        };
        button(ImGuiKey_GamepadStart, XINPUT_GAMEPAD_START);
        button(ImGuiKey_GamepadBack, XINPUT_GAMEPAD_BACK);
        button(ImGuiKey_GamepadFaceLeft, XINPUT_GAMEPAD_X);
        button(ImGuiKey_GamepadFaceRight, XINPUT_GAMEPAD_B);
        button(ImGuiKey_GamepadFaceUp, XINPUT_GAMEPAD_Y);
        button(ImGuiKey_GamepadFaceDown, XINPUT_GAMEPAD_A);
        // A press and its release in one frame: ImGui's input queue spreads them over two frames.
        for (const auto& [key, mask] : kDpad) {
            if (!active || !(pulses & mask)) continue;
            io.AddKeyEvent(key, true);
            io.AddKeyEvent(key, false);
        }
        button(ImGuiKey_GamepadL1, XINPUT_GAMEPAD_LEFT_SHOULDER);
        button(ImGuiKey_GamepadR1, XINPUT_GAMEPAD_RIGHT_SHOULDER);
        button(ImGuiKey_GamepadL3, XINPUT_GAMEPAD_LEFT_THUMB);
        button(ImGuiKey_GamepadR3, XINPUT_GAMEPAD_RIGHT_THUMB);
        constexpr float trigger_dead = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        analog(ImGuiKey_GamepadL2, pad.bLeftTrigger, trigger_dead, 255.0f);
        analog(ImGuiKey_GamepadR2, pad.bRightTrigger, trigger_dead, 255.0f);
        constexpr float dead = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
        analog(ImGuiKey_GamepadLStickLeft, -static_cast<float>(pad.sThumbLX), dead, 32768.0f);
        analog(ImGuiKey_GamepadLStickRight, pad.sThumbLX, dead, 32767.0f);
        analog(ImGuiKey_GamepadLStickUp, pad.sThumbLY, dead, 32767.0f);
        analog(ImGuiKey_GamepadLStickDown, -static_cast<float>(pad.sThumbLY), dead, 32768.0f);
        analog(ImGuiKey_GamepadRStickLeft, -static_cast<float>(pad.sThumbRX), dead, 32768.0f);
        analog(ImGuiKey_GamepadRStickRight, pad.sThumbRX, dead, 32767.0f);
        analog(ImGuiKey_GamepadRStickUp, pad.sThumbRY, dead, 32767.0f);
        analog(ImGuiKey_GamepadRStickDown, -static_cast<float>(pad.sThumbRY), dead, 32768.0f);
    }

private:
    void merge(const XINPUT_GAMEPAD& pad) {
        const auto keep_larger = [](SHORT& merged, SHORT value) {
            if (std::abs(static_cast<int>(value)) > std::abs(static_cast<int>(merged))) merged = value;
        };
        pad_.wButtons |= pad.wButtons;
        pad_.bLeftTrigger = std::max(pad_.bLeftTrigger, pad.bLeftTrigger);
        pad_.bRightTrigger = std::max(pad_.bRightTrigger, pad.bRightTrigger);
        keep_larger(pad_.sThumbLX, pad.sThumbLX);
        keep_larger(pad_.sThumbLY, pad.sThumbLY);
        keep_larger(pad_.sThumbRX, pad.sThumbRX);
        keep_larger(pad_.sThumbRY, pad.sThumbRY);
    }

    // A bumper switches tabs when it is released, and only when no other button went down while
    // it was held: ImGui uses both bumpers as slower/faster modifiers while a slider is adjusted
    // with the D-pad.
    struct Bumper {
        bool held{true};   // Held while the trainer loads: not a press.
        bool chord{true};
    };

    bool bumper_released(Bumper& bumper, WORD buttons, WORD mask) {
        const bool down = (buttons & mask) != 0;
        const bool others_pressed = (buttons & ~previous_buttons_ & ~mask) != 0;
        bool released = false;
        if (down) {
            bumper.chord = bumper.held ? (bumper.chord || others_pressed) : others_pressed;
        } else if (bumper.held) {
            released = !bumper.chord;
        }
        bumper.held = down;
        return released;
    }

    using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    struct Slot {
        bool connected{};
        ULONGLONG next_probe{};
    };

    bool load() {
        if (get_state_) return true;
        if (load_failed_) return false;
        for (const auto* name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            if (const auto module = LoadLibraryW(name)) {
                get_state_ = reinterpret_cast<GetStateFn>(GetProcAddress(module, "XInputGetState"));
                if (get_state_) return true;
                FreeLibrary(module);
            }
        }
        load_failed_ = true;
        gta6master_log::write("XInput is not available; the controller shortcut only sees the pad the game reads.");
        return false;
    }

    GetStateFn get_state_{};
    bool load_failed_{};
    Slot slots_[XUSER_MAX_COUNT]{};
    bool previous_toggle_{true};  // A combo held while the trainer loads is not a press.
    bool previous_back_{true};
    WORD previous_buttons_{};
    static constexpr std::pair<ImGuiKey, WORD> kDpad[]{
        {ImGuiKey_GamepadDpadLeft, XINPUT_GAMEPAD_DPAD_LEFT}, {ImGuiKey_GamepadDpadRight, XINPUT_GAMEPAD_DPAD_RIGHT},
        {ImGuiKey_GamepadDpadUp, XINPUT_GAMEPAD_DPAD_UP}, {ImGuiKey_GamepadDpadDown, XINPUT_GAMEPAD_DPAD_DOWN}};
    static constexpr ULONGLONG kDpadRepeatDelayMs = 350;
    static constexpr ULONGLONG kDpadRepeatIntervalMs = 100;
    static constexpr ULONGLONG kDpadVerticalDelayMs = 250;
    static constexpr ULONGLONG kDpadVerticalIntervalMs = 60;
    ULONGLONG dpad_next_[std::size(kDpad)]{};
    WORD dpad_pulses_{};
    XINPUT_GAMEPAD pad_{};  // Merged state of the last poll.
    bool connected_{};
    bool game_pad_connected_{};
    Bumper lb_;
    Bumper rb_;
};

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
    Text::CopyCoordinatesHotkey, Text::GoToCoordinatesHotkey, Text::ReloadTrainerHotkey};
static_assert(std::size(hotkey_labels) == hotkeys::kActionCount);
// Issue #9: noclip lives in the Kerosene mod; the Player tab links to it.
constexpr const char* kKeroseneUrl = "https://github.com/ACDevkit/Kerosene";

// "$1,234,567"
std::string dollars(std::int64_t amount) {
    auto digits = std::to_string(amount < 0 ? -amount : amount);
    for (auto at = digits.size(); at > 3; at -= 3) digits.insert(at - 3, ",");
    return (amount < 0 ? "-$" : "$") + digits;
}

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

// A REG_SZ value of HKCU\Software\gta6master; empty when it is missing.
std::wstring text_setting(const wchar_t* name) {
    wchar_t value[1024]{};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr, value,
        &size) == ERROR_SUCCESS ? value : L"";
}

// A file's last-write time as a FILETIME count; 0 when there is no file.
std::uint64_t file_time(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime;
}

// "YYYY-MM-DD HH:MM[:SS]" in local time; empty for a time of 0.
std::string local_time_text(std::uint64_t time, bool seconds) {
    const FILETIME file{static_cast<DWORD>(time), static_cast<DWORD>(time >> 32)};
    SYSTEMTIME utc{}, local{};
    if (!time || !FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
        return {};
    char text[32]{};
    const int length = std::snprintf(text, sizeof(text), "%04u-%02u-%02u %02u:%02u", local.wYear, local.wMonth,
        local.wDay, local.wHour, local.wMinute);
    if (seconds) std::snprintf(text + length, sizeof(text) - length, ":%02u", local.wSecond);
    return text;
}

// The worktrees of the main checkout `root`.
std::vector<std::wstring> worktree_folders(const std::wstring& root) {
    namespace fs = std::filesystem;
    std::vector<std::wstring> folders;
    if (root.empty()) return folders;
    std::error_code error;
    for (fs::directory_iterator entry(fs::path(root) / L".git" / L"worktrees", error), end; !error && entry != end;
         entry.increment(error)) {
        std::ifstream file(entry->path() / L"gitdir", std::ios::binary);
        std::string line;
        if (!std::getline(file, line)) continue;
        const auto folder = wide_text(build_list::worktree_of(line));
        // A relative path starts at the folder that holds the gitdir file.
        if (!folder.empty()) folders.push_back((entry->path() / folder).lexically_normal().wstring());
    }
    return folders;
}

// On/off options that can be starred as favorites and switched on at startup.
// The id is persisted in the registry; never rename an existing id.
enum class Option {
    GodMode, KeepVitals, DisableSpecialAbility, OneShotKill, TeleportGun, AutoWalk, DrunkEffect,
    FirstPerson, InfiniteFocus, FastRun, NoGravity, EntityNoGravity, NoRagdoll, Invisible,
    InfiniteBreath, AutoHeal, NoDamage, FreezePosition, NoCollision, OnlyPlayerDamage,
    InfiniteStamina, NeverWanted, DisableWantedSystem, EveryoneIgnore, PoliceIgnore,
    AutoRepair, InfiniteFuel, AutoUpright, VehicleNoGravity, VehicleInvisible, BulletproofTyres,
    VehicleInvincible, Nitro, InfiniteAmmoAllWeapons, KeepWeaponsOnDeath, AutoRefillAmmo,
    InfiniteAmmoClip, InfiniteAmmo, AutoWaypoint, FollowSystemClock, ClockPause, RandomPedsFlee,
    NoRandomPolice, NoRandomTrains, NoRandomBoats, PauseGame, Blackout, GameSpeed,
    DisableStrengthDecay, DisableCardioDecay, DisableHunger, DisableTiredness,
    DisableStrengthCooldown, DisableCardioCooldown,
    CheatsKeepSavingAndProgress, CheatsUnlockBeforeStoryEnd, CheatsUnlockAll,
    CheatNoFallDamage, CheatIncendiaryAmmo, CheatExplosiveShotgun,
    CheatFilter00, CheatFilter01, CheatFilter02, CheatFilter03, CheatFilter04, CheatFilter05, CheatFilter06,
    CheatFilter07, CheatFilter08, CheatFilter09, CheatFilter10, CheatFilter11, CheatFilter12, CheatFilter13,
    CheatFilter14, CheatFilter15,
    CheatAttackForce, CheatVehicleForce, CheatExplodingBalls, CheatExplodingBottles, AutoSkipJourney, ScooterBrosCredits,
    BetterScooterDelivery,
    BretPickupCooldown,
    BretPickupLucia,
    LoadoutAnywhere, LoadoutOutfits,
    LockLuciaProfile, LockJasonProfile, LockRelationship,
    SaveDuringMissions,
    Count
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
#define BUILTIN_CHEAT_TOGGLE(option, id, label, toggle) \
    {option, id, label, [] { return builtin_cheats::toggle_available(toggle); }, \
        [] { return builtin_cheats::toggle_enabled(toggle); }, \
        [](bool value) { return builtin_cheats::set_toggle(toggle, value); }}
#define SLOT_CHEAT_TOGGLE(option, id, label, cheat) \
    {option, id, label, [] { return builtin_cheats::slot_cheats_available(); }, \
        [] { return builtin_cheats::slot_cheat_shown(cheat); }, \
        [](bool value) { return builtin_cheats::set_slot_cheat(cheat, value); }}
#define BUILTIN_CHEAT_FILTER(n, number) \
    BUILTIN_CHEAT_TOGGLE(Option::CheatFilter##n, "cheat_filter_" #n, Text::CheatFilter##n, \
        builtin_cheats::filter_toggle(number))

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
        [] { return gf::infinite_focus_available(); }, [] { return gf::infinite_focus_enabled(); },
        [](bool value) { return gf::set_infinite_focus_enabled(value); }},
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
    // In-Game Cheats page: the game's built-in cheats as stackable toggles (src/builtin_cheats.cpp).
    BUILTIN_CHEAT_TOGGLE(Option::CheatNoFallDamage, "cheat_no_fall_damage", Text::CheatNoFallDamage,
        builtin_cheats::Toggle::NoFallDamage),
    BUILTIN_CHEAT_TOGGLE(Option::CheatIncendiaryAmmo, "cheat_incendiary_ammo", Text::CheatIncendiaryAmmo,
        builtin_cheats::Toggle::IncendiaryAmmo),
    BUILTIN_CHEAT_TOGGLE(Option::CheatExplosiveShotgun, "cheat_explosive_shotgun", Text::CheatExplosiveShotgun,
        builtin_cheats::Toggle::ExplosiveShotgun),
    BUILTIN_CHEAT_FILTER(00, 0), BUILTIN_CHEAT_FILTER(01, 1), BUILTIN_CHEAT_FILTER(02, 2),
    BUILTIN_CHEAT_FILTER(03, 3), BUILTIN_CHEAT_FILTER(04, 4), BUILTIN_CHEAT_FILTER(05, 5),
    BUILTIN_CHEAT_FILTER(06, 6), BUILTIN_CHEAT_FILTER(07, 7), BUILTIN_CHEAT_FILTER(08, 8),
    BUILTIN_CHEAT_FILTER(09, 9), BUILTIN_CHEAT_FILTER(10, 10), BUILTIN_CHEAT_FILTER(11, 11),
    BUILTIN_CHEAT_FILTER(12, 12), BUILTIN_CHEAT_FILTER(13, 13), BUILTIN_CHEAT_FILTER(14, 14),
    BUILTIN_CHEAT_FILTER(15, 15),
    // The four slot cheats: at most one is on; ticking another one switches (src/builtin_cheats.cpp).
    SLOT_CHEAT_TOGGLE(Option::CheatAttackForce, "cheat_attack_force", Text::CheatAttackForce,
        builtin_cheats::SlotCheat::AttackForce),
    SLOT_CHEAT_TOGGLE(Option::CheatVehicleForce, "cheat_vehicle_force", Text::CheatVehicleForce,
        builtin_cheats::SlotCheat::VehicleForce),
    SLOT_CHEAT_TOGGLE(Option::CheatExplodingBalls, "cheat_exploding_balls", Text::CheatExplodingBalls,
        builtin_cheats::SlotCheat::ExplodingBalls),
    SLOT_CHEAT_TOGGLE(Option::CheatExplodingBottles, "cheat_exploding_bottles", Text::CheatExplodingBottles,
        builtin_cheats::SlotCheat::ExplodingBottles),
    {Option::AutoSkipJourney, "auto_skip_journey", Text::AutoSkipJourney,
        [] { return ride_skip::available(); }, [] { return ride_skip::enabled(); },
        [](bool value) { return ride_skip::set_enabled(value); }},
    {Option::ScooterBrosCredits, "scooter_bros_credits", Text::ScooterBrosCredits,
        [] { return scooter_bros::available(); }, [] { return scooter_bros::enabled(); },
        [](bool value) { return scooter_bros::set_enabled(value); }},
    {Option::BetterScooterDelivery, "better_scooter_delivery", Text::BetterScooterDelivery,
        [] { return scooter_delivery::available(); }, [] { return scooter_delivery::enabled(); },
        [](bool value) { return scooter_delivery::set_enabled(value); }},
    {Option::BretPickupCooldown, "no_bret_pickup_cooldown", Text::BretPickupCooldown,
        [] { return bret_pickup::available(); }, [] { return bret_pickup::enabled(); },
        [](bool value) { return bret_pickup::set_enabled(value); }},
    {Option::BretPickupLucia, "bret_pickups_as_lucia", Text::BretPickupLucia,
        [] { return bret_lucia::available(); }, [] { return bret_lucia::enabled(); },
        [](bool value) { return bret_lucia::set_enabled(value); }},
    // Patches gamemodes bytecode in memory (src/loadout_anywhere.hpp).
    {Option::LoadoutAnywhere, "loadout_anywhere", Text::LoadoutAnywhere,
        [] { return loadout_anywhere::available(); },
        [] { return loadout_anywhere::enabled(loadout_anywhere::Toggle::Weapons); },
        [](bool value) { return loadout_anywhere::set_enabled(loadout_anywhere::Toggle::Weapons, value); }},
    {Option::LoadoutOutfits, "loadout_outfits", Text::LoadoutOutfits,
        [] { return loadout_anywhere::available(); },
        [] { return loadout_anywhere::enabled(loadout_anywhere::Toggle::Outfits); },
        [](bool value) { return loadout_anywhere::set_enabled(loadout_anywhere::Toggle::Outfits, value); }},
    {Option::LockLuciaProfile, "lock_lucia_profile", Text::LockLuciaProfile,
        [] { return player_progress::criminal_record_available(); },
        [] { return player_progress::criminal_lock_enabled(0); },
        [](bool value) { return player_progress::set_criminal_lock(0, value); }},
    {Option::LockJasonProfile, "lock_jason_profile", Text::LockJasonProfile,
        [] { return player_progress::criminal_record_available(); },
        [] { return player_progress::criminal_lock_enabled(1); },
        [](bool value) { return player_progress::set_criminal_lock(1, value); }},
    {Option::LockRelationship, "lock_relationship", Text::LockRelationship,
        [] { return player_progress::relationship_available(); },
        [] { return player_progress::relationship_lock_enabled(); },
        [](bool value) { return player_progress::set_relationship_lock(value); }},
    {Option::SaveDuringMissions, "save_during_missions", Text::SaveDuringMissions,
        [] { return mission_save::available(); }, [] { return mission_save::enabled(); },
        [](bool value) { return mission_save::set_enabled(value); }},
};

#undef TRAINER_TOGGLE
#undef POLICY_TOGGLE
#undef RANDOM_WORLD_TOGGLE
#undef BUILTIN_CHEAT_TOGGLE
#undef BUILTIN_CHEAT_FILTER
#undef SLOT_CHEAT_TOGGLE

constexpr bool option_specs_ordered() {
    if (std::size(option_specs) != static_cast<std::size_t>(Option::Count)) return false;
    for (std::size_t i = 0; i < std::size(option_specs); ++i)
        if (static_cast<std::size_t>(option_specs[i].option) != i) return false;
    return true;
}
static_assert(option_specs_ordered(), "option_specs must list every Option in enum order");

// The slot cheat an option stands for (None for every other option). Autostart turns on a slot-cheat
// favorite only when no earlier favorite conflicts with it (builtin_cheats::autostart_slot_keep, which
// uses slot_cheat_exclusive), so it never switches between them: Exploding Bottles runs beside the
// others, and Attack Force and Vehicle Force run together, while their patches are available.
constexpr builtin_cheats::SlotCheat slot_cheat_of_option(Option option) {
    switch (option) {
    case Option::CheatAttackForce: return builtin_cheats::SlotCheat::AttackForce;
    case Option::CheatVehicleForce: return builtin_cheats::SlotCheat::VehicleForce;
    case Option::CheatExplodingBalls: return builtin_cheats::SlotCheat::ExplodingBalls;
    case Option::CheatExplodingBottles: return builtin_cheats::SlotCheat::ExplodingBottles;
    default: return builtin_cheats::SlotCheat::None;
    }
}

// Menu tabs in display order. Search results and jumps refer to tabs by this value.
// Menu categories in display order (the sidebar rows). Search results and jumps refer to them by this value;
// nothing persisted stores it.
enum class MenuTab { Favorites, Player, Vehicle, Weapons, InGameCheats, Teleport, World, Progress, Scripts, Settings, Count };

constexpr Text menu_tab_labels[]{Text::FavoritesTab, Text::PlayerTab, Text::VehicleTab, Text::WeaponsTab,
    Text::InGameCheatsTab, Text::MapTab, Text::WorldTab, Text::AttributesTab, Text::ScriptsTab, Text::SettingsTab};
static_assert(std::size(menu_tab_labels) == static_cast<std::size_t>(MenuTab::Count));

// Tabs the search indexes, in result order. Favorites comes last so options keep their own tab.
constexpr MenuTab searchable_tabs[]{MenuTab::Player, MenuTab::Vehicle, MenuTab::Weapons, MenuTab::InGameCheats,
    MenuTab::Teleport, MenuTab::World, MenuTab::Progress, MenuTab::Scripts, MenuTab::Settings, MenuTab::Favorites};

constexpr std::size_t recent_search_limit = 8;

// A searchable control, recorded from the drawn tabs.
struct SearchEntry {
    MenuTab tab{};
    std::string label;
    std::string section;
    std::string header; // Collapsing header the control sits under, opened by a jump.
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

// Set while a frame is drawn when the focused item can be a favorite (for the footer's hints).
bool pad_favorite_focused = false;

// Controller: Y (Triangle) on the item the D-pad is on adds it to or removes it from the
// favorites. ImGui gives Y no meaning on checkboxes, list rows and buttons.
bool pad_favorite_pressed() {
    if (!ImGui::IsItemFocused()) return false;
    pad_favorite_focused = true;
    return ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false);
}

// Window and child outlines stay quiet: the strong border colour is for control frames, and pushing
// the soft one only around the Begin call keeps it from reaching the contents.
bool begin_child(const char* id, const ImVec2& size, ImGuiChildFlags child_flags, ImGuiWindowFlags flags = 0) {
    ImGui::PushStyleColor(ImGuiCol_Border, ui_style::kBorderQuiet);
    const bool open = ImGui::BeginChild(id, size, child_flags, flags);
    ImGui::PopStyleColor();
    return open;
}

bool begin_window(const char* name, bool* open, ImGuiWindowFlags flags) {
    ImGui::PushStyleColor(ImGuiCol_Border, ui_style::kBorderQuiet);
    const bool visible = ImGui::Begin(name, open, flags);
    ImGui::PopStyleColor();
    return visible;
}

// The star's drawn width is 0.685 of its square. The glyph sits on the square's left edge, so the star's
// visible edge lines up with the page's content edge (buttons and text start there too).
constexpr float kStarOuter = 0.36f;
constexpr float kStarHalfWidth = 0.9511f * kStarOuter; // sin(72 degrees) times the outer radius.

// Space to put after the star's square so its visible edge is 8 px from the next item.
float star_gap() {
    const float size = ImGui::GetFrameHeight();
    const float visible = size * kStarHalfWidth * 2.0f;
    return std::max(0.0f, ui_style::kSpaceS * ImGui::GetStyle().FontScaleDpi - (size - visible));
}

// A five-pointed star around `center`, filled or as an outline.
void draw_star(ImDrawList* draw, ImVec2 center, float outer, bool filled, ImU32 color) {
    const float inner = outer * 0.42f;
    ImVec2 points[10];
    for (int i = 0; i < 10; ++i) {
        const float angle = -1.5707963f + static_cast<float>(i) * 0.6283185f;
        const float radius = (i % 2 == 0) ? outer : inner;
        points[i] = ImVec2(center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius);
    }
    if (filled) {
        const ImVec2 pentagon[]{points[1], points[3], points[5], points[7], points[9]};
        draw->AddConvexPolyFilled(pentagon, 5, color);
        for (int i = 0; i < 10; i += 2)
            draw->AddTriangleFilled(points[(i + 9) % 10], points[i], points[i + 1], color);
    } else {
        draw->AddPolyline(points, 10, color, ImDrawFlags_Closed, 1.3f);
    }
}

// Draws a clickable star; filled when the option is a favorite. Returns true when clicked.
bool favorite_star(bool favorite, const char* tooltip) {
    const float size = ImGui::GetFrameHeight();
    const bool clicked = ImGui::InvisibleButton("##favorite", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetTooltip("%s", tooltip);
    const auto min = ImGui::GetItemRectMin();
    const ImVec2 center(min.x + size * kStarHalfWidth, min.y + size * 0.5f);
    const ImVec4 color = favorite ? (hovered ? ImVec4(1.0f, 0.86f, 0.42f, 1.0f) : ImVec4(0.96f, 0.76f, 0.26f, 1.0f))
                                  : (hovered ? ImVec4(0.96f, 0.76f, 0.26f, 1.0f) : ImVec4(0.28f, 0.33f, 0.40f, 1.0f));
    draw_star(ImGui::GetWindowDrawList(), center, size * kStarOuter, favorite, ImGui::GetColorU32(color));
    return clicked;
}

// ImGui drag-and-drop payload type for reordering favorite options (the option id, NUL-terminated).
constexpr char kFavoriteDragPayload[] = "gta6master.favorite";

// The drag handle of a favorite row: two columns of three dots, centred in its rectangle.
void draw_grip(ImVec2 min, ImVec2 size, bool hot) {
    const float radius = std::max(1.0f, size.y * 0.06f);
    const float step = radius * 3.2f;
    const ImVec2 center(min.x + size.x * 0.5f, min.y + size.y * 0.5f);
    const ImU32 color = ImGui::GetColorU32(hot ? ui_style::kAccent : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    auto* draw = ImGui::GetWindowDrawList();
    for (int column = 0; column < 2; ++column)
        for (int row = -1; row <= 1; ++row)
            draw->AddCircleFilled(ImVec2(center.x + (column == 0 ? -0.5f : 0.5f) * step, center.y + row * step),
                radius, color);
}

// A square button with a play sign: filled on the "on" colour when `on`, an outline otherwise.
bool startup_button(bool on, const char* tooltip) {
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, ui_style::kOn);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui_style::kOnHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui_style::kOnActive);
    }
    const float size = ImGui::GetFrameHeight();
    const bool clicked = ImGui::Button("##startup", ImVec2(size, size));
    if (on) ImGui::PopStyleColor(3);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tooltip);
    const auto min = ImGui::GetItemRectMin();
    const float half = size * 0.2f;
    const ImVec2 a(min.x + size * 0.5f - half * 0.8f, min.y + size * 0.5f - half);
    const ImVec2 b(a.x, min.y + size * 0.5f + half);
    const ImVec2 c(min.x + size * 0.5f + half, min.y + size * 0.5f);
    const ImU32 color = ImGui::GetColorU32(on ? ui_style::kCheckMark : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    auto* draw = ImGui::GetWindowDrawList();
    if (on) draw->AddTriangleFilled(a, b, c, color);
    else draw->AddTriangle(a, b, c, color, std::max(1.0f, size * 0.05f));
    return clicked;
}

// Wanted stars as the game draws them: filled white up to `level`, outlined after. `level` empty: all
// outlined (the value is not known). Returns the star the user clicked (1 to `count`), else 0.
int wanted_stars(const char* id, std::optional<int> level, int count, bool enabled) {
    const float size = ImGui::GetFrameHeight();
    const float gap = std::max(1.0f, 2.0f * ImGui::GetStyle().FontScaleDpi);
    int clicked = 0;
    ImGui::PushID(id);
    ImGui::BeginDisabled(!enabled);
    for (int star = 1; star <= count; ++star) {
        if (star > 1) ImGui::SameLine(0.0f, gap);
        ImGui::PushID(star);
        if (ImGui::InvisibleButton("##star", ImVec2(size, size))) clicked = star;
        ImGui::PopID();
        const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const bool filled = level && star <= *level;
        const auto min = ImGui::GetItemRectMin();
        ImVec4 color = hovered ? ui_style::kAccent :
            filled ? ImVec4(0.91f, 0.94f, 0.98f, 1.0f) : ui_style::kBorderStrong;
        if (!enabled) color.w *= 0.5f;
        draw_star(ImGui::GetWindowDrawList(), ImVec2(min.x + size * 0.5f, min.y + size * 0.5f), size * 0.45f,
            filled, ImGui::GetColorU32(color));
    }
    ImGui::EndDisabled();
    ImGui::PopID();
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
    // `session` is null when no loader started the trainer (the UI preview).
    explicit Menu(HINSTANCE instance, const Session* session = nullptr)
        : instance_(instance), session_(session),
          reload_event_(session ? OpenEventW(EVENT_MODIFY_STATE, FALSE,
              ipc_name(GetCurrentProcessId(), reload_suffix).c_str()) : nullptr),
          can_reload_(static_cast<bool>(reload_event_)) {}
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
        // Layered for the menu opacity setting (whole-window alpha; works with the blt-model swap chain).
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, gta6master_window_class,
            i18n::wide(language_, Text::AppTitle),
            WS_POPUP, 0, 0, width_, height_, game, nullptr, instance_, nullptr);
        if (!window_) return false;
        apply_opacity();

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
        load_fonts();
        refresh_language();
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.FontScaleDpi = dpi_scale_;
        style.FontSizeBase = 16.0f;
        // The spacing scale is in ui_style.hpp: 4, 8, 12, 16, 24. Rows are 32 px apart (26 px frame + 6).
        style.WindowPadding = ImVec2(ui_style::kSpaceL, ui_style::kSpaceL);
        style.ItemSpacing = ImVec2(8, 6);
        style.ItemInnerSpacing = ImVec2(8, 6);
        style.FramePadding = ImVec2(10, 5);
        style.CellPadding = ImVec2(10, 5);
        style.IndentSpacing = 18;
        style.ScrollbarSize = 10;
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
        style.FrameBorderSize = 1;
        style.Colors[ImGuiCol_Text] = ImVec4(0.91f, 0.94f, 0.98f, 1.0f);
        style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.54f, 0.63f, 1.0f);
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.067f, 0.086f, 1.0f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.071f, 0.086f, 0.110f, 1.0f);
        style.Colors[ImGuiCol_PopupBg] = ImVec4(0.086f, 0.102f, 0.129f, 0.98f);
        style.Colors[ImGuiCol_Border] = ui_style::kBorderStrong;
        style.Colors[ImGuiCol_Separator] = ImVec4(0.18f, 0.23f, 0.30f, 0.85f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.17f, 0.22f, 1.0f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.17f, 0.23f, 0.30f, 1.0f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.28f, 0.37f, 1.0f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.16f, 0.24f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.21f, 0.33f, 0.43f, 1.0f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.26f, 0.43f, 0.54f, 1.0f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.11f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.17f, 0.29f, 0.36f, 1.0f);
        style.Colors[ImGuiCol_Tab] = ImVec4(0.08f, 0.11f, 0.15f, 1.0f);
        style.Colors[ImGuiCol_TabHovered] = ImVec4(0.19f, 0.34f, 0.43f, 1.0f);
        style.Colors[ImGuiCol_TabSelected] = ImVec4(0.16f, 0.30f, 0.38f, 1.0f);
        style.Colors[ImGuiCol_TabDimmed] = ImVec4(0.07f, 0.09f, 0.12f, 1.0f);
        style.Colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.10f, 0.16f, 0.21f, 1.0f);
        style.Colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.28f, 0.77f, 0.82f, 1.0f);
        style.Colors[ImGuiCol_CheckMark] = ui_style::kAccent; // Radio buttons; ticked boxes use kCheckMark.
        style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.28f, 0.68f, 0.75f, 1.0f);
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.42f, 0.83f, 0.86f, 1.0f);
        // Tables and scrollbars use the same blue-grey as the frames, not ImGui's neutral greys.
        style.Colors[ImGuiCol_TableHeaderBg] = ImVec4(0.13f, 0.17f, 0.22f, 1.0f);
        style.Colors[ImGuiCol_TableBorderStrong] = ImVec4(0.18f, 0.23f, 0.30f, 0.85f);
        style.Colors[ImGuiCol_TableBorderLight] = ImVec4(0.14f, 0.19f, 0.25f, 0.85f);
        style.Colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        style.Colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.11f, 0.15f, 0.20f, 0.55f);
        style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.22f, 0.29f, 0.38f, 1.0f);
        style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.29f, 0.38f, 0.49f, 1.0f);
        style.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.36f, 0.47f, 0.60f, 1.0f);
        style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.28f, 0.77f, 0.82f, 0.8f);
        style.ScaleAllSizes(dpi_scale_);
        win32_ready_ = ImGui_ImplWin32_Init(window_);
        dx11_ready_ = win32_ready_ && ImGui_ImplDX11_Init(device_.Get(), device_context_.Get());
        return dx11_ready_;
    }

    // Call outside a frame.
    void load_fonts() {
        auto& io = ImGui::GetIO();
        io.Fonts->Clear();
        fonts_dirty_ = false;
        std::wstring windows_directory(MAX_PATH, L'\0');
        const UINT windows_directory_length = GetWindowsDirectoryW(
            windows_directory.data(), static_cast<UINT>(windows_directory.size()));
        if (windows_directory_length > 0 && windows_directory_length < windows_directory.size()) {
            windows_directory.resize(windows_directory_length);
            // ImGui 1.92 looks glyphs up in each merged source in order, so the first font sets the
            // look and later ones only fill in missing scripts. Japanese prefers a Japanese font
            // first, because Chinese fonts draw shared kanji with Chinese glyph shapes.
            // The Chinese and Japanese fonts draw the apostrophe U+2019 as wide as a kanji, which tears
            // French and Italian words apart. Leave it to Segoe UI, merged last, when that is there.
            static constexpr ImWchar wide_apostrophe[]{0x2019, 0x2019, 0};
            const bool segoe = GetFileAttributesW((windows_directory + L"\\Fonts\\segoeui.ttf").c_str()) !=
                INVALID_FILE_ATTRIBUTES;
            const auto load_first = [&](std::initializer_list<const wchar_t*> files, bool cjk = true) {
                for (const auto* file : files) {
                    ImFontConfig font_config{};
                    font_config.Flags |= ImFontFlags_NoLoadError;
                    font_config.MergeMode = !io.Fonts->Sources.empty();
                    if (cjk && segoe) font_config.GlyphExcludeRanges = wide_apostrophe;
                    const auto font_path = utf8(windows_directory + L"\\Fonts\\" + file);
                    if (io.Fonts->AddFontFromFileTTF(font_path.c_str(), 16.0f, &font_config)) {
                        gta6master_log::write("Loaded menu font: " + utf8(file));
                        return true;
                    }
                }
                return false;
            };
            japanese_first_ = i18n::resolve(i18n::load_preference()) == i18n::Language::Japanese;
            if (japanese_first_) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            chinese_font_available_ = load_first({L"msyh.ttc", L"simsun.ttc"});
            if (!japanese_first_) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            arabic_font_available_ = load_first({L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf"}, false);
        }
        if (io.Fonts->Sources.empty()) {
            gta6master_log::write("No system menu font was found. ImGui will use its default font and English labels.");
        }
    }

    void run(HWND game, HANDLE stop, volatile LONG& menu_open) {
        // Held state of each hotkey on the previous pass, so a press fires once.
        std::array<bool, hotkeys::kActionCount> previous_down{};
        for (std::size_t i = 0; i < hotkeys::kActionCount; ++i) previous_down[i] = key_down(hotkeys_[i]);
        bool previous_escape = false;
        // The previous build's menu was open, so this one opens at once.
        if (InterlockedExchange(&menu_open, 0) == 1) {
            if (pause_game_before_menu(game)) previous_escape = true;
            open(game);
#if defined(GTA6MASTER_TESTING)
            test_visibility_override.store(true); // The test host is often not in front.
#endif
        }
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
            // Game speeds above 1x: the frame timer hook also belongs to this thread.
            if (!world_features::sync_time_scale_hook()) game_features::report_status(Text::GameSpeedFastFailed);
            // Fitness gain multipliers: the GetSkillTuning hook also belongs to this thread.
            if (!fitness_features::apply_hook_request()) game_features::report_status(Text::FitnessMultiplierFailed);
            // Built-in Cheats unlock hook also belongs to this thread.
            cheat_features::apply_hook_request();
            apply_autostart();
            poll_loader_message();
            poll_coordinate_copy();
            // Probes every 2 s until the game has a gamepad reading to hook.
            if (native_invoker::ready()) pad_filter::install(native_invoker::game_image_base());
            const auto foreground = GetForegroundWindow();
            std::array<bool, hotkeys::kActionCount> pressed{};
            for (std::size_t i = 0; i < hotkeys::kActionCount; ++i) {
                const bool down = key_down(hotkeys_[i]);
                pressed[i] = down && !previous_down[i];
                previous_down[i] = down;
            }
            const bool escape = ::key_down(VK_ESCAPE);
            const auto pad = controller_shortcut_ ? controller_.poll() : Controller::Buttons{};
            const bool menu_pressed = pressed[static_cast<std::size_t>(HotkeyAction::MenuPrimary)] ||
                pressed[static_cast<std::size_t>(HotkeyAction::MenuSecondary)] || pad.toggle;
            if (pad.toggle) controller_.discard_navigation();
            if (pad.activity) pad_hints_ = true;
            // B backs out of popups and text fields first, like Esc clears the search first.
            const bool pad_back = pad.back && foreground == window_ && !ImGui::IsAnyItemActive() &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
            // LB / RB switch tabs on the next draw, under the same conditions as B.
            pad_tab_step_ = foreground == window_ && !ImGui::IsAnyItemActive() &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? pad.tab_step : 0;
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
                    (escape_pressed && foreground == window_) || pad_back || close_requested_) {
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
            // The game reads a neutral pad while the menu has focus (pad_filter).
            pad_filter::set_blocked(IsWindowVisible(window_) && !overlay_active_ &&
                GetForegroundWindow() == window_);
        }
        InterlockedExchange(&menu_open, IsWindowVisible(window_) && !overlay_active_);
        close(game, false);
        pad_filter::set_blocked(false);
    }

private:
    friend struct MenuPreview; // tests/ui/preview.cpp draws the menu without the game.

    // A key of None (0) is never down.
    static bool key_down(hotkeys::Key key) {
        return key != hotkeys::kNone && ::key_down(static_cast<int>(key));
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
        case HotkeyAction::ReloadTrainer:
            request_reload();
            break;
        }
    }

    // The loader stops this build and starts the chosen one, which opens its menu again.
    void request_reload() {
        if (!can_reload_) return;
        loader_message_.clear();
        gta6master_log::write("Reload requested from the menu.");
        if (!SetEvent(reload_event_.value)) gta6master_log::write("Could not signal the loader to reload.");
    }

    // The loader says why a reload left this build running.
    void poll_loader_message() {
        if (!session_ || session_->message_serial == message_serial_) return;
        message_serial_ = session_->message_serial;
        loader_message_ = utf8(std::wstring(session_->message, wcsnlen(session_->message, std::size(session_->message))));
        gta6master_log::write("Loader: " + loader_message_);
    }

    // What Settings > Build shows, read at most once a second unless `now` asks for it.
    void refresh_build_info(bool now = false) {
        if (!session_ || (!now && GetTickCount64() < next_build_refresh_)) return;
        next_build_refresh_ = GetTickCount64() + 1000;
        const auto root = text_setting(L"BuildRoot");
        const auto chosen = text_setting(L"Build");
        const std::wstring loaded(session_->build_path, wcsnlen(session_->build_path, std::size(session_->build_path)));
        std::wstring module(1024, L'\0');
        module.resize(GetModuleFileNameW(instance_, module.data(), static_cast<DWORD>(module.size())));
        const auto loaded_time = file_time(module);
        build_loaded_ = utf8(build_list::name_of(loaded, root));
        build_built_ = local_time_text(loaded_time, true);
        build_newer_ = build_list::is_newer(file_time(loaded), loaded_time);
        build_rows_ = build_list::rows(root, worktree_folders(root), chosen);
        for (auto& row : build_rows_) row.built = local_time_text(file_time(row.file), false);
        build_chosen_ = build_list::chosen_row(build_rows_, chosen);
    }

    // Saves the Build setting the way tools/loader.ps1 use does, then reloads.
    void choose_build(const build_list::Row& row) {
        constexpr const wchar_t* key = L"Software\\gta6master";
        auto result = row.main ? RegDeleteKeyValueW(HKEY_CURRENT_USER, key, L"Build")
            : RegSetKeyValueW(HKEY_CURRENT_USER, key, L"Build", REG_SZ, row.file.c_str(),
                  static_cast<DWORD>((row.file.size() + 1) * sizeof(wchar_t)));
        if (row.main && result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
        if (result != ERROR_SUCCESS) {
            gta6master_log::write("Could not save the Build setting.");
            return;
        }
        gta6master_log::write("Build to load: " + utf8(row.file));
        next_build_refresh_ = 0;
        request_reload();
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

    // HKCU\Software\gta6master\AutoPauseGame, read on every open so that a change applies at once,
    // also one made in the registry.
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
        language_ = can_draw(wanted) ? wanted : i18n::Language::English;
    }

    // Whether a loaded font has the language's script.
    bool can_draw(i18n::Language language) const {
        if (language == i18n::Language::SimplifiedChinese) return chinese_font_available_;
        if (language == i18n::Language::Japanese) return japanese_font_available_ || chinese_font_available_;
        if (language == i18n::Language::Arabic) return arabic_font_available_;
        return !ImGui::GetIO().Fonts->Sources.empty();
    }

    // Applies a language chosen in the menu to everything that keeps text between frames.
    void set_language(i18n::Preference preference) {
        if (!i18n::save_preference(preference)) {
            gta6master_log::write("Could not save preference Language.");
            return;
        }
        language_preference_ = preference;
        refresh_language();
        SetWindowTextW(window_, i18n::wide(language_, Text::AppTitle));
        // The font order depends on whether the language is Japanese.
        fonts_dirty_ = (i18n::resolve(preference) == i18n::Language::Japanese) != japanese_first_;
        search_index_dirty_ = true;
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
        auto_pause_ = auto_pause_enabled();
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
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"ControllerShortcut",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            controller_shortcut_ = value != 0;
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"MenuOpacity",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
                value >= static_cast<DWORD>(kMinOpacity) && value <= 100)
            menu_opacity_ = static_cast<int>(value);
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

    // A new installation (no Favorites value yet) starts with these favorites. Autostart stays
    // off by default, so they are only listed, not switched on.
    static constexpr const char* default_favorites[]{"auto_repair", "infinite_ammo_all", "infinite_ammo_clip",
        "infinite_ammo", "never_wanted", "nitro", "vehicle_invincible", "bulletproof_tyres", "infinite_fuel",
        "game_speed", "no_random_police", "fast_run", "keep_vitals", "auto_waypoint", "god_mode"};

    void load_favorites() {
        favorites_.clear();
        DWORD size{};
        const auto status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites",
            RRF_RT_REG_SZ, nullptr, nullptr, &size);
        if (status == ERROR_FILE_NOT_FOUND) {
            for (const auto* id : default_favorites) {
                const auto option = option_from_id(id);
                if (!option) {
                    gta6master_log::write(std::string("Default favorite ") + id + " is not a known option.");
                } else if (!is_favorite(*option)) {
                    favorites_.push_back(*option);
                }
            }
            save_favorites();
            gta6master_log::write("Favorites: new installation, added " + std::to_string(favorites_.size()) +
                " default favorite(s).");
        } else if (status == ERROR_SUCCESS) {
            favorites_ = load_option_list(L"Favorites");
        }
        // Favorites whose startup button is off. Ids that are not favorites (any more) are dropped.
        favorites_stay_off_ = load_option_list(L"FavoritesNoAutostart");
        if (favorites::prune(favorites_stay_off_, favorites_)) save_option_list(L"FavoritesNoAutostart", favorites_stay_off_);
        DWORD value{};
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"FavoritesAutostart",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            favorites_autostart_ = value != 0;
        if (favorites_autostart_) {
            // Of the slot cheats only favorites that can run together are started (the first wins).
            for (const auto option : favorites_stay_off_)
                gta6master_log::write(std::string("Favorites auto-start skips ") + option_spec(option).id +
                    ": it is set to stay off at startup.");
            const auto allowed = favorites::autostart_candidates(favorites_, favorites_stay_off_);
            std::vector<builtin_cheats::SlotCheat> cheats(allowed.size() + 1, builtin_cheats::SlotCheat::None);
            std::unique_ptr<bool[]> keep(new bool[allowed.size() + 1]());
            for (std::size_t i = 0; i < allowed.size(); ++i) cheats[i] = slot_cheat_of_option(allowed[i]);
            builtin_cheats::autostart_slot_keep(cheats.data(), keep.get(), allowed.size(),
                builtin_cheats::bottles_stacks(), builtin_cheats::forces_stack());
            for (std::size_t i = 0; i < allowed.size(); ++i) {
                if (keep[i]) autostart_pending_.push_back({allowed[i]});
                else gta6master_log::write(std::string("Favorites auto-start skips ") + option_spec(allowed[i]).id +
                    ": this slot cheat cannot be on together with an earlier favorite.");
            }
            if (!autostart_pending_.empty())
                gta6master_log::write("Favorites auto-start: " + std::to_string(autostart_pending_.size()) +
                    " option(s) will be turned on when the game is ready.");
        }
    }

    void save_favorites() { save_option_list(L"Favorites", favorites_); }

    // REG_SZ of comma-separated option ids, in order. Unknown ids and repeats are skipped.
    static std::vector<Option> load_option_list(const wchar_t* name) {
        std::vector<Option> options;
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr, nullptr,
                &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
            return options;
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr, stored.data(),
                &size) != ERROR_SUCCESS)
            return options;
        stored.resize(wcsnlen(stored.c_str(), stored.size()));
        const auto ids = utf8(stored);
        for (const auto id : favorites::split_ids(ids))
            if (const auto option = option_from_id(id); option && !favorites::contains(options, *option))
                options.push_back(*option);
        return options;
    }

    static void save_option_list(const wchar_t* name, const std::vector<Option>& options) {
        std::wstring ids;
        for (const auto option : options) {
            if (!ids.empty()) ids += L',';
            for (const char* c = option_spec(option).id; *c; ++c) ids += static_cast<wchar_t>(*c);
        }
        const auto bytes = static_cast<DWORD>((ids.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, REG_SZ, ids.c_str(), bytes) !=
                ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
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
        // A favorite that is removed forgets its startup choice, so a new star starts with it on.
        if (favorites::prune(favorites_stay_off_, favorites_)) save_option_list(L"FavoritesNoAutostart", favorites_stay_off_);
    }

    void move_favorite(std::size_t from, std::size_t to) {
        if (!favorites::move(favorites_, from, to)) return;
        save_favorites();
        gta6master_log::write(std::string("Favorite ") + option_spec(favorites_[std::min(to, favorites_.size() - 1)]).id +
            " moved to position " + std::to_string(std::min(to, favorites_.size() - 1) + 1) + ".");
    }

    bool favorite_starts(Option option) const { return !favorites::contains(favorites_stay_off_, option); }

    void set_favorite_starts(Option option, bool starts) {
        if (starts == favorite_starts(option)) return;
        if (starts) favorites_stay_off_.erase(std::find(favorites_stay_off_.begin(), favorites_stay_off_.end(), option));
        else {
            favorites_stay_off_.push_back(option);
            // Also stops a start that is still waiting for the game.
            autostart_pending_.erase(std::remove_if(autostart_pending_.begin(), autostart_pending_.end(),
                [option](const AutostartEntry& entry) { return entry.option == option; }), autostart_pending_.end());
        }
        save_option_list(L"FavoritesNoAutostart", favorites_stay_off_);
        gta6master_log::write(std::string("Favorite ") + option_spec(option).id +
            (starts ? " turns on at startup." : " stays off at startup."));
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
        ImGui::SameLine(0.0f, star_gap());
        bool value = spec.enabled();
        ImGui::BeginDisabled(!spec.available());
        const bool clicked = ui_style::checkbox(text(spec.label), &value);
        if (clicked) spec.set(value);
        if (pad_favorite_pressed()) toggle_favorite(option);
        ImGui::EndDisabled();
        ImGui::PopID();
        return clicked;
    }

    // ---- Layout helpers -------------------------------------------------------------------------
    // Pages are built from these, so every page spaces things the same way (the scale is in
    // ui_style.hpp: heading 24 above, 4 to its line, 12 below; groups 12 apart; rows ItemSpacing).
    //   section(label)                    heading
    //   readout(fmt, ...)                 a status line (Health 100/100); consecutive lines sit 4 px apart
    //   group_gap()                       12 px between groups inside a section
    //   flow_begin(); flow_button(...)    a run of action buttons that wraps by measured width
    //   button_grid({...}, columns)       action buttons of one width in columns, fewer when they do not fit
    //   option_grid({cell(...), ...})     on/off options in two columns when they fit, else one
    //   value_slot(); Slider...; value_button(full_label, ...)   a value with its Set button
    //   onoff_pairs({...})                On/Off button pairs, two pairs per row when they fit
    //   help(text) / hint(text)           dimmed note under a control / "(?)" with a tooltip

    float px(float unscaled) const { return unscaled * dpi_scale_; }

    // Moves the next item so that the visible gap to the item above is `unscaled` px. Layout space: the
    // item that follows is simply placed lower or higher. Does nothing at the top of a page.
    void gap(float unscaled) {
        const auto& style = ImGui::GetStyle();
        if (ImGui::GetCursorPosY() <= style.WindowPadding.y + 1.0f) return;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - style.ItemSpacing.y + px(unscaled));
    }

    void group_gap() {
        readout_open_ = false;
        gap(ui_style::kSpaceM);
    }

    // Ends a block of readouts with the group gap; does nothing when no readout was drawn.
    void readouts_end() {
        if (readout_open_) group_gap();
    }

    // Section header inside a tab: larger, in the accent colour, with a quiet line under it. 24 px
    // above (none at the top of a page), 4 px from the text to the line, 12 px from the line to the
    // first control, whatever that control is. The search shows the header next to the controls below it.
    void section(const char* label) {
        readout_open_ = false;
        gap(ui_style::kSpaceXL);
        const float left = ImGui::GetCursorScreenPos().x;
        const float width = ImGui::GetContentRegionAvail().x;
        // The size is before the global scale: FontScaleDpi (dpi_scale_) is applied on top by ImGui.
        ImGui::PushFont(nullptr, 18.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, ui_style::kAccent);
        ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label)); // Without the ### id.
        ImGui::PopStyleColor();
        ImGui::PopFont();
        menu_search::set_section(label);
        const float thickness = std::max(1.0f, dpi_scale_);
        const float line_y = std::round(ImGui::GetItemRectMax().y + px(ui_style::kSpaceXS));
        ImGui::GetWindowDrawList()->AddLine(ImVec2(left, line_y + thickness * 0.5f),
            ImVec2(left + width, line_y + thickness * 0.5f), ImGui::GetColorU32(ImGuiCol_Separator), thickness);
        ImGui::SetCursorScreenPos(ImVec2(left, line_y + thickness + px(ui_style::kSpaceM)));
    }

    // Explanatory paragraph: wrapped and dimmed, 4 px under the control it explains. Not for status,
    // errors, warnings or data. Follow it with group_gap() when another group comes next.
    void help(const char* text) {
        gap(ui_style::kSpaceXS);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    }

    // A dimmed "(?)" after the previous item; the full text is a wrapped tooltip, also while the
    // mark has the keyboard focus. For long explanations that are not about safety.
    void hint(const char* tip) {
        const auto& style = ImGui::GetStyle();
        const char* mark = "(?)";
        const ImVec2 size = ImGui::CalcTextSize(mark);
        const float width = size.x + px(ui_style::kSpaceXS) * 2.0f;
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
        ImGui::PushID(tip);
        ImGui::InvisibleButton("##hint", ImVec2(width, ImGui::GetFrameHeight()));
        ImGui::PopID();
        const bool active = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) || ImGui::IsItemFocused();
        const ImVec2 min = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + (width - size.x) * 0.5f,
            min.y + (ImGui::GetFrameHeight() - size.y) * 0.5f),
            active ? ImGui::GetColorU32(ui_style::kAccent) : ImGui::GetColorU32(ImGuiCol_TextDisabled), mark);
        if (active && ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
            ImGui::TextUnformatted(tip);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    // A status line. Consecutive readouts form a block with 4 px between lines; group_gap() ends it.
    template <typename... Args>
    void readout(const char* format, Args... args) {
        if (readout_open_) gap(ui_style::kSpaceXS);
        readout_open_ = true;
        ImGui::PushTextWrapPos(0.0f);
        ImGui::Text(format, args...);
        ImGui::PopTextWrapPos();
    }

    template <typename... Args>
    void readout_dim(const char* format, Args... args) {
        if (readout_open_) gap(ui_style::kSpaceXS);
        readout_open_ = true;
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled(format, args...);
        ImGui::PopTextWrapPos();
    }

    // Runs of items that wrap by measured width: the next item goes on the same row when it fits.
    float button_width(const char* label) const {
        return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    void flow_begin() {
        flow_right_ = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        flow_first_ = true;
    }

    // Puts the next item of this width beside the previous one when it fits, else on a new row.
    void flow_place(float width) {
        if (!flow_first_ && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= flow_right_)
            ImGui::SameLine();
        flow_first_ = false;
    }

    bool flow_button(const char* label, bool enabled = true, bool danger = false) {
        flow_place(button_width(label));
        ImGui::BeginDisabled(!enabled);
        const bool clicked = danger ? ui_style::danger_button(label) : ImGui::Button(label);
        ImGui::EndDisabled();
        return clicked;
    }

    struct GridButton {
        Text label;
        bool enabled;
        std::function<void()> action;
    };

    // Action buttons as wide as the widest one, so they line up in columns (row by row). At most
    // `max_columns`, fewer when they do not fit the page.
    void button_grid(const std::vector<GridButton>& buttons, int max_columns) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float width = 0.0f;
        for (const auto& button : buttons) width = std::max(width, button_width(text(button.label)));
        const int fitting = static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / (width + spacing));
        const int columns = std::clamp(fitting, 1, max_columns);
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            if (i % columns != 0) ImGui::SameLine();
            ImGui::BeginDisabled(!buttons[i].enabled);
            if (ImGui::Button(text(buttons[i].label), ImVec2(width, 0.0f))) buttons[i].action();
            ImGui::EndDisabled();
        }
    }

    // Text inside a flow (a status next to the button it belongs to), dimmed unless it needs attention.
    void flow_text(const char* text, bool dim = true) {
        flow_place(ImGui::CalcTextSize(text).x);
        ImGui::AlignTextToFramePadding();
        if (dim) ImGui::TextDisabled("%s", text);
        else ImGui::TextUnformatted(text);
    }

    // Call right before a slider, combo or input whose value_button() is the short "Set". It makes room for
    // the button between the control and its label, so the buttons and the labels of a page line up.
    void value_slot() {
        const float inner = ImGui::GetStyle().ItemInnerSpacing.x;
        const float button = button_width(i18n::utf8(language_, Text::ApplyShort));
        const float width = ImGui::CalcItemWidth();
        slot_x_ = ImGui::GetCursorScreenPos().x + width - button;
        ImGui::SetNextItemWidth(width - button - inner);
        ImGui::PushStyleVarX(ImGuiStyleVar_ItemInnerSpacing, button + inner * 2.0f);
    }

    // The button of a slider, combo or input that applies its value. After value_slot() it is the short
    // "Set" in the slot, with the full label as tooltip. Else (`short_label` false: Save, Add) it shows the
    // full label, beside the control when it fits and below it when not. The search finds both under the
    // full label.
    bool value_button(const char* full_label, bool enabled = true, bool short_label = true) {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const float label_end = ImGui::GetItemRectMax().x;
        if (short_label) {
            ImGui::PopStyleVar(); // value_slot()
            ImGui::SameLine();
            ImGui::SetCursorScreenPos(ImVec2(slot_x_, ImGui::GetCursorScreenPos().y));
        } else if (label_end + ImGui::GetStyle().ItemSpacing.x + button_width(full_label) <= right) {
            ImGui::SameLine();
        }
        ImGui::PushID(full_label);
        ImGui::BeginDisabled(!enabled);
        menu_search::set_alias(full_label);
        const bool clicked = ImGui::Button(short_label ? i18n::utf8(language_, Text::ApplyShort) : full_label);
        menu_search::clear_alias();
        ImGui::EndDisabled();
        if (short_label) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                const auto visible = menu_search::visible_label(full_label);
                ImGui::SetTooltip("%.*s", static_cast<int>(visible.size()), visible.data());
            }
            // Items that follow on this row go after the control's label, not on top of it.
            const float button_end = ImGui::GetItemRectMax().x;
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::Dummy(ImVec2(std::max(1.0f, label_end - button_end), ImGui::GetFrameHeight()));
        }
        ImGui::PopID();
        flow_right_ = right;
        flow_first_ = false;
        return clicked;
    }

    // Whether a plain checkbox fits on the row of a slider with this label. Rows that belong together
    // ask for all of them, so they are all laid out the same way.
    bool check_fits_beside(const char* value_label, const char* check_label) const {
        const auto& style = ImGui::GetStyle();
        return ImGui::CalcItemWidth() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(value_label, nullptr, true).x +
            style.ItemSpacing.x + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x +
            ImGui::CalcTextSize(check_label, nullptr, true).x <= ImGui::GetContentRegionAvail().x;
    }

    // One cell of an option grid: a registered option (star + box) or a plain checkbox drawn by `draw`.
    struct GridCell {
        float width{};
        bool plain{};
        std::function<void()> draw;
    };

    GridCell cell(Option option) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const float label = ImGui::CalcTextSize(text(option_spec(option).label), nullptr, true).x;
        const float frame = ImGui::GetFrameHeight();
        const float inner = ImGui::GetStyle().ItemInnerSpacing.x;
        return {frame + star_gap() + frame + inner + label, false, [this, option] { option_checkbox(option); }};
    }

    // An option with a "(?)" after its label, for an explanation too long for the label itself.
    GridCell cell(Option option, Text tip) {
        auto base = cell(option);
        const float mark = ImGui::CalcTextSize("(?)").x + px(ui_style::kSpaceXS) * 2.0f;
        base.width += ImGui::GetStyle().ItemSpacing.x + mark;
        base.draw = [this, option, tip] {
            option_checkbox(option);
            hint(i18n::utf8(language_, tip));
        };
        return base;
    }

    GridCell cell(const char* label, std::function<void()> draw) {
        const float width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
            ImGui::CalcTextSize(label, nullptr, true).x;
        return {width, true, std::move(draw)};
    }

    // On/off options in two columns (row by row, so the order reads left to right, top to bottom) when the
    // widest cell fits half the page, else in one column. A plain checkbox joins the grid and lines up
    // with the boxes of the options. An empty cell (`{}`) after a first-column one ends that row.
    void option_grid(const std::vector<GridCell>& cells) {
        if (cells.empty()) return;
        const auto& style = ImGui::GetStyle();
        const bool has_option = std::any_of(cells.begin(), cells.end(), [](const GridCell& c) { return !c.plain; });
        const float indent = has_option ? ImGui::GetFrameHeight() + star_gap() : 0.0f;
        float widest = 0.0f;
        for (const auto& c : cells) widest = std::max(widest, c.width + (c.plain ? indent : 0.0f));
        const float column = std::floor(ImGui::GetContentRegionAvail().x * 0.5f);
        const bool two = widest + style.ItemSpacing.x <= column;
        const float x0 = ImGui::GetCursorPosX();
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (!cells[i].draw) continue;
            const bool second = two && i % 2 == 1;
            if (second) {
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorPosX(x0 + column);
            }
            if (cells[i].plain && indent > 0.0f) ImGui::SetCursorPosX(x0 + (second ? column : 0.0f) + indent);
            cells[i].draw();
        }
    }

    // Plain checkbox cell for a menu setting that is not a registered option.
    GridCell check_cell(const char* label, bool* value, std::function<void(bool)> changed, bool enabled = true,
        const char* tooltip = nullptr) {
        return cell(label, [this, label, value, changed = std::move(changed), enabled, tooltip] {
            ImGui::BeginDisabled(!enabled);
            if (ui_style::checkbox(label, value) && changed) changed(*value);
            ImGui::EndDisabled();
            if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", tooltip);
        });
    }

    // Pairs of On/Off buttons for states the game does not let us read back. Every On button is as wide as
    // the widest, likewise Off, so the pairs line up; two pairs share a row when both fit.
    struct OnOffPair {
        Text on;
        Text off;
        bool available;
        std::function<void(bool)> set;
    };

    void onoff_pairs(const std::vector<OnOffPair>& pairs) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& style = ImGui::GetStyle();
        float on_width = 0.0f, off_width = 0.0f;
        for (const auto& pair : pairs) {
            on_width = std::max(on_width, button_width(text(pair.on)));
            off_width = std::max(off_width, button_width(text(pair.off)));
        }
        const float pair_width = on_width + style.ItemSpacing.x + off_width;
        const float between = px(ui_style::kSpaceL);
        const bool two = pair_width * 2.0f + between <= ImGui::GetContentRegionAvail().x;
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            if (two && i % 2 == 1) ImGui::SameLine(0.0f, between);
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(!pairs[i].available);
            if (ImGui::Button(text(pairs[i].on), ImVec2(on_width, 0.0f))) pairs[i].set(true);
            ImGui::SameLine();
            if (ImGui::Button(text(pairs[i].off), ImVec2(off_width, 0.0f))) pairs[i].set(false);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }

    // A row of a list pane: the highlight is rounded and as wide as the pane's content, the text is inset
    // from it, and a longer name gets an ellipsis. `right_text` (dimmed, right aligned) is drawn only when
    // both fit; it shares the name's centre line.
    bool list_row(const char* label, bool selected, ImGuiSelectableFlags flags, float height,
        const char* right_text = nullptr, bool tooltip_when_cut = true) {
        const float inset = px(ui_style::kSpaceS);
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        const bool clicked = ImGui::Selectable(label, selected, flags | ImGuiSelectableFlags_NoPadWithHalfSpacing,
            ImVec2(width, height));
        ImGui::PopStyleColor(4);
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        auto* draw = ImGui::GetWindowDrawList();
        const float rounding = px(ui_style::kSpaceXS);
        if (selected) draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_Header), rounding);
        else if (hovered) draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.6f), rounding);
        const char* end = ImGui::FindRenderedTextEnd(label);
        const ImVec2 size = ImGui::CalcTextSize(label, end);
        const float y = min.y + (height - size.y) * 0.5f;
        const float text_right = max.x - inset;
        const float right_width = right_text ? ImGui::CalcTextSize(right_text).x : 0.0f;
        const bool both = right_text && size.x + inset + right_width <= text_right - (min.x + inset);
        if (size.x <= text_right - (min.x + inset)) {
            draw->AddText(ImVec2(min.x + inset, y), ImGui::GetColorU32(ImGuiCol_Text), label, end);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::RenderTextEllipsis(draw, ImVec2(min.x + inset, y), ImVec2(text_right, y + size.y), text_right,
                label, end, &size);
            ImGui::PopStyleColor();
            if (hovered && tooltip_when_cut) ImGui::SetTooltip("%.*s", static_cast<int>(end - label), label);
        }
        if (both) draw->AddText(ImVec2(text_right - right_width, y), ImGui::GetColorU32(ImGuiCol_TextDisabled), right_text);
        return clicked;
    }

    // Menu thread: switches on favorites one at a time once the Native runtime is ready.
    void apply_autostart() {
        if (autostart_pending_.empty()) return;
        const auto now = GetTickCount64();
        if (!native_invoker::ready()) {
            autostart_ready_since_ = 0;
            return;
        }
        // The trainer is ready long before Story Mode is loaded. Without a player the options fail or
        // stay queued, so the delay and the time limit start once there is one.
        if (!autostart_player_seen_ && game_features::health_available()) {
            if (now >= next_autostart_) {
                next_autostart_ = now + 1000;
                game_features::refresh_player_health();
            }
            if (!game_features::player_health()) return;
        }
        autostart_player_seen_ = true;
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
        auto_pause_ = auto_pause_enabled(); // It may have been changed in the registry.
        set_window_interactive(true);
        set_gamepad_navigation(controller_shortcut_);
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

    // Gamepad navigation only while the menu is open: the speedometer overlay is drawn by the
    // same ImGui context while the player drives with the controller.
    void set_gamepad_navigation(bool enabled) {
        if (!context_) return;
        auto& io = ImGui::GetIO();
        if (enabled) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    }

    void close(HWND game, bool allow_overlay = true) {
        set_gamepad_navigation(false);
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        if (was_open) lua_scripts::emit_event("menu.close");
        const bool had_focus = GetForegroundWindow() == window_;
        // Closed with Esc: wait (briefly) for the key to be released before the game gets focus
        // back, so the game does not read it as a press of its own.
        if (was_open && had_focus)
            for (int i = 0; i < 50 && key_down(VK_ESCAPE); ++i) Sleep(10);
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

    // Menu and overlay opacity (Settings tab, HKCU\Software\gta6master\MenuOpacity, percent).
    static constexpr int kMinOpacity = 40;
    void apply_opacity() {
        const int percent = std::clamp(menu_opacity_, kMinOpacity, 100);
        SetLayeredWindowAttributes(window_, 0, static_cast<BYTE>(percent * 255 / 100), LWA_ALPHA);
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

    void draw_weapons_get() {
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
        // One button for the chosen weapon and amount: the full labels, directly under them.
        flow_begin();
        if (flow_button(text(Text::AcquireWeapon), selected_weapon_ && game_features::weapon_acquisition_available() &&
                !game_features::weapon_acquisition_pending()) && selected_weapon_)
            game_features::acquire_weapon(selected_weapon_->key,
                static_cast<std::uint32_t>(weapon_ammo_amount_));
        if (flow_button(text(Text::EquipWeapon), selected_weapon_ && game_features::weapon_equip_available() &&
                !game_features::weapon_acquisition_pending()) && selected_weapon_)
            game_features::equip_weapon(selected_weapon_->key);
        group_gap();
        option_grid({cell(Option::KeepWeaponsOnDeath)});
    }

    void draw_teleport_waypoint() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportWaypointSection));
        flow_begin();
        if (flow_button(text(Text::TeleportToWaypoint), game_features::waypoint_teleport_available()))
            game_features::teleport_to_waypoint();
        if (flow_button(text(Text::UndoTeleport), game_features::teleport_undo_available() &&
                !trainer_features::teleport_busy()))
            game_features::undo_last_teleport();
        if (trainer_features::teleport_busy() && flow_button(text(Text::CancelTeleport)))
            trainer_features::cancel_teleport();
        if (flow_button(text(Text::ClearWaypoint), game_features::clear_waypoint_available()))
            game_features::clear_waypoint();
        group_gap();
        // The two search switches belong together, so they get a row of their own.
        option_grid({cell(Option::AutoWaypoint), {},
            check_cell(text(Text::TeleportDisableWaterAvoidance), &water_avoidance_disabled_, [this](bool on) {
                trainer_features::set_water_avoidance_disabled(on);
                save_preference(L"TeleportDisableWaterAvoidance", on ? 1u : 0u);
            }, true, text(Text::TeleportDisableWaterAvoidanceTooltip)),
            check_cell(text(Text::TeleportDisableStreetFinding), &street_finding_disabled_, [this](bool on) {
                trainer_features::set_street_finding_disabled(on);
                save_preference(L"TeleportDisableStreetFinding", on ? 1u : 0u);
            }, true, text(Text::TeleportDisableStreetFindingTooltip))});
    }

    void draw_teleport_rides() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportRidesSection));
        option_grid({cell(Option::AutoSkipJourney)});
        help(text(Text::AutoSkipJourneyHint));
    }

    void draw_teleport_saved() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SavedLocations));
        if (location_file_error_) {
            ImGui::TextWrapped("%s", text(Text::LocationFileFailed));
            group_gap();
        }
        // The list is as tall as its entries: at least 3 rows, at most 8.
        const auto& style = ImGui::GetStyle();
        const float row_height = ImGui::GetFrameHeight();
        const float rows = static_cast<float>(std::clamp<std::size_t>(locations_.size(), 3, 8));
        const float pad = px(ui_style::kSpaceS);
        std::optional<std::pair<std::string, std::size_t>> pending_move;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        if (begin_child("##locations", ImVec2(0.0f, rows * (row_height + style.ItemSpacing.y) - style.ItemSpacing.y +
                2.0f * pad + 2.0f), ImGuiChildFlags_Borders)) {
            for (std::size_t index = 0; index < locations_.size(); ++index) {
                const auto& location = locations_[index];
                ImGui::PushID(static_cast<int>(index));
                if (list_row(location.name.c_str(), selected_location_ == location.name,
                        ImGuiSelectableFlags_AllowDoubleClick, row_height)) {
                    selected_location_ = location.name;
                    // Double-click teleports; the Teleport button below does the same for controllers.
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                        game_features::location_controls_available())
                        game_features::teleport_to_location(location);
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
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        if (pending_move) move_saved_location(pending_move->first, pending_move->second);
        if (!locations_.empty()) help(text(Text::SavedLocationsReorderHint));
        const auto selected = std::find_if(locations_.begin(), locations_.end(), [this](const auto& location) {
            return location.name == selected_location_;
        });
        const auto selected_index = static_cast<std::size_t>(selected - locations_.begin());
        gap(ui_style::kSpaceS);
        flow_begin();
        if (flow_button(text(Text::TeleportSavedLocation), selected != locations_.end() &&
                game_features::location_controls_available()) && selected != locations_.end()) {
            game_features::teleport_to_location(*selected);
        }
        if (flow_button(text(Text::MoveSavedLocationUp), selected != locations_.end() && selected_index != 0) &&
            selected != locations_.end() && selected_index > 0)
            move_saved_location(selected_location_, selected_index - 1);
        if (flow_button(text(Text::MoveSavedLocationDown), selected != locations_.end() &&
                selected_index + 1 < locations_.size()) && selected_index + 1 < locations_.size())
            move_saved_location(selected_location_, selected_index + 1);
        if (flow_button(text(Text::DeleteSavedLocation), selected != locations_.end(), true))
            game_features::remove_saved_location(selected_location_);
        group_gap();
        ImGui::InputText(text(Text::LocationName), location_name_, sizeof(location_name_));
        note_text_field();
        if (value_button(text(Text::SaveCurrentLocation), game_features::location_controls_available(), false))
            game_features::save_current_location(location_name_);
    }

    void draw_teleport_nudge() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportNudgeSection));
        ImGui::SliderFloat(text(Text::TeleportStep), &teleport_step_, 1.0f, 500.0f, "%.0f m");
        flow_begin();
        if (flow_button(text(Text::TeleportForward), game_features::position_step_available(game_features::PositionStep::Forward)))
            game_features::step_current_target(game_features::PositionStep::Forward, teleport_step_);
        if (flow_button(text(Text::TeleportUp), game_features::position_step_available(game_features::PositionStep::Up)))
            game_features::step_current_target(game_features::PositionStep::Up, teleport_step_);
        if (flow_button(text(Text::TeleportDown), game_features::position_step_available(game_features::PositionStep::Down)))
            game_features::step_current_target(game_features::PositionStep::Down, teleport_step_);
    }

    void draw_teleport_coordinates() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportCoordinatesHeadingSection));
        ImGui::SliderFloat(text(Text::CoordinateX), &coordinate_x_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateY), &coordinate_y_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateZ), &coordinate_z_, -500.0f, 5000.0f, "%.1f");
        // Applies all three coordinates: full label, directly below them.
        const bool coordinates_ready = game_features::coordinate_teleport_available() && !coordinate_copy_pending_;
        flow_begin();
        if (flow_button(text(Text::CopyTargetCoordinates), coordinates_ready)) request_copy_coordinates();
        if (flow_button(text(Text::ApplyCoordinates), coordinates_ready))
            game_features::teleport_current_target(coordinate_x_, coordinate_y_, coordinate_z_);
        group_gap();
        value_slot();
        ImGui::SliderFloat(text(Text::TargetHeading), &target_heading_, 0.0f, 359.0f, "%.0f°");
        if (value_button(text(Text::ApplyTargetHeading), game_features::set_target_heading_available()))
            game_features::set_current_target_heading(target_heading_);
    }

    void draw_teleport_tab() {
        const auto now = GetTickCount64();
        if (now >= next_location_load_) {
            location_file_error_ = !saved_locations::load(locations_);
            next_location_load_ = now + 1000;
        }
        draw_teleport_waypoint();
        draw_teleport_rides();
        draw_teleport_saved();
        draw_teleport_nudge();
        draw_teleport_coordinates();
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

    void draw_world_time(const std::optional<world_features::WorldState>& state) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WorldTimeSection));
        const bool clock_ready = world_features::clock_available();
        if (state && state->hour >= 0 && state->hour < 24 && state->minute >= 0 && state->minute < 60)
            readout(text(Text::GameClock), state->hour, state->minute);
        if (state && state->milliseconds_per_game_minute > 0)
            readout(text(Text::ClockInterval), state->milliseconds_per_game_minute);
        readouts_end();
        flow_begin();
        if (flow_button(text(Text::ClockPlusHour), clock_ready) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 1) % 24, state->minute);
        if (flow_button(text(Text::ClockMinusHour), clock_ready) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 23) % 24, state->minute);
        group_gap();
        bool hold_clock = world_features::clock_hold_enabled();
        option_grid({cell(Option::FollowSystemClock), cell(Option::ClockPause),
            check_cell(text(Text::ClockHold), &hold_clock, [this](bool on) {
                world_features::set_clock_hold(on, clock_hour_, clock_minute_);
            }, clock_ready)});
        group_gap();
        ImGui::SliderInt(text(Text::ClockHour), &clock_hour_, 0, 23);
        ImGui::SliderInt(text(Text::ClockMinute), &clock_minute_, 0, 59);
        // The button applies both sliders: full label, directly below them.
        flow_begin();
        if (flow_button(text(Text::ApplyClock), clock_ready)) world_features::set_clock(clock_hour_, clock_minute_);
        group_gap();
        ImGui::BeginDisabled(!clock_ready);
        value_slot();
        if (ImGui::BeginCombo(text(Text::ClockPreset), text(clock_preset_keys_[clock_preset_]))) {
            for (int preset = 0; preset < static_cast<int>(std::size(clock_preset_keys_)); ++preset) {
                if (ImGui::Selectable(text(clock_preset_keys_[preset]), clock_preset_ == preset))
                    clock_preset_ = preset;
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (value_button(text(Text::ApplyClockPreset), clock_ready)) {
            static constexpr int preset_times[][2]{{6, 0}, {9, 0}, {12, 0}, {16, 0}, {19, 30}, {0, 0}};
            world_features::set_clock(preset_times[clock_preset_][0], preset_times[clock_preset_][1]);
        }
        value_slot();
        ImGui::SliderFloat(text(Text::ClockSpeed), &clock_speed_, 0.1f, 30.0f, "%.1fx");
        const bool clock_speed_ready = world_features::clock_speed_available();
        if (value_button(text(Text::ApplyClockSpeed), clock_speed_ready)) world_features::set_clock_speed(clock_speed_);
        if (flow_button(text(Text::RestoreClockSpeed), clock_speed_ready)) world_features::restore_clock_speed();
    }

    void draw_world_speed() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WorldSpeedPhysicsSection));
        option_grid({cell(Option::GameSpeed), cell(Option::PauseGame)});
        group_gap();
        // The slider changes the speed live while the switch is on; Ctrl+click to type a value.
        float game_speed = world_features::time_scale_target();
        if (ImGui::SliderFloat(text(Text::GameSpeedMultiplier), &game_speed, world_features::kMinTimeScale,
                world_features::time_scale_max(), "%.2fx", ImGuiSliderFlags_AlwaysClamp))
            world_features::set_time_scale_target(game_speed);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_game_speed();
        if (value_button(text(Text::GameSpeedNormal), true, false)) {
            world_features::set_time_scale_target(1.0f);
            save_game_speed();
        }
        if (!native_invoker::ready() || world_features::time_scale_max() > 1.0f) {
            hint(text(Text::GameSpeedHelp));
        } else {
            gap(ui_style::kSpaceXS);
            ImGui::TextWrapped("%s", text(Text::GameSpeedFastUnavailable));
        }
        group_gap();
        value_slot();
        if (ImGui::BeginCombo(text(Text::GravityLevel), text(gravity_level_keys_[gravity_level_]))) {
            for (int level = 0; level < static_cast<int>(std::size(gravity_level_keys_)); ++level) {
                if (ImGui::Selectable(text(gravity_level_keys_[level]), gravity_level_ == level))
                    gravity_level_ = level;
            }
            ImGui::EndCombo();
        }
        if (value_button(text(Text::ApplyGravityLevel), world_features::gravity_level_available()))
            world_features::set_gravity_level(gravity_level_);
    }

    void draw_world_weather(const std::optional<world_features::WorldState>& state) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WorldWeatherOnlySection));
        const bool weather_known = state && !state->weather_types.empty();
        if (weather_known) {
            if (std::find(state->weather_types.begin(), state->weather_types.end(), selected_weather_) == state->weather_types.end()) {
                selected_weather_ = state->weather_types.front();
                if (world_features::weather_hold_enabled())
                    world_features::set_weather_hold_enabled(true, selected_weather_);
            }
        } else {
            ImGui::TextWrapped("%s", text(Text::WeatherUnavailable));
            group_gap();
        }
        flow_begin();
        if (flow_button(text(Text::RestoreWeather), world_features::weather_available()))
            world_features::restore_weather();
        if (flow_button(text(Text::RandomWeather), world_features::random_weather_available()))
            world_features::set_random_weather();
        if (flow_button(text(Text::ClearWeatherOverride), world_features::clear_weather_override_available()))
            world_features::clear_weather_override();
        group_gap();
        bool hold_weather = world_features::weather_hold_enabled();
        std::vector<GridCell> options;
        if (weather_known)
            options.push_back(check_cell(text(Text::HoldWeather), &hold_weather, [this](bool on) {
                world_features::set_weather_hold_enabled(on, selected_weather_);
            }, world_features::weather_hold_available()));
        options.push_back(cell(Option::Blackout));
        option_grid(options);
        group_gap();
        if (weather_known) {
            const auto label = [&](std::uint32_t hash) {
                char buffer[128]{};
                if (const auto* name = world_features::weather_internal_name(hash))
                    sprintf_s(buffer, "%s (%s)", text(world_features::weather_name(hash)), name);
                else sprintf_s(buffer, "%s (0x%08X)", text(world_features::weather_name(hash)), hash);
                return std::string(buffer);
            };
            value_slot();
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
            if (value_button(text(Text::ApplyWeather), world_features::weather_available()))
                world_features::set_weather(selected_weather_);
        }
        const bool wind_ready = world_features::wind_direction_available();
        ImGui::BeginDisabled(!wind_ready);
        value_slot();
        ImGui::SliderFloat(text(Text::WindDirection), &wind_direction_, 0.0f, 6.28f, "%.2f rad");
        ImGui::EndDisabled();
        if (value_button(text(Text::ApplyWindDirection), wind_ready)) world_features::set_wind_direction(wind_direction_);
    }

    void draw_world_traffic() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WorldTrafficPeopleSection));
        const bool beside = check_fits_beside(text(Text::TrafficDensity), text(Text::ApplyTrafficDensity)) &&
            check_fits_beside(text(Text::PedestrianDensity), text(Text::ApplyPedestrianDensity));
        ImGui::SliderFloat(text(Text::TrafficDensity), &traffic_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Traffic, traffic_density_);
        bool traffic_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Traffic);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Traffic));
        if (beside) ImGui::SameLine();
        if (ui_style::checkbox(text(Text::ApplyTrafficDensity), &traffic_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Traffic, traffic_density_enabled);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::PedestrianDensity), &pedestrian_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Pedestrians, pedestrian_density_);
        bool pedestrian_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Pedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Pedestrians));
        if (beside) ImGui::SameLine();
        if (ui_style::checkbox(text(Text::ApplyPedestrianDensity), &pedestrian_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Pedestrians, pedestrian_density_enabled);
        ImGui::EndDisabled();
        bool ambient_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::AmbientPedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::AmbientPedestrians));
        if (ui_style::checkbox(text(Text::ApplyAmbientDensity), &ambient_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::AmbientPedestrians, ambient_density_enabled);
        ImGui::EndDisabled();
        group_gap();
        std::vector<GridCell> options;
        options.push_back(cell(Option::RandomPedsFlee));
        for (const auto option : {Option::NoRandomPolice, Option::NoRandomTrains, Option::NoRandomBoats})
            options.push_back(cell(option));
        option_grid(options);
    }

    void draw_world_area() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WorldNearbyAreaSection));
        ImGui::SliderFloat(text(Text::WorldAreaRadius), &world_area_radius_, 5.0f, 300.0f, "%.0f m");
        flow_begin();
        if (flow_button(text(Text::ClearWorldArea), game_features::world_clear_area_available()))
            game_features::clear_area_around_player(world_area_radius_);
        if (flow_button(text(Text::StopFiresInArea), game_features::stop_fires_available()))
            game_features::stop_fires_around_player(world_area_radius_);
        if (flow_button(text(Text::RepairNearbyVehicles), game_features::repair_nearby_vehicles_available()))
            game_features::repair_nearby_vehicles(world_area_radius_);
        if (flow_button(text(Text::LaunchNearbyVehicles), game_features::launch_nearby_vehicles_available()))
            game_features::launch_nearby_vehicles(world_area_radius_);
        if (flow_button(text(Text::ExplodeNearbyVehicles), game_features::explode_nearby_vehicles_available(), true))
            game_features::explode_nearby_vehicles(world_area_radius_);
        group_gap();
        ImGui::SliderInt(text(Text::ExplosionType), &world_explosion_type_, 0, 80);
        flow_begin();
        if (flow_button(text(Text::ExplosionAhead), game_features::create_explosion_ahead_available(), true))
            game_features::create_explosion_ahead(world_explosion_type_);
    }

    void draw_world_effects() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::EffectsSection));
        flow_begin();
        if (flow_button(text(Text::ClearScreenEffects), game_features::clear_screen_effects_available()))
            game_features::clear_screen_effects();
        if (flow_button(text(Text::SkipRadioStation), game_features::skip_radio_station_available()))
            game_features::skip_radio_station();
        group_gap();
        value_slot();
        ImGui::SliderFloat(text(Text::CameraShakeAmplitude), &camera_shake_amplitude_, 0.0f, 5.0f, "%.2f");
        if (value_button(text(Text::ApplyCameraShake), game_features::set_camera_shake_available()))
            game_features::set_camera_shake(camera_shake_amplitude_);
        if (flow_button(text(Text::StopCameraShake), game_features::stop_camera_shaking_available()))
            game_features::stop_camera_shaking();
        value_slot();
        ImGui::SliderFloat(text(Text::TimecycleStrength), &timecycle_strength_, 0.0f, 2.0f, "%.2f");
        if (value_button(text(Text::ApplyTimecycleStrength), game_features::set_timecycle_strength_available()))
            game_features::set_timecycle_strength(timecycle_strength_);
    }

    void draw_world_tab() {
        const auto now = GetTickCount64();
        if (now >= next_world_refresh_) {
            world_features::refresh();
            next_world_refresh_ = now + 500;
        }
        const auto state = world_features::state();
        draw_world_time(state);
        draw_world_speed();
        draw_world_weather(state);
        draw_world_traffic();
        draw_world_area();
        draw_world_effects();
    }

    void draw_player_health() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerHealthProtectionSection));
        if (const auto health = game_features::player_health()) {
            readout(text(Text::PlayerHealth), health->current, health->maximum);
            if (health->stamina && health->maximum_stamina) {
                readout(text(Text::PlayerStamina), *health->stamina, *health->maximum_stamina);
            }
        }
        readouts_end();
        flow_begin();
        if (flow_button(text(Text::RestoreHealth), game_features::health_available())) game_features::restore_health();
        if (flow_button(text(Text::RestoreAllVitals), game_features::vitals_available())) game_features::restore_vitals();
        if (flow_button(text(Text::RefillArmour), trainer_features::armour_available())) trainer_features::refill_armour();
        if (flow_button(text(Text::RestoreStamina), game_features::stamina_available())) game_features::restore_stamina();
        if (flow_button(text(Text::PlayerExtinguish), game_features::extinguish_player_available()))
            game_features::extinguish_player();
        group_gap();
        option_grid({cell(Option::GodMode), cell(Option::KeepVitals), cell(Option::AutoHeal),
            cell(Option::NoDamage, Text::NoDamageHelp), cell(Option::OnlyPlayerDamage),
            cell(Option::InfiniteStamina, Text::InfiniteStaminaHelp)});
    }

    void draw_player_wanted() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerWantedSection));
        // Clicking star N sets the level to N; clicking the highest lit star again lowers it by one, so 0
        // can be reached too.
        const auto star_value = [](int star, std::optional<int> level) {
            return level && *level == star ? star - 1 : star;
        };
        const auto level = game_features::player_wanted_level();
        if (const int star = star_row(text(Text::WantedLevel), level, game_features::wanted_level_available()))
            game_features::set_wanted_level(star_value(star, level));
        const auto maximum = game_features::player_max_wanted_level();
        if (const int star = star_row(text(Text::MaxWantedLevel), maximum, game_features::wanted_level_available()))
            game_features::set_max_wanted_level(star_value(star, maximum));
        help(text(Text::WantedStarsHelp));
        group_gap();
        flow_begin();
        if (flow_button(text(Text::ClearWantedLevel), game_features::wanted_level_available()))
            game_features::clear_wanted_level();
        group_gap();
        option_grid({cell(Option::NeverWanted), cell(Option::DisableWantedSystem), cell(Option::EveryoneIgnore),
            cell(Option::PoliceIgnore)});
    }

    // A row of six wanted stars in the item width, with its label after it like a slider's.
    int star_row(const char* label, std::optional<int> level, bool enabled) {
        const float x0 = ImGui::GetCursorPosX();
        const int clicked = wanted_stars(label, level, 6, enabled);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), x0 + ImGui::CalcItemWidth()) +
            ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
        return clicked;
    }

    void draw_player_movement() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerMovementSection));
        flow_begin();
        if (flow_button(text(Text::LaunchUpward), game_features::launch_upward_available())) game_features::launch_upward();
        if (flow_button(text(Text::PlayerJump), game_features::jump_player_available())) game_features::jump_player();
        if (flow_button(text(Text::GetUnstuck), game_features::get_unstuck_available())) game_features::get_unstuck();
        help(text(Text::GetUnstuckHelp));
        group_gap();
        option_grid({cell(Option::FastRun), cell(Option::NoGravity), cell(Option::EntityNoGravity),
            cell(Option::FreezePosition), cell(Option::NoCollision), cell(Option::NoRagdoll),
            cell(Option::InfiniteBreath), cell(Option::AutoWalk)});
        // Issue #9: moving the character every frame from outside a game script crashed the game in
        // the vodka runner, so noclip was removed; Kerosene's runs inside a script thread.
        help(text(Text::NoclipKerosene));
        ImGui::TextLinkOpenURL(kKeroseneUrl);
        group_gap();
        if (ImGui::SliderFloat(text(Text::MoveRate), &move_rate_, 0.2f, 5.0f, "%.1fx"))
            game_features::set_move_rate_multiplier(move_rate_);
    }

    void draw_player_loadout() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerLoadoutSection));
        option_grid({cell(Option::LoadoutAnywhere, Text::LoadoutAnywhereHelp),
            cell(Option::LoadoutOutfits, Text::LoadoutOutfitsHelp)});
    }

    void draw_player_abilities() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerAbilitiesAppearanceSection));
        flow_begin();
        if (flow_button(text(Text::ActivateSpecialAbility), game_features::special_ability_activate_available()))
            game_features::activate_special_ability();
        if (flow_button(text(Text::CleanPlayer), game_features::player_clean_available())) game_features::clean_player();
        group_gap();
        // Infinite focus is last: its note belongs right under it.
        option_grid({cell(Option::DisableSpecialAbility), cell(Option::DrunkEffect), cell(Option::FirstPerson),
            cell(Option::Invisible), cell(Option::InfiniteFocus)});
        const bool focus_available = game_features::infinite_focus_available();
        if (focus_available) help(text(Text::InfiniteFocusHelp));
        else {
            gap(ui_style::kSpaceXS);
            ImGui::TextWrapped("%s", text(Text::InfiniteFocusUnavailable));
        }
        group_gap();
        value_slot();
        ImGui::SliderInt(text(Text::PlayerOpacity), &player_opacity_, 0, 255);
        if (value_button(text(Text::ApplyPlayerOpacity), game_features::set_player_opacity_available()))
            game_features::set_player_opacity(player_opacity_);
        ImGui::BeginDisabled(!game_features::player_sweat_available());
        if (ImGui::SliderFloat(text(Text::PlayerSweat), &player_sweat_, 0.0f, 100.0f, "%.0f"))
            game_features::set_player_sweat(player_sweat_);
        ImGui::EndDisabled();
    }

    void draw_player_people() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerPeopleSection));
        if (trainer_features::ped_spawn_off()) {
            ImGui::TextWrapped("%s", text(Text::PedSpawnOff));
            group_gap();
        }
        flow_begin();
        if (flow_button(text(Text::BringSecondaryPlayer), game_features::secondary_player_available()))
            game_features::bring_secondary_player(spawn_distance_);
        if (flow_button(text(Text::TeleportToSecondaryPlayer), game_features::secondary_player_available()))
            game_features::teleport_to_secondary_player();
        if (flow_button(text(Text::PedCloneCurrent), trainer_features::spawn_player_clone_available() &&
                !trainer_features::ped_spawn_pending() && !trainer_features::ped_spawn_blocked()))
            trainer_features::spawn_player_clone();
        group_gap();
        if (trainer_features::ped_spawn_blocked()) {
            ImGui::TextWrapped("%s", text(Text::PedSpawnFaulted));
            group_gap();
        }
        ImGui::InputText(text(Text::PedModelName), ped_model_name_, sizeof(ped_model_name_));
        note_text_field();
        if (value_button(text(Text::PedSpawnButton), trainer_features::ped_spawn_available() &&
                !trainer_features::ped_spawn_pending() && !trainer_features::ped_spawn_blocked() &&
                ped_model_name_[0] != '\0', false))
            trainer_features::spawn_ped(ped_model_name_);
        ImGui::AlignTextToFramePadding();
        ImGui::Text(text(Text::PedSpawnCount),
            static_cast<unsigned>(trainer_features::spawned_ped_count()));
        ImGui::SameLine();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            (!trainer_features::ped_spawn_pending() && trainer_features::spawned_ped_count() == 0));
        if (ui_style::danger_button(text(Text::PedSpawnCleanup)))
            trainer_features::delete_spawned_peds();
        ImGui::EndDisabled();
        hint(text(Text::PedSpawnHelp));
    }

    void draw_player_tuning() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerTuningSection));
        ImGui::SliderInt(text(Text::VitalIndex), &player_vital_index_, 0, 5);
        ImGui::SliderFloat(text(Text::VitalFraction), &player_vital_fraction_, 0.0f, 1.0f, "%.2f");
        // Applies both sliders: full label, directly below them.
        flow_begin();
        if (flow_button(text(Text::ApplyVital), game_features::set_player_vital_available()))
            game_features::set_player_vital(player_vital_index_, player_vital_fraction_);
        group_gap();
        value_slot();
        ImGui::SliderInt(text(Text::PlayerMaxHealth), &player_max_health_, 100, 10000);
        if (value_button(text(Text::ApplyPlayerMaxHealth), game_features::set_player_max_health_available()))
            game_features::set_player_max_health(player_max_health_);
        value_slot();
        ImGui::SliderFloat(text(Text::HealthRechargeMultiplier), &health_recharge_multiplier_, 0.0f, 20.0f, "%.1fx");
        if (value_button(text(Text::ApplyHealthRechargeMultiplier), game_features::set_health_recharge_multiplier_available()))
            game_features::set_health_recharge_multiplier(health_recharge_multiplier_);
    }

    void draw_player_stamina() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::StaminaModifiers));
        ImGui::SliderFloat(text(Text::StaminaDepletion), &stamina_depletion_, 0.0f, 5.0f, "%.2fx");
        ImGui::SliderFloat(text(Text::StaminaRecharge), &stamina_recharge_, 0.0f, 5.0f, "%.2fx");
        // Applies both sliders: full label, directly below them.
        flow_begin();
        if (flow_button(text(Text::ApplyStaminaModifiers), game_features::stamina_modifiers_available())) {
            game_features::set_stamina_modifiers(stamina_depletion_, stamina_recharge_);
        }
        if (flow_button(text(Text::RestoreStaminaModifiers), game_features::stamina_modifiers_available()))
            game_features::reset_stamina_modifiers();
    }

    void draw_player_focus() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::FocusModifiers));
        ImGui::SliderFloat(text(Text::FocusDepletion), &focus_depletion_, 0.0f, 5.0f, "%.2fx");
        flow_begin();
        if (flow_button(text(Text::ApplyFocusDepletion), game_features::focus_depletion_available()))
            game_features::set_focus_depletion(focus_depletion_);
        if (flow_button(text(Text::RestoreFocusDepletion), game_features::focus_depletion_available()))
            game_features::reset_focus_depletion();
        help(text(Text::FocusDepletionHelp));
    }

    void draw_player_danger() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerDangerSection));
        flow_begin();
        if (flow_button(text(Text::PlayerSuicide), game_features::suicide_player_available(), true))
            game_features::suicide_player();
    }

    void draw_player_tab() {
        const auto now = GetTickCount64();
        if (now >= next_health_refresh_) {
            game_features::refresh_player_health();
            game_features::refresh_player_wanted_level();
            next_health_refresh_ = now + 500;
        }
        draw_player_health();
        draw_player_wanted();
        draw_player_movement();
        draw_player_loadout();
        draw_player_abilities();
        draw_player_people();
        draw_player_tuning();
        draw_player_stamina();
        draw_player_focus();
        draw_player_danger();
    }

    void draw_progress_attributes() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ProgressAttributesSection));
        const Text labels[]{Text::AttributeHealth, Text::AttributeStamina, Text::AttributeMelee, Text::AttributeFocus};
        for (int i = 0; i < 4; ++i)
            ImGui::SliderInt(text(labels[i]), &attribute_ranks_[progress_character_][i], 0, 100);
        // One button for all four ranks: full label, directly below them.
        flow_begin();
        if (flow_button(text(Text::ApplyAttributes), player_progress::attributes_available()))
            player_progress::set_attributes(progress_character_, attribute_ranks_[progress_character_]);
    }

    // Criminal profile of the character picked at the top of the page: what the game has now, a profile
    // list that applies at once, the exact score and the lock (from Kerosene's src/criminal.cpp).
    void draw_progress_criminal() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CriminalProfileSection));
        const int character = progress_character_;
        const bool available = player_progress::criminal_record_available();
        const Text names[]{Text::ProfileProfessional, Text::ProfileHardened, Text::ProfileViolent,
            Text::ProfilePsycho, Text::ProfileIrredeemable};
        static_assert(std::size(names) == player_progress::criminal_profile_count);
        const int profile = player_progress::criminal_profile(character);
        const bool known = profile >= 0 && profile < player_progress::criminal_profile_count;
        const float score = player_progress::criminal_score(character);
        if (known && std::isfinite(score))
            readout_dim(text(Text::CriminalProfileNow), text(names[profile]), score);
        else
            readout_dim("%s", text(Text::CriminalProfileUnknown));
        readouts_end();
        ImGui::BeginDisabled(!available);
        // The list shows the game's profile; picking one applies it.
        if (ImGui::BeginCombo(text(character == 0 ? Text::LuciaProfile : Text::JasonProfile),
                known ? text(names[profile]) : "")) {
            for (int i = 0; i < player_progress::criminal_profile_count; ++i) {
                if (ImGui::Selectable(text(names[i]), i == profile)) player_progress::set_criminal_profile(character, i);
                if (i == profile) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        hint(text(Text::CriminalProfileHelp));
        // The score starts on the game's and follows it until edited.
        if (!criminal_score_edited_[character] && std::isfinite(score))
            criminal_score_[character] = std::clamp(static_cast<int>(std::lround(score)),
                player_progress::criminal_score_min, player_progress::criminal_score_max);
        value_slot();
        if (ImGui::SliderInt(text(character == 0 ? Text::LuciaScore : Text::JasonScore), &criminal_score_[character],
                player_progress::criminal_score_min, player_progress::criminal_score_max))
            criminal_score_edited_[character] = true;
        if (value_button(text(Text::ApplyCriminalScore), available) &&
            player_progress::set_criminal_score(character, criminal_score_[character]))
            criminal_score_edited_[character] = false;
        group_gap();
        option_grid({cell(character == 0 ? Option::LockLuciaProfile : Option::LockJasonProfile)});
    }

    void draw_progress_fitness() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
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
        // Cells have the same padding inside and at the outer edges (CellPadding, PadOuterX), and the
        // header row is as tall as a body row with its text on the same centre line.
        const float row_height = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
        if (ImGui::BeginTable("FitnessSkillsTable", 4,
                ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
                ImGuiTableFlags_PadOuterX)) {
            ImGui::TableSetupColumn(text(Text::FitnessColSkill), ImGuiTableColumnFlags_WidthStretch, 0.18f);
            ImGui::TableSetupColumn(current_col_id.c_str(), ImGuiTableColumnFlags_WidthStretch, 0.34f);
            ImGui::TableSetupColumn(text(Text::FitnessColLevelUp), ImGuiTableColumnFlags_WidthStretch, 0.22f);
            ImGui::TableSetupColumn(text(Text::FitnessColMultiplier), ImGuiTableColumnFlags_WidthStretch, 0.26f);
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers, row_height);
            for (int column = 0; column < 4; ++column) {
                ImGui::TableSetColumnIndex(column);
                ImGui::AlignTextToFramePadding();
                const char* name = ImGui::TableGetColumnName(column);
                ImGui::TextUnformatted(name, ImGui::FindRenderedTextEnd(name));
            }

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
                ImGui::TableNextRow(ImGuiTableRowFlags_None, row_height);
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
        help(text(Text::FitnessBothCharactersHint));
        group_gap();
        option_grid({cell(Option::DisableStrengthDecay), cell(Option::DisableCardioDecay),
            cell(Option::DisableHunger), cell(Option::DisableTiredness),
            cell(Option::DisableStrengthCooldown), cell(Option::DisableCardioCooldown)});
    }

    void draw_progress_relationship() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ProgressRelationshipSection));
        const float relation = player_progress::relationship_now();
        const int low = player_progress::relationship_low(), high = player_progress::relationship_high();
        if (!std::isfinite(relation)) readout_dim("%s", text(Text::RelationshipNowUnknown));
        else if (low >= 0) readout_dim(text(Text::RelationshipNow), relation, low, high);
        else readout_dim(text(Text::RelationshipNowValue), relation);
        readouts_end();
        // The value starts on the game's and follows it until edited.
        if (!relationship_edited_ && std::isfinite(relation))
            relationship_points_ = std::clamp(static_cast<int>(std::lround(relation)), 0, 100);
        value_slot();
        if (ImGui::SliderInt(text(Text::RelationshipPoints), &relationship_points_, 0, 100)) relationship_edited_ = true;
        if (value_button(text(Text::ApplyRelationship), player_progress::relationship_available()) &&
            player_progress::set_relationship(relationship_points_))
            relationship_edited_ = false;
        relationship_pips(player_progress::relationship_grade(relationship_points_) + 1);
        const auto* start = player_progress::relationship_grade_start;
        char pips[256];
        std::snprintf(pips, sizeof(pips), text(Text::RelationshipPipsHint), start[0] - 1, start[0], start[1] - 1,
            start[1], start[2] - 1, start[2]);
        hint((std::string(text(Text::RelationshipHelp)) + "\n\n" + pips).c_str());
        group_gap();
        option_grid({cell(Option::LockRelationship)});
    }

    // The pips the game shows for a relationship value, after the slider's label: `lit` of four filled.
    void relationship_pips(int lit) {
        const float diameter = px(8.0f), between = px(3.0f);
        ImGui::SameLine();
        ImGui::Dummy(ImVec2(diameter * 4.0f + between * 3.0f, ImGui::GetFrameHeight()));
        const ImVec2 min = ImGui::GetItemRectMin();
        const float y = min.y + ImGui::GetFrameHeight() * 0.5f;
        auto* draw = ImGui::GetWindowDrawList();
        for (int pip = 0; pip < 4; ++pip) {
            const ImVec2 center(min.x + diameter * 0.5f + static_cast<float>(pip) * (diameter + between), y);
            if (pip < lit) {
                draw->AddCircleFilled(center, diameter * 0.5f, ImGui::GetColorU32(ui_style::kAccent));
            } else {
                draw->AddCircleFilled(center, diameter * 0.5f, ImGui::GetColorU32(ImGuiCol_FrameBg));
                draw->AddCircle(center, diameter * 0.5f - 0.5f, ImGui::GetColorU32(ui_style::kBorderStrong));
            }
        }
    }

    void draw_progress_cash() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerEconomySection));
        option_grid({cell(Option::ScooterBrosCredits),
            cell(Option::BetterScooterDelivery, Text::BetterScooterDeliveryHint)});
        help(text(Text::ScooterBrosCreditsHelp));
        group_gap();
        option_grid({cell(Option::BretPickupCooldown, Text::BretPickupCooldownHint),
            cell(Option::BretPickupLucia, Text::BretPickupLuciaHint)});
        group_gap();
        ImGui::InputScalar(text(Text::CashAmount), ImGuiDataType_S64, &cash_amount_);
        if (value_button(text(Text::AddCash), player_progress::cash_transactions_available() &&
                !player_progress::cash_busy() && cash_amount_ > 0 && cash_amount_ <= 10000000, false))
            player_progress::add_cash(cash_amount_);
        // BuckMe, the bank account (from Kerosene's src/wallet.cpp): booked as a real deposit.
        group_gap();
        if (const auto balance = player_progress::bank_balance(); balance >= 0)
            readout_dim(text(Text::BankBalance), dollars(balance).c_str());
        else
            readout_dim("%s", text(Text::BankBalanceUnavailable));
        readouts_end();
        ImGui::InputScalar(text(Text::BankAmount), ImGuiDataType_S64, &bank_amount_);
        const bool bank_ready = player_progress::bank_available() && !player_progress::cash_busy() &&
            bank_amount_ > 0 && bank_amount_ <= player_progress::bank_limit();
        if (value_button(text(Text::AddBank), bank_ready, false)) player_progress::add_bank(bank_amount_);
        if (value_button(text(Text::SetBank), bank_ready, false)) player_progress::set_bank(bank_amount_);
        hint(text(Text::BankHelp));
        flow_begin();
        if (flow_button(text(Text::DepositAllCash), player_progress::deposit_all_available() && !player_progress::cash_busy()))
            player_progress::deposit_all_cash();
        hint(text(Text::DepositAllHelp));
    }

    // Saving: both switches that keep the game's own saving available. "Keep saving & progress with
    // cheats" is the same option as on the In-Game Cheats page.
    void draw_progress_saving() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SavingSection));
        option_grid({cell(Option::SaveDuringMissions, Text::SaveDuringMissionsHint),
            cell(Option::CheatsKeepSavingAndProgress)});
        help(text(Text::SaveDuringMissionsHelp));
    }

    // Tools: the three one-time unlocks of the current character. Each row is a button, its hint and the
    // game's answer, which the page asks for by drawing it (tool_unlocks::status).
    void draw_progress_tools() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ToolsSection));
        struct Row { tool_unlocks::Tool tool; Text label; Text hint; };
        const Row rows[] = {
            {tool_unlocks::Tool::SlimJim, Text::UnlockSlimJim, Text::UnlockSlimJimHint},
            {tool_unlocks::Tool::KeyCloner, Text::UnlockKeyCloner, Text::UnlockKeyClonerHint},
            {tool_unlocks::Tool::SnapGun, Text::UnlockSnapGun, Text::UnlockSnapGunHint},
        };
        float width = 0.0f;
        for (const auto& row : rows) width = std::max(width, button_width(text(row.label)));
        const bool idle = tool_unlocks::available() && !tool_unlocks::busy();
        for (const auto& row : rows) {
            const auto shown = tool_unlocks::status(row.tool);
            flow_begin();
            flow_place(width);
            ImGui::BeginDisabled(!(idle && tool_unlocks::can_give(shown)));
            const bool clicked = ImGui::Button(text(row.label), ImVec2(width, 0.0f));
            ImGui::EndDisabled();
            if (clicked) tool_unlocks::request_give(row.tool);
            hint(text(row.hint));
            switch (shown) {
            case tool_unlocks::Display::Unavailable: flow_text(text(Text::ToolNotAvailable)); break;
            case tool_unlocks::Display::NotOwned: flow_text(text(Text::ToolNotOwned)); break;
            case tool_unlocks::Display::Owned: flow_text(text(Text::ToolOwned)); break;
            case tool_unlocks::Display::Checking: flow_text(text(Text::ToolChecking)); break;
            case tool_unlocks::Display::Added: flow_text(text(Text::ToolAdded)); break;
            case tool_unlocks::Display::Failed: flow_text(text(Text::ToolAddFailed), false); break;
            }
        }
    }

    // Pay 'n' Spray: the two one-time unlocks that follow the story (registration and selling, then advanced
    // trackers), laid out as the Tools rows. The status is the game's flags, which the page asks for by
    // drawing it (pns_unlocks::status); outcomes go to the footer.
    void draw_progress_pns() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PnsSection));
        struct Row { pns_unlocks::Group group; Text label; Text hint; };
        const Row rows[] = {
            {pns_unlocks::Group::RegistrationAndSelling, Text::PnsUnlockBasic, Text::PnsUnlockBasicHint},
            {pns_unlocks::Group::AdvancedTrackers, Text::PnsUnlockAdvanced, Text::PnsUnlockAdvancedHint},
        };
        float width = 0.0f;
        for (const auto& row : rows) width = std::max(width, button_width(text(row.label)));
        const bool idle = pns_unlocks::available() && !pns_unlocks::busy();
        for (const auto& row : rows) {
            const auto shown = pns_unlocks::status(row.group);
            flow_begin();
            flow_place(width);
            ImGui::BeginDisabled(!(idle && pns_unlocks::can_unlock(shown)));
            const bool clicked = ImGui::Button(text(row.label), ImVec2(width, 0.0f));
            ImGui::EndDisabled();
            if (clicked) pns_unlocks::request_unlock(row.group);
            hint(text(row.hint));
            switch (shown) {
            case pns_unlocks::Display::Unavailable: flow_text(text(Text::PnsNotAvailable)); break;
            case pns_unlocks::Display::NotUnlocked: flow_text(text(Text::PnsNotUnlocked)); break;
            case pns_unlocks::Display::Unlocked: flow_text(text(Text::PnsUnlocked)); break;
            case pns_unlocks::Display::Checking: flow_text(text(Text::PnsChecking)); break;
            case pns_unlocks::Display::Failed: flow_text(text(Text::PnsUnlockFailed), false); break;
            }
        }
        help(text(Text::PnsHelp));
    }

    void draw_progress_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        help(text(Text::ProgressHelp));
        gap(ui_style::kSpaceM);
        ImGui::RadioButton(text(Text::CharacterLucia), &progress_character_, 0);
        ImGui::SameLine();
        ImGui::RadioButton(text(Text::CharacterJason), &progress_character_, 1);
        draw_progress_attributes();
        draw_progress_criminal();
        draw_progress_fitness();
        draw_progress_relationship();
        draw_progress_cash();
        draw_progress_saving();
        draw_progress_tools();
        draw_progress_pns();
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

    // The game's own cheat spawn placement is on and can be used right now.
    bool spawn_by_game() const { return spawn_game_placement_ && vehicle_spawn::game_placement_available(); }

    // The spawn options, shared by the Vehicle and Favorites pages. The game's placement always seats
    // the player, which also leaves the vehicle unlocked, so "enter" and "unlocked" then show as on and
    // cannot be changed.
    std::vector<GridCell> spawn_option_cells(bool can_spawn) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const bool by_game = spawn_by_game();
        spawn_seated_by_game_ = true;
        return {check_cell(text(Text::SpawnGamePlacement), &spawn_game_placement_,
                [this](bool on) { save_preference(L"SpawnGamePlacement", on ? 1u : 0u); },
                can_spawn && vehicle_spawn::game_placement_available(), text(Text::SpawnGamePlacementTooltip)),
            check_cell(text(Text::EnterSpawnedVehicle), by_game ? &spawn_seated_by_game_ : &spawn_enter_vehicle_,
                nullptr, can_spawn && !by_game && vehicle_spawn::seat_available()),
            check_cell(text(Text::SpawnUnlocked), by_game ? &spawn_seated_by_game_ : &spawn_unlocked_, nullptr,
                can_spawn && !by_game && vehicle_spawn::unlocked_spawn_available())};
    }

    // Favorites tab: one button per favorite vehicle, wrapped to the page width. Spawns with the
    // Vehicle tab's placement, distance, enter and unlocked settings.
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
        flow_begin();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const auto name = vehicle_name(row.model, row.preset);
            ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
            if (flow_button(name.c_str(), can_spawn)) spawn_vehicle_model(row.model);
            if (pad_favorite_pressed()) toggle_vehicle_favorite(row.model);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) : name.c_str(),
                    text(Text::FavoriteVehicleTooltip));
            if (ImGui::BeginPopupContextItem("##favorite_vehicle_menu")) {
                if (ImGui::MenuItem(text(Text::FavoriteRemove))) toggle_vehicle_favorite(row.model);
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        group_gap();
        option_grid(spawn_option_cells(can_spawn));
        if (vehicle_spawn::busy()) {
            flow_begin();
            if (flow_button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        }
    }

    void spawn_vehicle_model(std::uint64_t model) {
        const bool by_game = spawn_by_game();
        if (!vehicle_spawn::spawn_model(model, spawn_distance_, spawn_enter_vehicle_ && !by_game, spawn_unlocked_ && !by_game,
                by_game)) return;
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
        if (const auto value = load(L"SpawnGamePlacement")) spawn_game_placement_ = *value != 0;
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
        switch (vehicle_paint::catalog_state()) {
        case vehicle_paint::CatalogState::Ready:
            readout_dim(text(Text::PaintCatalogCount), static_cast<unsigned>(vehicle_paint::catalog_count()));
            break;
        case vehicle_paint::CatalogState::Loading: readout_dim("%s", text(Text::PaintCatalogLoading)); break;
        case vehicle_paint::CatalogState::Failed: readout_dim("%s", text(Text::PaintCatalogFailed)); break;
        default: readout_dim("%s", text(Text::PaintCatalogNotLoaded)); break;
        }
        readouts_end();
        const ImGuiColorEditFlags edit_flags = ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB;
        ImGui::ColorEdit3(text(Text::PaintPrimary), paint_primary_, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_paint_preferences();
        ImGui::BeginDisabled(!paint_secondary_enabled_);
        ImGui::ColorEdit3(text(Text::PaintSecondary), paint_secondary_, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_paint_preferences();
        ImGui::EndDisabled();
        if (ui_style::checkbox(text(Text::PaintSecondaryEnabled), &paint_secondary_enabled_)) save_paint_preferences();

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
        gap(ui_style::kSpaceS);
        flow_begin();
        // queue_action reports its own refusal in the footer.
        if (flow_button(text(Text::PaintApply), available && !game_features::queue_busy()))
            vehicle_paint::paint_current(paint_color(paint_primary_), paint_color(paint_secondary_),
                paint_secondary_enabled_);
        if (flow_button(text(Text::PaintRestore), available && !game_features::queue_busy()))
            vehicle_paint::restore_current();
        hint(text(Text::PaintHelp));
        group_gap();
        option_grid({check_cell(text(Text::PaintSpawned), &paint_spawned_, [this](bool) { save_paint_preferences(); },
            available)});
    }

    void draw_vehicle_browser() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& style = ImGui::GetStyle();
        const bool search_changed = ImGui::InputText(text(Text::SpawnSearch), spawn_search_, sizeof(spawn_search_));
        note_text_field();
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
        ImGui::AlignTextToFramePadding(); // The "(?)" after it is a full-height item.
        readout_dim(text(Text::SpawnModelCount), all_matches, static_cast<unsigned>(model_count - 1));
        readout_open_ = false;
        hint(text(Text::SpawnBrowserHelp));

        // The lists are left out of the menu search: they would add hundreds of vehicle names, and
        // the clipper would only report the rows visible in the off-screen window anyway.
        if (!search_indexing_) {
            const float row_height = ImGui::GetFrameHeight();
            const float pad = px(ui_style::kSpaceS);
            // About nine rows: the lists scroll instead of making the page long.
            const float pane_height = 9.0f * (row_height + style.ItemSpacing.y) - style.ItemSpacing.y + 2.0f * pad +
                2.0f * style.ChildBorderSize;
            // The category pane is as wide as its longest name (and count), within limits; a longer
            // name gets an ellipsis and a tooltip.
            float widest = 0.0f;
            const auto measure = [&](const char* name, int view) {
                char label[192];
                std::snprintf(label, sizeof(label), "%s (%u)", name, view_count(view));
                widest = std::max(widest, ImGui::CalcTextSize(label).x);
            };
            measure(text(Text::SpawnFavoritesCategory), spawn_view_favorites);
            measure(text(Text::SpawnRecentCategory), spawn_view_recent);
            measure(text(Text::SpawnAllCategories), spawn_view_all);
            for (std::size_t i = 0; i < category_count; ++i)
                measure(text(vehicle_spawn::category_name(i)), static_cast<int>(i));
            const float category_width = std::clamp(widest + 4.0f * pad + style.ScrollbarSize, px(150.0f),
                std::max(px(150.0f), ImGui::GetContentRegionAvail().x * 0.42f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
            begin_child("##spawn_categories", ImVec2(category_width, pane_height), ImGuiChildFlags_Borders);
            const auto category_row = [&](int view, const char* name, bool always_enabled) {
                const auto count = view_count(view);
                char label[192];
                std::snprintf(label, sizeof(label), "%s (%u)###spawn_view_%d", name, count, view);
                ImGui::BeginDisabled(!always_enabled && !count && spawn_view_ != view);
                if (list_row(label, spawn_view_ == view, 0, row_height)) spawn_view_ = view;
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
            begin_child("##spawn_models", ImVec2(0.0f, pane_height), ImGuiChildFlags_Borders);
            if (rows.empty()) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", text(spawn_search_[0] ? Text::SpawnNoMatches :
                    spawn_view_ == spawn_view_favorites ? Text::SpawnFavoritesEmpty :
                    spawn_view_ == spawn_view_recent ? Text::SpawnRecentEmpty : Text::SpawnNoMatches));
                ImGui::PopTextWrapPos();
            }
            const bool show_category = spawn_view_ < 0;
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.size()), row_height + style.ItemSpacing.y);
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    const auto& row = rows[static_cast<std::size_t>(r)];
                    ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
                    const bool favorite = is_vehicle_favorite(row.model);
                    if (favorite_star(favorite, text(favorite ? Text::FavoriteRemove : Text::FavoriteAdd)))
                        toggle_vehicle_favorite(row.model);
                    ImGui::SameLine(0.0f, star_gap());
                    const auto name = vehicle_name(row.model, row.preset);
                    const char* category = show_category && row.preset ?
                        text(vehicle_spawn::category_name(vehicle_spawn::preset_category(row.preset))) : nullptr;
                    if (list_row(name.c_str(), spawn_model_ == row.model, ImGuiSelectableFlags_AllowDoubleClick,
                            row_height, category, false)) {
                        spawn_model_ = row.model;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) spawn_vehicle_model(row.model);
                    }
                    if (pad_favorite_pressed()) toggle_vehicle_favorite(row.model);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) :
                            name.c_str(), text(Text::SpawnDoubleClickTooltip));
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }

        const auto selected_preset = vehicle_spawn::find_preset(spawn_model_);
        const auto selected_name = spawn_model_ ? vehicle_name(spawn_model_, selected_preset) :
            std::string(text(Text::SpawnNoneSelected));
        readout(text(Text::SpawnSelected), selected_name.c_str());
        readouts_end();
        const bool spawn_ready = vehicle_spawn::available() && !vehicle_spawn::busy() && !vehicle_spawn::unlock_pending();
        flow_begin();
        if (flow_button(text(spawn_by_game() ? Text::SpawnVehicleByGame : Text::SpawnVehicle), spawn_ready && spawn_model_))
            spawn_vehicle_model(spawn_model_);
        // Favorites are toggled with the star on each row of the list above.
        if (flow_button(text(Text::SpawnCopyCurrent), spawn_ready)) spawn_vehicle_model(0);
        if (vehicle_spawn::busy() && flow_button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        hint(text(Text::SpawnHelp));
        group_gap();
        option_grid(spawn_option_cells(spawn_ready));
        group_gap();
        ImGui::BeginDisabled(!spawn_ready || spawn_by_game());
        ImGui::SliderFloat(text(Text::SpawnDistance), &spawn_distance_, 1.0f, 50.0f, "%.0f");
        ImGui::EndDisabled();
        help(text(Text::SpawnSpecialHelp));
        group_gap();
        if (vehicle_spawn::runtime_catalog_refresh_pending()) {
            readout_dim("%s", text(Text::RuntimeVehicleCatalogPending));
        } else {
            readout_dim(text(Text::RuntimeVehicleCatalogCount),
                static_cast<unsigned>(vehicle_spawn::runtime_catalog_count()));
        }
        readouts_end();
        flow_begin();
        if (flow_button(text(Text::RefreshRuntimeVehicleCatalog), vehicle_spawn::runtime_catalog_available() &&
                !vehicle_spawn::runtime_catalog_refresh_pending() && !vehicle_spawn::busy()))
            vehicle_spawn::refresh_runtime_catalog();
        if (flow_button(text(Text::CollectNearbyVehicleModels), vehicle_spawn::collect_nearby_vehicle_models_available()))
            vehicle_spawn::collect_nearby_vehicle_models();
    }

    void draw_vehicle_current() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleStatusSection));
        if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
            const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
            readout(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
        }
        if (const auto condition = trainer_features::current_vehicle_engine_condition())
            readout(text(Text::VehicleEngineCondition), condition->current, condition->maximum,
                100.0f * condition->current / condition->maximum);
        readouts_end();
        const bool controls = game_features::vehicle_controls_available();
        button_grid({
            {Text::RepairVehicle, game_features::vehicle_repair_available(),
                [] { game_features::repair_current_vehicle(); }},
            {Text::CleanVehicle, controls, [] { game_features::clean_current_vehicle(); }},
            {Text::UprightVehicle, controls, [] { game_features::upright_current_vehicle(); }},
            {Text::FillVehicleFuel, controls && game_features::vehicle_fuel_value_available(),
                [] { game_features::set_current_vehicle_fuel_value(1.0f); }},
            {Text::VehicleExtinguish, game_features::extinguish_vehicle_available(),
                [] { game_features::extinguish_current_vehicle(); }},
            {Text::MarkVehicleOwned, game_features::mark_vehicle_owned_available(),
                [] { game_features::mark_current_vehicle_owned(); }},
            {Text::UnlockCurrentVehicle, vehicle_spawn::unlocked_spawn_available() &&
                    !vehicle_spawn::unlock_pending() && !vehicle_spawn::busy(),
                [] { vehicle_spawn::unlock_current_vehicle(); }},
            {Text::RemoveTracker, trainer_features::tracker_available() && !trainer_features::tracker_pending(),
                [] { trainer_features::remove_vehicle_tracker(); }},
            {Text::WarpNearestVehicle, vehicle_spawn::warp_nearest_available() &&
                    !vehicle_spawn::warp_nearest_pending() && !vehicle_spawn::busy(),
                [] { vehicle_spawn::warp_into_nearest_vehicle(); }},
        }, 3);
        // The last button shares its row, so a line under the grid would seem to explain all of them.
        hint(text(Text::WarpNearestVehicleHelp));
        if (trainer_features::tracker_pending()) help(text(Text::TrackerPending));
        group_gap();
        option_grid({cell(Option::AutoRepair), cell(Option::AutoUpright), cell(Option::InfiniteFuel)});
    }

    void draw_vehicle_protection() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleProtectionEffectsSection));
        option_grid({cell(Option::VehicleInvincible), cell(Option::BulletproofTyres), cell(Option::VehicleInvisible),
            cell(Option::VehicleNoGravity)});
    }

    void draw_vehicle_spawn() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SpawnVehicleSection));
        draw_vehicle_browser();
    }

    void draw_vehicle_paint_section() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PaintSection));
        draw_vehicle_paint();
    }

    void draw_vehicle_performance() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehiclePerformanceSection));
        if (ImGui::SliderFloat(text(Text::VehicleBoostSpeed), &vehicle_boost_speed_, 5.0f, 150.0f, "%.0f m/s"))
            game_features::set_vehicle_boost_speed(vehicle_boost_speed_);
        flow_begin();
        if (flow_button(text(Text::VehicleBoost), game_features::vehicle_boost_available())) game_features::boost_current_vehicle();
        if (flow_button(text(Text::VehicleStop), game_features::vehicle_boost_available())) game_features::stop_current_vehicle();
        if (flow_button(text(Text::LaunchVehicle), game_features::launch_vehicle_available())) game_features::launch_current_vehicle();
        group_gap();
        option_grid({cell(Option::Nitro)});
        help(text(Text::NitroHelp));
        group_gap();
        ImGui::BeginDisabled(!game_features::set_vehicle_power_increase_available());
        if (ImGui::SliderFloat(text(Text::VehiclePowerIncrease), &vehicle_power_increase_, 0.5f, 10.0f, "%.1f"))
            game_features::set_vehicle_power_increase(vehicle_power_increase_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::set_vehicle_max_speed_available());
        if (ImGui::SliderFloat(text(Text::VehicleMaxSpeed), &vehicle_max_speed_, 5.0f, 300.0f, "%.0f m/s"))
            game_features::set_vehicle_max_speed(vehicle_max_speed_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::set_vehicle_steer_bias_available());
        if (ImGui::SliderFloat(text(Text::VehicleSteerBias), &vehicle_steer_bias_, -1.0f, 1.0f, "%.1f"))
            game_features::set_vehicle_steer_bias(vehicle_steer_bias_);
        ImGui::EndDisabled();
    }

    void draw_vehicle_controls() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleControlsSection));
        // The game does not let us read these states back, so each one keeps an On and an Off button.
        onoff_pairs({
            {Text::EngineOn, Text::EngineOff, game_features::vehicle_controls_available(),
                [](bool on) { game_features::set_vehicle_engine(on); }},
            {Text::HandbrakeOn, Text::HandbrakeOff, game_features::vehicle_handbrake_available(),
                [](bool on) { game_features::set_vehicle_handbrake(on); }},
            {Text::BurnoutOn, Text::BurnoutOff, game_features::vehicle_burnout_available(),
                [](bool on) { game_features::set_vehicle_burnout(on); }},
            {Text::AlarmOn, Text::AlarmOff, game_features::vehicle_alarm_available(),
                [](bool on) { game_features::set_vehicle_alarm(on); }},
            {Text::SeatbeltOn, Text::SeatbeltOff, game_features::vehicle_seatbelt_available(),
                [](bool on) { game_features::set_vehicle_seatbelt(on); }},
            {Text::HazardsOn, Text::HazardsOff, game_features::vehicle_hazards_available(),
                [](bool on) { game_features::set_vehicle_hazards(on); }},
            {Text::InteriorLightOn, Text::InteriorLightOff, game_features::vehicle_interior_light_available(),
                [](bool on) { game_features::set_vehicle_interior_light(on); }},
            {Text::OpenVehicleDoors, Text::CloseVehicleDoors, game_features::vehicle_doors_available(),
                [](bool on) { if (on) game_features::open_vehicle_doors(); else game_features::close_vehicle_doors(); }},
        });
        group_gap();
        option_grid({check_cell(text(Text::VehicleFullbeam), &vehicle_fullbeam_,
            [](bool on) { game_features::set_vehicle_fullbeam(on); }, game_features::set_vehicle_fullbeam_available())});
        group_gap();
        value_slot();
        if (ImGui::BeginCombo(text(Text::VehicleLights), text(vehicle_light_mode_keys_[vehicle_light_mode_]))) {
            for (int mode = 0; mode < static_cast<int>(std::size(vehicle_light_mode_keys_)); ++mode) {
                if (ImGui::Selectable(text(vehicle_light_mode_keys_[mode]), vehicle_light_mode_ == mode))
                    vehicle_light_mode_ = mode;
            }
            ImGui::EndCombo();
        }
        if (value_button(text(Text::ApplyVehicleLights), game_features::vehicle_lights_available()))
            game_features::set_vehicle_lights(vehicle_light_mode_);
        value_slot();
        if (ImGui::BeginCombo(text(Text::VehicleDoorLock), text(vehicle_door_lock_keys_[vehicle_door_lock_]))) {
            for (int status = 0; status < static_cast<int>(std::size(vehicle_door_lock_keys_)); ++status) {
                if (ImGui::Selectable(text(vehicle_door_lock_keys_[status]), vehicle_door_lock_ == status))
                    vehicle_door_lock_ = status;
            }
            ImGui::EndCombo();
        }
        if (value_button(text(Text::ApplyVehicleDoorLock), game_features::set_vehicle_door_lock_available()))
            game_features::set_vehicle_door_lock(vehicle_door_lock_);
        ImGui::SliderInt(text(Text::VehicleExtraId), &vehicle_extra_id_, 0, 14);
        if (value_button(text(Text::ToggleVehicleExtra), game_features::vehicle_extra_available(), false))
            game_features::toggle_vehicle_extra(vehicle_extra_id_);
    }

    void draw_vehicle_damage() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleDamageSection));
        const bool controls = game_features::vehicle_controls_available();
        flow_begin();
        if (flow_button(text(Text::EmptyVehicleFuel), controls && game_features::vehicle_fuel_value_available()))
            game_features::set_current_vehicle_fuel_value(0.0f);
        if (flow_button(text(Text::DirtyVehicle), controls)) game_features::dirty_current_vehicle();
        if (flow_button(text(Text::BurstVehicleTyres), game_features::burst_vehicle_tyres_available(), true))
            game_features::burst_current_vehicle_tyres();
        if (flow_button(text(Text::KillVehicleEngine), controls && game_features::kill_vehicle_engine_available(), true))
            game_features::kill_current_vehicle_engine();
        if (flow_button(text(Text::BreakVehicleDoors), game_features::break_vehicle_doors_available(), true))
            game_features::break_current_vehicle_doors();
        if (flow_button(text(Text::ExplodeVehicle), game_features::explode_vehicle_available(), true))
            game_features::explode_current_vehicle();
    }

    void draw_vehicle_tab() {
        draw_vehicle_current();
        draw_vehicle_protection();
        draw_vehicle_spawn();
        draw_vehicle_paint_section();
        draw_vehicle_performance();
        draw_vehicle_controls();
        draw_vehicle_damage();
    }

    void draw_weapons_ammo() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponRefillSection));
        flow_begin();
        if (flow_button(text(Text::RefillCurrentWeapon), game_features::ammo_refill_available()))
            game_features::refill_current_weapon();
        if (flow_button(text(Text::FillBestWeaponClip), game_features::fill_best_weapon_clip_available()))
            game_features::fill_best_weapon_clip();
        group_gap();
        option_grid({cell(Option::InfiniteAmmoAllWeapons), cell(Option::AutoRefillAmmo),
            cell(Option::InfiniteAmmoClip), cell(Option::InfiniteAmmo)});
    }

    void draw_weapons_collections() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponCollectionsSection));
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
        // The button applies the type and the amount: full label, directly below them.
        flow_begin();
        if (flow_button(text(Text::SetAmmoByType), game_features::set_ammo_by_type_available()))
            game_features::set_ammo_by_type(ammo_type_index_, ammo_type_amount_);
        group_gap();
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
        if (value_button(text(Text::GiveWeaponCollection), game_features::give_weapon_collection_available(), false))
            game_features::give_weapon_collection(weapon_collection_index_);
        if (flow_button(text(Text::GiveLargestWeaponCollection), game_features::weapon_collection_scan_available() &&
                !game_features::weapon_collection_scan_pending()))
            game_features::give_largest_weapon_collection();
        if (game_features::weapon_collection_scan_pending()) {
            gap(ui_style::kSpaceXS);
            ImGui::TextWrapped("%s", text(Text::WeaponCollectionScanning));
        }
    }

    void draw_weapons_combat() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponModifiersSection));
        option_grid({cell(Option::OneShotKill), cell(Option::TeleportGun)});
        group_gap();
        ImGui::BeginDisabled(!game_features::player_accuracy_available());
        if (ImGui::SliderInt(text(Text::PlayerAccuracy), &player_accuracy_, 0, 100))
            game_features::set_player_accuracy(player_accuracy_);
        ImGui::EndDisabled();
    }

    void draw_weapons_remove() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponRemoveSection));
        flow_begin();
        if (flow_button(text(Text::HideCarriedWeapons), game_features::hide_carried_weapons_available()))
            game_features::hide_carried_weapons();
        if (flow_button(text(Text::DropCurrentWeapon), game_features::weapon_drop_available(), true))
            game_features::drop_current_weapon();
        if (flow_button(text(Text::RemoveAllAmmo), game_features::remove_all_ammo_available(), true))
            game_features::remove_all_ammo();
    }

    void draw_weapons_tab() {
        draw_weapons_ammo();
        draw_weapons_get();
        draw_weapons_collections();
        draw_weapons_combat();
        draw_weapons_remove();
    }

    // A button for a one-shot in-game cheat, in the current flow. Disabled while the feature is unavailable
    // or another player action is pending; the tooltip says why when the game's own cheat call is missing.
    bool cheat_button(Text label, builtin_cheats::Action action) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const bool available = builtin_cheats::action_available(action);
        const bool clicked = flow_button(text(label), available && !game_features::queue_busy());
        cheat_call_tooltip(available);
        if (clicked) builtin_cheats::run_action(action);
        return clicked;
    }

    // Tooltip of a disabled cheat button whose reason is the game's cheat call (previous item).
    void cheat_call_tooltip(bool available) {
        if (!available && !builtin_cheats::game_cheats_available() &&
            ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("%s", i18n::utf8(language_, Text::GameCheatNeedsCall));
    }

    void draw_cheats_player() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        using builtin_cheats::Action;
        section(text(Text::CheatSecPlayer));
        flow_begin();
        cheat_button(Text::CheatCash, Action::Cash);
        cheat_button(Text::CheatBodyArmor, Action::BodyArmor);
        cheat_button(Text::CheatParachute, Action::Parachute);
        cheat_button(Text::CheatRaiseWanted, Action::RaiseWanted);
        cheat_button(Text::CheatRaiseHeat, Action::RaiseHeat);
        group_gap();
        option_grid({cell(Option::CheatNoFallDamage), cell(Option::InfiniteFocus), cell(Option::DrunkEffect)});
    }

    void draw_cheats_combat() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        using builtin_cheats::Action;
        section(text(Text::CheatSecCombat));
        flow_begin();
        cheat_button(Text::CheatMaxAmmo, Action::MaxAmmo);
        cheat_button(Text::CheatRocketLauncher, Action::RocketLauncher);
        cheat_button(Text::CheatAllExplosives, Action::AllExplosiveWeapons);
        group_gap();
        option_grid({cell(Option::InfiniteAmmo), cell(Option::InfiniteAmmoClip), cell(Option::CheatIncendiaryAmmo),
            cell(Option::CheatExplosiveShotgun)});
    }

    void draw_cheats_vehicle() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CheatSecVehicle));
        flow_begin();
        cheat_button(Text::CheatRepairVehicle, builtin_cheats::Action::RepairVehicle);
        group_gap();
        option_grid({cell(Option::Nitro)});
    }

    void draw_cheats_world() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        using builtin_cheats::Action;
        section(text(Text::CheatSecWorld));
        flow_begin();
        cheat_button(Text::CheatTimeForward, Action::TimeForward);
        cheat_button(Text::CheatTimeBack, Action::TimeBack);
        cheat_button(Text::CheatCycleWeather, Action::CycleWeather);
        cheat_button(Text::CheatClearWeather, Action::ClearWeather);
        group_gap();
        option_grid({cell(Option::ClockPause)});
    }

    void draw_cheats_filters() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CheatSecFilters));
        std::vector<GridCell> cells;
        for (int i = 0; i < builtin_cheats::kFilterCount; ++i)
            cells.push_back(cell(static_cast<Option>(static_cast<int>(Option::CheatFilter00) + i)));
        option_grid(cells);
    }

    void draw_cheats_spawn() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CheatSecSpawn));
        const bool available = builtin_cheats::vehicle_available();
        flow_begin();
        for (std::size_t i = 0; i < builtin_cheats::kVehicleCheats.size(); ++i) {
            const bool clicked = flow_button(builtin_cheats::kVehicleCheats[i].name,
                available && !game_features::queue_busy());
            cheat_call_tooltip(available);
            if (clicked) builtin_cheats::spawn_vehicle(i);
        }
    }

    // The four cheats that use the game's single active-cheat slot. Exploding Balls runs alone;
    // Attack Force and Vehicle Force can run together, and Exploding Bottles beside any of them
    // (builtin_cheats::slot_cheats_conflict); ticking a conflicting one switches. The status line
    // says why one is not on or not off yet.
    void draw_cheats_slot() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CheatSecSlot));
        Text status = Text::Count;
        switch (builtin_cheats::slot_status()) {
        case builtin_cheats::SlotStatus::GameCheatActive: status = Text::SlotCheatGameActive; break;
        case builtin_cheats::SlotStatus::Paused: status = Text::SlotCheatPaused; break;
        case builtin_cheats::SlotStatus::WaitingForBalls: status = Text::SlotCheatWaitingBalls; break;
        case builtin_cheats::SlotStatus::NoSaveGuard: status = Text::SlotCheatNoSaveGuard; break;
        case builtin_cheats::SlotStatus::PenaltyApplied: status = Text::SlotCheatPenalty; break;
        case builtin_cheats::SlotStatus::CallsOff: status = Text::SlotCheatCallsOff; break;
        case builtin_cheats::SlotStatus::SuspendedRefused: status = Text::SlotCheatSuspendedTryLater; break;
        case builtin_cheats::SlotStatus::Idle: break;
        }
        const bool bottles_stuck = builtin_cheats::bottles_stuck();
        const bool pair_stuck = builtin_cheats::pair_stuck();
        if (status != Text::Count || bottles_stuck || pair_stuck) {
            if (status != Text::Count) readout("%s", text(status));
            if (bottles_stuck) readout("%s", text(Text::BottlesStuckOn));
            if (pair_stuck) readout("%s", text(Text::ForcePairStuckOn));
            readouts_end();
        }
        option_grid({cell(Option::CheatAttackForce), cell(Option::CheatVehicleForce), cell(Option::CheatExplodingBalls),
            cell(Option::CheatExplodingBottles)});
        // The hint follows what can run together this session (either stack may have fallen back).
        const bool forces = builtin_cheats::forces_stack();
        const bool bottles = builtin_cheats::bottles_stacks();
        help(text(forces && bottles ? Text::CheatSlotHint
                  : forces          ? Text::CheatSlotHintForces
                  : bottles         ? Text::CheatSlotHintBottles
                                    : Text::CheatSlotHintOne));
    }

    // The button-combo options. Keep saving is also in the Progress page's Saving section.
    void draw_cheats_combo() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CheatSecCombo));
        option_grid({cell(Option::CheatsKeepSavingAndProgress), cell(Option::CheatsUnlockBeforeStoryEnd),
            cell(Option::CheatsUnlockAll)});
        help(text(Text::CheatComboHint));
        help(text(Text::CheatsHint));
    }

    void draw_in_game_cheats_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        help(text(Text::InGameCheatsHint));
        draw_cheats_player();
        draw_cheats_combat();
        draw_cheats_vehicle();
        draw_cheats_world();
        draw_cheats_filters();
        draw_cheats_spawn();
        draw_cheats_slot();
        draw_cheats_combo();
    }

    // One row per favorite option: drag grip, star and checkbox, then on the right its startup button
    // and Move up / Move down. Drag a row by its grip onto another row to move it there.
    void draw_favorite_options() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const float frame = ImGui::GetFrameHeight();
        const float grip_width = std::round(frame * 0.6f);
        const float gap = px(ui_style::kSpaceS);
        const float controls_width = frame + px(ui_style::kSpaceM) + frame + px(ui_style::kSpaceXS) + frame;
        const ImGuiPayload* payload = ImGui::GetDragDropPayload();
        const bool dragging_favorite = payload && payload->IsDataType(kFavoriteDragPayload);
        std::optional<std::pair<std::size_t, std::size_t>> pending_move;
        // Copy: a click on a star or a move edits favorites_ while it is drawn.
        const auto favorites = favorites_;
        for (std::size_t index = 0; index < favorites.size(); ++index) {
            const auto option = favorites[index];
            const auto& spec = option_spec(option);
            ImGui::PushID(spec.id);
            const ImVec2 row_min = ImGui::GetCursorScreenPos();
            const float row_x = ImGui::GetCursorPosX();
            const float row_width = ImGui::GetContentRegionAvail().x;
            const bool dragged = dragging_favorite && payload->DataSize > 0 &&
                std::string_view(static_cast<const char*>(payload->Data)) == spec.id;
            if (dragged) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.45f);

            ImGui::InvisibleButton("##grip", ImVec2(grip_width, frame));
            const bool grip_hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (grip_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            draw_grip(ImGui::GetItemRectMin(), ImGui::GetItemRectSize(), grip_hot);
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(kFavoriteDragPayload, spec.id, std::strlen(spec.id) + 1);
                ImGui::TextUnformatted(text(spec.label));
                ImGui::EndDragDropSource();
            }
            ImGui::SameLine(0.0f, gap);
            option_checkbox(option);
            if (autostart_pending(option)) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", text(Text::FavoritesAutostartWaiting));
            }

            ImGui::SameLine(row_x + row_width - controls_width);
            const bool starts = favorite_starts(option);
            ImGui::BeginDisabled(!favorites_autostart_);
            if (startup_button(starts, text(starts ? Text::FavoriteStartsOn : Text::FavoriteStartsOff)))
                set_favorite_starts(option, !starts);
            ImGui::EndDisabled();
            ImGui::SameLine(0.0f, px(ui_style::kSpaceM));
            ImGui::BeginDisabled(index == 0);
            if (ImGui::ArrowButton("##up", ImGuiDir_Up)) pending_move.emplace(index, index - 1);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", text(Text::FavoriteMoveUp));
            ImGui::EndDisabled();
            ImGui::SameLine(0.0f, px(ui_style::kSpaceXS));
            ImGui::BeginDisabled(index + 1 == favorites.size());
            if (ImGui::ArrowButton("##down", ImGuiDir_Down)) pending_move.emplace(index, index + 1);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", text(Text::FavoriteMoveDown));
            ImGui::EndDisabled();
            if (dragged) ImGui::PopStyleVar();

            // The whole row takes a dragged favorite; a line shows where it lands.
            const ImRect row(row_min, ImVec2(row_min.x + row_width, row_min.y + frame));
            if (dragging_favorite && ImGui::BeginDragDropTargetCustom(row, ImGui::GetID("##row"))) {
                const ImGuiPayload* dropped =
                    ImGui::AcceptDragDropPayload(kFavoriteDragPayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
                const auto from = std::find_if(favorites.begin(), favorites.end(), [payload](Option item) {
                    return std::string_view(static_cast<const char*>(payload->Data)) == option_spec(item).id;
                });
                if (from != favorites.end()) {
                    const auto from_index = static_cast<std::size_t>(from - favorites.begin());
                    if (from_index != index) {
                        // Moving down lands below this row, moving up above it.
                        const float half = ImGui::GetStyle().ItemSpacing.y * 0.5f;
                        const float y = from_index < index ? row.Max.y + half : row.Min.y - half;
                        ImGui::GetWindowDrawList()->AddLine(ImVec2(row.Min.x, y), ImVec2(row.Max.x, y),
                            ImGui::GetColorU32(ui_style::kAccent), std::max(1.0f, px(2.0f)));
                    }
                    if (dropped) pending_move.emplace(from_index, index);
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::PopID();
        }
        if (pending_move) move_favorite(pending_move->first, pending_move->second);
    }

    void draw_favorites_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        draw_favorite_vehicles();
        section(text(Text::FavoritesSection));
        draw_favorite_options();
        help(text(Text::FavoritesHelp));
        section(text(Text::FavoritesStartupSection));
        if (ui_style::checkbox(text(Text::FavoritesAutostart), &favorites_autostart_)) {
            save_preference(L"FavoritesAutostart", favorites_autostart_ ? 1u : 0u);
            // The setting applies to the next start; unticking it also cancels a start in progress.
            if (!favorites_autostart_) autostart_pending_.clear();
        }
        help(text(Text::FavoritesAutostartHelp));
    }

    void draw_scripts_tab() {
        // Script tab callbacks must not run while the search index is built.
        lua_scripts::draw_scripts_page(language_, search_indexing_,
            menu_search::pending_jump_tab() == static_cast<int>(MenuTab::Scripts), 8.0f * dpi_scale_);
    }

    void draw_settings_build() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        refresh_build_info();
        section(text(Text::SettingsBuildSection));
        readout(text(Text::LoadedBuild), build_loaded_.c_str(), build_built_.empty() ? "?" : build_built_.c_str());
        if (build_newer_) readout("%s", text(Text::NewerBuildReady));
        if (!loader_message_.empty()) readout("%s", loader_message_.c_str());
        group_gap();
        flow_begin();
        if (flow_button(text(Text::ReloadTrainer), can_reload_)) request_reload();
        group_gap();
        ImGui::BeginDisabled(!can_reload_);
        draw_build_combo();
        ImGui::EndDisabled();
        help(text(Text::BuildToLoadHelp));
    }

    // One row per build: the name, and at the right when it was built.
    void draw_build_combo() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto time_of = [&](const build_list::Row& row) {
            return row.built.empty() ? text(Text::BuildNotBuilt) : row.built.c_str();
        };
        const auto& style = ImGui::GetStyle();
        float width = 0.0f;
        for (const auto& row : build_rows_)
            width = std::max(width, ImGui::CalcTextSize(utf8(row.name).c_str()).x + px(ui_style::kSpaceXL) +
                ImGui::CalcTextSize(time_of(row)).x);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width + style.WindowPadding.x * 2.0f + style.ScrollbarSize, 0.0f),
            ImVec2(FLT_MAX, px(360.0f)));
        const auto current = build_chosen_ >= 0 ? utf8(build_rows_[build_chosen_].name) : std::string();
        if (!ImGui::BeginCombo(text(Text::BuildToLoad), current.c_str())) return;
        if (ImGui::IsWindowAppearing()) refresh_build_info(true);
        else refresh_build_info();
        std::optional<build_list::Row> picked;
        for (std::size_t i = 0; i < build_rows_.size(); ++i) {
            const auto& row = build_rows_[i];
            const bool chosen = static_cast<int>(i) == build_chosen_;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float right = at.x + ImGui::GetContentRegionAvail().x;
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(row.built.empty());
            // The chosen row is only a no-op while it is also the build that runs.
            if (ImGui::Selectable(utf8(row.name).c_str(), chosen) && !(chosen && utf8(row.name) == build_loaded_))
                picked = row;
            ImGui::GetWindowDrawList()->AddText(ImVec2(right - ImGui::CalcTextSize(time_of(row)).x, at.y),
                ImGui::GetColorU32(ImGuiCol_TextDisabled), time_of(row));
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndCombo();
        if (picked) choose_build(*picked);
    }

    void draw_settings_hotkeys() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SettingsHotkeysSection));
        // Key names for the combos; None is translated, the key names are not.
        const std::string none = text(Text::HotkeyNone);
        const char* names[std::size(hotkeys::key_names)];
        std::copy(std::begin(hotkeys::key_names), std::end(hotkeys::key_names), names);
        names[0] = none.c_str();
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
                    hotkey_conflict_until_ = 0;
                } else hotkey_conflict_until_ = GetTickCount64() + 4000;
            }
        }
        if (GetTickCount64() < hotkey_conflict_until_) {
            gap(ui_style::kSpaceXS);
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f), "%s", text(Text::HotkeyConflict));
        }
        help(text(Text::HotkeyHelp));
        group_gap();
        if (ui_style::checkbox(text(Text::ControllerShortcut), &controller_shortcut_)) {
            save_preference(L"ControllerShortcut", controller_shortcut_ ? 1u : 0u);
            set_gamepad_navigation(controller_shortcut_);
        }
        hint(text(Text::ControllerShortcutHelp));
        draw_controller_buttons();
    }

    void draw_settings_display() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SettingsDisplaySection));
        option_grid({check_cell(text(Text::VehicleSpeedometerOverlay), &overlay_enabled_, [this](bool on) {
            save_preference(L"VehicleSpeedometerOverlay", on ? 1u : 0u);
        }), check_cell(text(Text::PauseGameBeforeMenu), &auto_pause_, [this](bool on) {
            save_preference(L"AutoPauseGame", on ? 1u : 0u);
        })});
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
        draw_language_combo();
        if (ImGui::SliderInt(text(Text::MenuOpacity), &menu_opacity_, kMinOpacity, 100, "%d%%",
                ImGuiSliderFlags_AlwaysClamp)) apply_opacity();
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"MenuOpacity", static_cast<DWORD>(menu_opacity_));
    }

    void draw_language_combo() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (!language_preference_) language_preference_ = i18n::load_preference();
        const auto saved = *language_preference_;
        const char* current = saved == i18n::Preference::System ? text(Text::MenuLanguageSystem)
            : i18n::native_name_utf8(i18n::resolve(saved));
        if (!ImGui::BeginCombo(text(Text::MenuLanguage), current)) return;
        std::optional<i18n::Preference> picked;
        if (ImGui::Selectable(text(Text::MenuLanguageSystem), saved == i18n::Preference::System))
            picked = i18n::Preference::System;
        for (std::size_t i = 0; i < i18n::language_count; ++i) {
            const auto language = static_cast<i18n::Language>(i);
            if (!can_draw(language)) continue;
            const auto preference = i18n::preference_for(language);
            if (ImGui::Selectable(i18n::native_name_utf8(language), saved == preference)) picked = preference;
        }
        ImGui::EndCombo();
        if (picked) set_language(*picked);
    }

    void draw_settings_about() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SettingsAboutSection));
        const auto runtime_status = utf8(native_invoker::status());
        readout(text(Text::NativeRuntime), runtime_status.c_str());
        readout("Runner PID  %lu", GetCurrentProcessId());
        readout("%s", text(Text::QqGroup));
        const auto path = gta6master_log::file_path();
        if (!path.empty()) {
            const auto log_path = utf8(path);
            readout("%s", text(Text::LogFile));
            readout("%s", log_path.c_str());
        }
        readout_open_ = false;
    }

    void draw_settings_log() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::SettingsLogSection));
        // The log is not searchable: keep it out of the search index, and skip copying it.
        if (search_indexing_) return;
        const auto lines = gta6master_log::recent();
        // Fills the rest of the page, but never gets too short to read; then the page scrolls.
        const float pad = px(ui_style::kSpaceS);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        begin_child("Log output", ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y, 220.0f * dpi_scale_)),
            ImGuiChildFlags_Borders);
        for (const auto& line : lines) {
            ImGui::TextWrapped("%s", line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    void draw_settings_tab() {
        draw_settings_build();
        draw_settings_hotkeys();
        draw_settings_display();
        draw_settings_about();
        draw_settings_log();
    }

    // Call right after an InputText: the footer's hints treat a focused text field apart from
    // sliders (both are Inputable items).
    void note_text_field() {
        if (ImGui::IsItemFocused()) text_field_focused_ = true;
    }

    // Settings tab: what each controller button does, with the Xbox and PlayStation names. Plain
    // text only, so the D-pad passes over the table.
    void draw_controller_buttons() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const std::string dpad_left = text(Text::ControllerDpadLeft);
        const std::string dpad_left_right = text(Text::ControllerDpadLeftRight);
        const auto ps = [&](const char* symbol, Text name) { return std::string(symbol) + " " + text(name); };
        struct Row {
            Text action;
            std::string xbox;
            std::string playstation;
        };
        const Row table[]{
            {Text::ControllerOpenMenu, "RT + " + dpad_left, "R2 + " + dpad_left},
            {Text::ControllerMove, text(Text::ControllerDpad), text(Text::ControllerDpad)},
            {Text::ControllerSelect, "A", ps("\xC3\x97", Text::ControllerCross)},            // ×
            {Text::ControllerBack, "B", ps("\xE2\x97\x8B", Text::ControllerCircle)},        // ○
            {Text::ControllerSwitchTabs, "LB / RB", "L1 / R1"},
            {Text::ControllerFavorite, "Y", ps("\xE2\x96\xB3", Text::ControllerTriangle)},  // △
            {Text::ControllerAdjust, dpad_left_right, dpad_left_right},
        };
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp |
            ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings;
        if (!ImGui::BeginTable("##controller_buttons", 3, flags)) return;
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        for (const char* header : {text(Text::ControllerAction), "Xbox", "PlayStation"}) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", header);
        }
        for (const auto& row : table) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", text(row.action));
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", row.xbox.c_str());
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", row.playstation.c_str());
        }
        ImGui::EndTable();
    }

    // The status message; the ones with amounts in them get the last deposit's.
    std::string footer_status() const {
        const Text key = game_features::status();
        const char* message = i18n::utf8(language_, key);
        if (key != Text::DepositAllDone && key != Text::DepositAllLimit) return message;
        const auto last = player_progress::last_deposit_all();
        char line[512];
        if (key == Text::DepositAllDone) std::snprintf(line, sizeof(line), message, dollars(last.amount).c_str());
        else std::snprintf(line, sizeof(line), message, dollars(last.amount).c_str(), dollars(last.limit).c_str(),
            dollars(last.left).c_str());
        return line;
    }

    // Footer: the status message, and while the controller drives the menu, small dimmed button
    // hints on the right (Xbox and PlayStation names). The hints are painted, not laid out as
    // items, so the footer keeps its size and the D-pad never lands on them. They hide again on
    // mouse or keyboard input, and when the window is too narrow for them.
    void draw_status_line() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& io = ImGui::GetIO();
        bool keyboard = false;
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_GamepadStart && !keyboard; ++key)
            keyboard = ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false);
        if (keyboard || io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f || ImGui::IsAnyMouseDown() ||
            io.MouseWheel != 0.0f)
            pad_hints_ = false;

        struct Hint {
            std::vector<const char*> chips;
            const char* label;
        };
        std::vector<Hint> hints;
        if (pad_hints_ && controller_shortcut_ && controller_.connected()) {
            if (menu_search::focused_item_inputable() && !text_field_focused_)
                hints.push_back({{"\xE2\x86\x90 \xE2\x86\x92"}, text(Text::PadHintAdjust)});  // ← →
            if (pad_favorite_focused) hints.push_back({{"Y \xE2\x96\xB3"}, text(Text::PadHintFavorite)});  // △
            hints.push_back({{"A \xC3\x97"}, text(Text::ControllerSelect)});                       // ×
            hints.push_back({{"B \xE2\x97\x8B"}, text(Text::PadHintBack)});                       // ○
            hints.push_back({{"LB/L1", "RB/R1"}, text(Text::PadHintTabs)});
        }

        ImGui::PushFont(nullptr, 13.0f);
        const float pad_x = 5.0f * dpi_scale_;
        const float pad_y = 1.0f * dpi_scale_;
        const float chip_gap = 4.0f * dpi_scale_;
        const float label_gap = 5.0f * dpi_scale_;
        const float hint_gap = 14.0f * dpi_scale_;
        const auto chip_width = [&](const char* chip) { return ImGui::CalcTextSize(chip).x + pad_x * 2.0f; };
        float hints_width = 0.0f;
        for (const auto& hint : hints) {
            if (hints_width > 0.0f) hints_width += hint_gap;
            for (const auto* chip : hint.chips) hints_width += chip_width(chip) + chip_gap;
            hints_width += label_gap - chip_gap + ImGui::CalcTextSize(hint.label).x;
        }
        const float small_height = ImGui::GetFontSize();
        ImGui::PopFont();

        const float available = ImGui::GetContentRegionAvail().x;
        if (hints_width > available * 0.7f) hints.clear();  // Too narrow: the status comes first.
        const ImVec2 line = ImGui::GetCursorScreenPos();
        const float line_height = ImGui::GetTextLineHeight();
        if (hints.empty()) {
            ImGui::TextWrapped("%s", footer_status().c_str());
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + available - hints_width - hint_gap);
        ImGui::TextUnformatted(footer_status().c_str());
        ImGui::PopTextWrapPos();

        ImGui::PushFont(nullptr, 13.0f);
        auto* draw = ImGui::GetWindowDrawList();
        const ImU32 chip_fill = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.8f);
        const ImU32 chip_border = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.45f);
        const ImU32 chip_text = ImGui::GetColorU32(ImGuiCol_Text, 0.75f);
        const ImU32 label_text = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const float chip_height = small_height + pad_y * 2.0f;
        const float top = line.y + (line_height - chip_height) * 0.5f;
        float x = line.x + available - hints_width;
        for (const auto& hint : hints) {
            for (const auto* chip : hint.chips) {
                const float width = chip_width(chip);
                draw->AddRectFilled(ImVec2(x, top), ImVec2(x + width, top + chip_height), chip_fill, 3.0f * dpi_scale_);
                draw->AddRect(ImVec2(x, top), ImVec2(x + width, top + chip_height), chip_border, 3.0f * dpi_scale_);
                draw->AddText(ImVec2(x + pad_x, top + pad_y), chip_text, chip);
                x += width + chip_gap;
            }
            x += label_gap - chip_gap;
            draw->AddText(ImVec2(x, top + pad_y), label_text, hint.label);
            x += ImGui::CalcTextSize(hint.label).x + hint_gap;
        }
        ImGui::PopFont();
    }

    // Controller LB (-1) / RB (1): opens the previous or next sidebar category, wrapping around
    // and skipping a hidden Favorites, and closes a search the same way a click on the sidebar does.
    // The page's first item gets the gamepad cursor on the next frame (ImGui's default).
    void step_tab(int step) {
        pad_tab_step_ = 0;
        if (step == 0) return;
        std::vector<MenuTab> tabs;
        for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i) {
            const auto tab = static_cast<MenuTab>(i);
            if (tab != MenuTab::Favorites || favorites_tab_visible()) tabs.push_back(tab);
        }
        if (tabs.size() < 2) return;
        const auto current = std::find(tabs.begin(), tabs.end(), current_tab_);
        const int count = static_cast<int>(tabs.size());
        const int index = current == tabs.end() ? 0 : static_cast<int>(current - tabs.begin());
        current_tab_ = tabs[static_cast<std::size_t>(((index + step) % count + count) % count)];
        if (search_query_[0] != '\0' || search_view_hold_ || search_box_active_) {
            search_query_[0] = '\0';
            search_clear_request_ = true;
            search_view_hold_ = false;
        }
        ImGui::SetNavCursorVisible(true);
    }

    void draw_tab_contents(MenuTab tab) {
        readout_open_ = false;
        flow_first_ = true;
        switch (tab) {
        case MenuTab::Favorites: draw_favorites_tab(); break;
        case MenuTab::Player: draw_player_tab(); break;
        case MenuTab::Vehicle: draw_vehicle_tab(); break;
        case MenuTab::Weapons: draw_weapons_tab(); break;
        case MenuTab::InGameCheats: draw_in_game_cheats_tab(); break;
        case MenuTab::Teleport: draw_teleport_tab(); break;
        case MenuTab::World: draw_world_tab(); break;
        case MenuTab::Progress: draw_progress_tab(); break;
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
        begin_window("##search_index", nullptr, index_flags);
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
            SearchEntry entry{static_cast<MenuTab>(item.tab), std::move(item.label), std::move(item.section),
                std::move(item.header)};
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
        note_text_field();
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

    // Replaces the page while the search box has text, or while it is focused with recent searches.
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
            if (list_row(recent_searches_[static_cast<std::size_t>(i)].c_str(), current, 0, ImGui::GetFrameHeight()) ||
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
            const float row_screen_right = row_min.x + ImGui::GetContentRegionAvail().x;
            // The highlight of an option row is drawn behind it, in a lower draw channel.
            const bool highlight = current && entry.option;
            auto* draw_list = ImGui::GetWindowDrawList();
            ImDrawListSplitter split;
            if (highlight) {
                split.Split(draw_list, 2);
                split.SetCurrentChannel(draw_list, 1);
            }
            float label_end{};
            bool crumb_drawn = false;
            // Where the control lives, dimmed and right-aligned: "Tab / Section".
            std::string crumb(menu_search::visible_label(text(menu_tab_labels[static_cast<int>(entry.tab)])));
            if (!entry.section.empty()) crumb += "  /  " + entry.section;
            if (entry.option) {
                const auto& spec = option_spec(*entry.option);
                // enabled() changes once the game thread applies the request, so log the request.
                const bool was_enabled = spec.enabled();
                bool toggled = option_checkbox(*entry.option);
                if (current && search_enter_ && spec.available()) {
                    spec.set(!spec.enabled());
                    toggled = true;
                    search_focus_request_ = true;
                }
                label_end = ImGui::GetItemRectMax().x;
                if (toggled) {
                    remember_search();
                    gta6master_log::write(std::string("Menu search: switched ") + spec.id +
                        (was_enabled ? " off." : " on."));
                }
            } else {
                if (list_row(entry.label.c_str(), current, 0, ImGui::GetFrameHeight(), crumb.c_str()) ||
                    (current && search_enter_))
                    jump_to_search_result(entry);
                crumb_drawn = true;
            }
            if (current && search_cursor_moved_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
            const float option_bottom = ImGui::GetItemRectMax().y;
            if (!crumb_drawn) {
                const float crumb_width = ImGui::CalcTextSize(crumb.c_str()).x;
                const float window_x = ImGui::GetWindowPos().x - ImGui::GetScrollX();
                const float crumb_inset = style.FramePadding.x;
                ImGui::SameLine(std::max(row_right - crumb_inset - crumb_width,
                    label_end - window_x + style.ItemSpacing.x * 2.0f));
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", crumb.c_str());
            }
            if (highlight) {
                split.SetCurrentChannel(draw_list, 0);
                draw_list->AddRectFilled(row_min, ImVec2(row_screen_right,
                    std::max(option_bottom, ImGui::GetItemRectMax().y)),
                    ImGui::GetColorU32(ImGuiCol_Header, 0.6f), style.FrameRounding);
                split.Merge(draw_list);
            }
            ImGui::PopID();
        }
    }

    void jump_to_search_result(const SearchEntry& entry) {
        remember_search();
        menu_search::request_jump(static_cast<int>(entry.tab), entry.label, entry.header);
        select_tab_ = entry.tab;
        search_query_[0] = '\0';
        search_clear_request_ = true;
        gta6master_log::write("Menu search: opened \"" + entry.label + "\".");
    }

    // The top-level categories, one row each, left of the page. Scrolls by itself when too short.
    void draw_sidebar(float height) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        // The pill's left edge is on the page grid (the title's edge); text is inset 12 px inside it.
        const float inset = 0.0f;
        const float pad_left = px(ui_style::kSpaceM);
        const float pad_right = px(ui_style::kSpaceS);
        const float row_height = 34.0f * dpi_scale_;
        float widest = 0.0f;
        for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i) {
            if (static_cast<MenuTab>(i) == MenuTab::Favorites && !favorites_tab_visible()) continue;
            const auto label = menu_search::visible_label(text(menu_tab_labels[i]));
            widest = std::max(widest, ImGui::CalcTextSize(label.data(), label.data() + label.size()).x);
        }
        const float width = std::clamp(widest + pad_left + pad_right + inset * 2.0f,
            120.0f * dpi_scale_, 180.0f * dpi_scale_);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f * dpi_scale_));
        begin_child("MenuSidebar", ImVec2(width, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        auto* draw = ImGui::GetWindowDrawList();
        const ImU32 accent = ImGui::ColorConvertFloat4ToU32(ui_style::kAccent);
        for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i) {
            const auto tab = static_cast<MenuTab>(i);
            if (tab == MenuTab::Favorites && !favorites_tab_visible()) continue;
            const char* full = text(menu_tab_labels[i]);
            const auto label = menu_search::visible_label(full);
            const char* label_end = label.data() + label.size();
            ImGui::SetCursorPosX(inset);
            const float row_width = ImGui::GetContentRegionAvail().x - inset;
            // The row is a real item; its own text and highlight are hidden and drawn below.
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            const bool clicked = ImGui::Selectable(full, false, ImGuiSelectableFlags_NoPadWithHalfSpacing,
                ImVec2(row_width, row_height));
            ImGui::PopStyleColor(4);
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            // While the search shows, no category is open.
            const bool open = !search_view_shown_ && current_tab_ == tab;
            if (open) {
                draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_TabSelected), 6.0f * dpi_scale_);
                draw->AddRectFilled(ImVec2(min.x, min.y + 7.0f * dpi_scale_),
                    ImVec2(min.x + 3.0f * dpi_scale_, max.y - 7.0f * dpi_scale_), accent, 2.0f * dpi_scale_);
            } else if (hovered) {
                draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.6f), 6.0f * dpi_scale_);
            }
            const ImVec2 at(min.x + pad_left, min.y + (row_height - ImGui::GetTextLineHeight()) * 0.5f);
            const float right = max.x - pad_right;
            const ImU32 colour = open ? accent : ImGui::GetColorU32(ImGuiCol_Text);
            const ImVec2 size = ImGui::CalcTextSize(label.data(), label_end);
            if (size.x <= right - at.x) {
                draw->AddText(at, colour, label.data(), label_end);
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, colour);
                ImGui::RenderTextEllipsis(draw, at, ImVec2(right, at.y + size.y), right, label.data(), label_end, &size);
                ImGui::PopStyleColor();
                if (hovered) ImGui::SetTooltip("%.*s", static_cast<int>(label.size()), label.data());
            }
            if (clicked) {
                current_tab_ = tab;
                // A search replaces the page: close it so the category shows.
                if (search_query_[0] != '\0' || search_view_hold_ || search_box_active_) {
                    search_query_[0] = '\0';
                    search_clear_request_ = true;
                    search_view_hold_ = false;
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    HRESULT draw() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (fonts_dirty_) load_fonts();
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        // The pad drives the menu only while it has focus: the game gets the pad otherwise.
        controller_.feed_imgui(ImGui::GetIO(), controller_shortcut_ && GetForegroundWindow() == window_);
        ImGui::NewFrame();
        pad_favorite_focused = false;
        text_field_focused_ = false;
        if (overlay_active_) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr auto overlay_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
            begin_window("gta6master-speedometer", nullptr, overlay_flags);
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
        begin_window("gta6master", nullptr, flags);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) search_focus_request_ = true;
        const auto& style = ImGui::GetStyle();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ui_style::kAccent);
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
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.20f, 0.20f, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
        if (ImGui::Button("X###CloseMenu", ImVec2(close_size, close_size))) close_requested_ = true;
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            close_button_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
                static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(Text::CloseMenu));
        // One line per boundary: the page child's border is the line under the header and above the
        // footer, and the footer has its own border. No separators on top of them.
        // One line of status text with 8 px above and below, the child's border included. Longer text is
        // cut, so it is shown in full as a tooltip.
        const float footer_padding_y = px(ui_style::kSpaceS);
        const float footer_height = ImGui::GetTextLineHeight() + footer_padding_y * 2.0f +
            style.ChildBorderSize * 2.0f;
        // The page child (or the search view) fills the space down to the footer.
        const auto page_height = [&] {
            return std::max(140.0f, ImGui::GetContentRegionAvail().y - footer_height - px(ui_style::kSpaceS));
        };
        gap(ui_style::kSpaceM);
        search_view_shown_ = search_view_visible();
        const float height = page_height();
        if (select_tab_ != MenuTab::Count) current_tab_ = select_tab_;
        select_tab_ = MenuTab::Count;
        // Opens on Favorites when it is shown, else on Player; falls back there when Favorites goes away.
        if (current_tab_ == MenuTab::Count || (current_tab_ == MenuTab::Favorites && !favorites_tab_visible()))
            current_tab_ = favorites_tab_visible() ? MenuTab::Favorites : MenuTab::Player;
        step_tab(pad_tab_step_);
        draw_sidebar(height);
        ImGui::SameLine();
        if (search_view_shown_) {
            begin_child("MenuPages", ImVec2(0.0f, height), ImGuiChildFlags_Borders);
            const ImVec2 pos = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            search_view_rect_ = ImRect(pos.x, pos.y, pos.x + size.x, pos.y + size.y);
            draw_search_view();
            ImGui::EndChild();
        } else {
            // Each category has its own child id, so each keeps its own scroll position.
            char page_id[32];
            std::snprintf(page_id, sizeof(page_id), "MenuPages###%d", static_cast<int>(current_tab_));
            begin_child(page_id, ImVec2(0.0f, height), ImGuiChildFlags_Borders);
            ImGui::PushItemWidth(std::min(300.0f * dpi_scale_, ImGui::GetContentRegionAvail().x * 0.55f));
            menu_search::set_scope(static_cast<int>(current_tab_));
            draw_tab_contents(current_tab_);
            menu_search::set_scope(-1);
            ImGui::PopItemWidth();
            ImGui::EndChild();
        }
        const auto status = footer_status();
        gap(ui_style::kSpaceS);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, footer_padding_y));
        begin_child("MenuStatus", ImVec2(0.0f, footer_height), ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar);
        draw_status_line();
        if (ImGui::GetCursorPosY() > footer_padding_y + ImGui::GetTextLineHeight() * 1.5f &&
            ImGui::IsWindowHovered()) ImGui::SetTooltip("%s", status.c_str());
        ImGui::EndChild();
        ImGui::PopStyleVar();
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
    const Session* session_{};
    Handle reload_event_;
    bool can_reload_{}; // The loader's reload event could be opened.
    LONG message_serial_{};
    std::string loader_message_; // Why the last reload was refused or undone.
    // Settings > Build, from refresh_build_info().
    std::string build_loaded_;
    std::string build_built_;
    bool build_newer_{};
    std::vector<build_list::Row> build_rows_;
    int build_chosen_{-1};
    std::optional<i18n::Preference> language_preference_;
    ULONGLONG next_build_refresh_{};
    HWND window_{};
    std::vector<Option> favorites_;
    std::vector<Option> favorites_stay_off_; // Favorites whose startup button is off (FavoritesNoAutostart).
    char search_query_[128]{};
    std::string search_last_query_;
    std::vector<std::string> recent_searches_;
    std::vector<SearchEntry> search_index_;
    std::size_t search_index_logged_{};
    bool readout_open_{};
    float flow_right_{};
    float slot_x_{}; // Screen x of the Set button, from value_slot().
    bool flow_first_{true};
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
    MenuTab current_tab_{MenuTab::Count}; // The open category; Count until first drawn.
    int pad_tab_step_{};                 // Controller LB (-1) / RB (1) tap for this frame.
    bool favorites_autostart_{};
    std::vector<AutostartEntry> autostart_pending_;
    ULONGLONG autostart_ready_since_{};
    bool autostart_player_seen_{};
    ULONGLONG next_autostart_{};
    bool overlay_enabled_{};
    bool auto_pause_{};
    bool water_avoidance_disabled_{};
    bool street_finding_disabled_{};
    bool overlay_active_{};
    int player_accuracy_{100};
    std::int64_t cash_amount_{999999};
    std::int64_t bank_amount_{1000000};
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
    float focus_depletion_{1.0f};
    int progress_character_{};
    int attribute_ranks_[2][4]{{100, 100, 100, 100}, {100, 100, 100, 100}};
    int criminal_score_[2]{};
    bool criminal_score_edited_[2]{};
    int relationship_points_{50};
    bool relationship_edited_{};
    static constexpr int spawn_view_favorites = -3;
    static constexpr int spawn_view_recent = -2;
    static constexpr int spawn_view_all = -1; // 0 and up: vehicle_spawn categories.
    static constexpr std::size_t recent_vehicle_limit = 12;
    int spawn_view_{spawn_view_all};
    std::uint64_t spawn_model_{}; // 0: nothing selected.
    std::vector<std::uint64_t> vehicle_favorites_;
    std::vector<std::uint64_t> recent_vehicles_;
    bool search_indexing_{};
    ULONGLONG hotkey_conflict_until_{}; // GetTickCount64 deadline of the hotkey conflict message.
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
    bool spawn_enter_vehicle_{true};  // Spawn options start on: the usual way to use a spawn.
    bool spawn_unlocked_{true};
    bool spawn_game_placement_{};
    bool spawn_seated_by_game_{true}; // What the greyed-out "enter" and "unlocked" boxes show with the game's placement.
    int speed_unit_{1};
    hotkeys::Bindings hotkeys_{hotkeys::resolve({})};
    bool close_requested_{}; // Set by the X button in draw(), handled by run().
    bool paused_by_menu_{};  // The menu sent Esc to pause the game when it opened.
    bool controller_shortcut_{true};
    int menu_opacity_{85};
    bool pad_hints_{};           // The controller was used last (not the mouse or keyboard).
    bool text_field_focused_{};  // This frame: the focused item is a text field.
    Controller controller_;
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
    bool fonts_dirty_{};
    bool japanese_first_{}; // The font order the loaded fonts were merged in.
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

// Runs the menu on the game window until the stop event is set or the window is gone.
// `session` is the loader's.
Exit run_menu(HINSTANCE instance, HWND game, HANDLE stop, Session& session,
    const std::function<void(Startup)>& report) {
    Menu menu(instance, &session);
    if (!menu.initialize(game)) {
        gta6master_log::write("Startup failed: menu renderer initialization failed.");
        report(Startup::GraphicsError);
        gta6master_log::shutdown();
        return Exit::Unloading;
    }
    gta6master_log::write("gta6master menu initialized.");
    gta6master_log::install_exception_reporter();
    lua_scripts::initialize();
    if (!host_input::install(menu.window()))
        gta6master_log::write("Host foreground filter unavailable; the runner may keep reading input while the menu is focused.");
    report(Startup::Ready);
    // The trainer can start before the game image is ready, so keep retrying for a while.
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
    menu.run(game, stop, session.menu_open);
    runtime_stop.store(true);
    const bool host_input_restored = host_input::uninstall();
    const bool pad_filter_restored = pad_filter::uninstall();
    lua_scripts::shutdown();
    if (runtime_thread.joinable()) runtime_thread.join();
    // With the game still there this is a reload, and the loader waits 30 s for it.
    const bool cleaned = game_features::shutdown(IsWindow(game) ? 20000 : 3000);
    if (!cleaned) gta6master_log::write("Timed out restoring temporary trainer settings before unload.");
    gta6master_log::write("gta6master menu session is stopping.");
    const bool stopped = native_invoker::shutdown() && host_input_restored && pad_filter_restored;
    if (!stopped) gta6master_log::write("Hook shutdown failed; the DLL remains pinned.");
    gta6master_log::set_game_image(0, 0);
    gta6master_log::remove_exception_reporter();
    gta6master_log::shutdown();
    if (!stopped) return Exit::Pinned;
    return cleaned ? Exit::Unloading : Exit::Unclean;
}

void log_carried_latches() {
    static constexpr const char* names[]{"script calls", "person spawning", "Pay 'n' Spray unlocks",
        "code writes of the built-in cheats", "code writes of Scooter delivery", "the Drunk companion list",
        "BuckMe", "No Bret pickup cooldown", "Bret's early payment", "code writes of Bret pickups as Lucia"};
    static_assert(std::size(names) == static_cast<std::size_t>(Carried::Count));
    std::string off;
    for (std::size_t i = 0; i < std::size(names); ++i)
        if (carried::get(static_cast<Carried>(i))) off += (off.empty() ? "" : ", ") + std::string(names[i]);
    if (!off.empty())
        gta6master_log::write("Off since an earlier trainer build in this game process hit a failure: " + off +
            ". Restart the game to use them again.");
}

DWORD run_session(HINSTANCE instance) {
    gta6master_log::initialize();
    gta6master_log::write("gta6master session started in runner PID " +
        std::to_string(GetCurrentProcessId()) + ".");
    const auto pid = GetCurrentProcessId();
    Handle map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, ipc_name(pid, L".state").c_str()));
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, ipc_name(pid, L".ready").c_str()));
    Handle stop(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, L".stop").c_str()));
    if (!map && !ready && !stop) {
        gta6master_log::write("Startup failed: no loader session. gta6master-loader.dll in vodka's mods folder starts the trainer.");
        gta6master_log::shutdown();
        return 1;
    }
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
    carried::attach(session.data->carried);
    log_carried_latches();
    const auto result = run_menu(instance, game, stop.value, *session.data, report);
    InterlockedExchange(&session.data->exit, static_cast<LONG>(result));
    if (result == Exit::Pinned) {
        // The hooks that stay installed still run code that reads the carried slots, so the view
        // stays mapped until the process ends.
        session.data = nullptr;
        return 2;
    }
    carried::detach();
    return 0;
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
