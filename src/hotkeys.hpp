#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// Menu hotkeys: the actions that can have a key, the keys they can use, and how stored choices
// become bindings. Pure logic with no Windows, ImGui or Native calls, so it is unit tested
// (tests/hotkeys.cpp). The menu (src/app.cpp) adds labels, polls the keys and runs the actions.
//
// Adding a hotkey: add a HotkeyAction before Count, a matching hotkey_specs row in the same
// position, a label in app.cpp's hotkey_labels and a case in Menu::run_hotkey_action.
namespace hotkeys {

// Windows virtual-key codes (the values of the VK_* macros; app.cpp checks them).
using Key = std::uint32_t;
inline constexpr Key kNone = 0;
inline constexpr Key kPageUp = 0x21, kPageDown = 0x22, kEnd = 0x23, kHome = 0x24, kInsert = 0x2D,
    kDelete = 0x2E, kNumpad0 = 0x60, kF5 = 0x74, kF6 = 0x75, kF7 = 0x76, kF8 = 0x77, kF9 = 0x78,
    kF10 = 0x79;

enum class HotkeyAction : std::size_t {
    MenuPrimary, MenuSecondary, Waypoint, GameSpeed, ClearWanted, BringSecondCharacter,
    CopyCoordinates, GoToCoordinates, ReloadTrainer, Count
};
inline constexpr std::size_t kActionCount = static_cast<std::size_t>(HotkeyAction::Count);

struct HotkeySpec {
    HotkeyAction action;
    // REG_DWORD under HKCU\Software\gta6master. Persisted, so never rename one.
    const wchar_t* registry_name;
    Key default_key;
    // A required hotkey can never be None (the menu must stay reachable).
    bool required;
};

inline constexpr HotkeySpec hotkey_specs[]{
    {HotkeyAction::MenuPrimary, L"MenuHotkeyPrimary", kInsert, true},
    {HotkeyAction::MenuSecondary, L"MenuHotkeySecondary", kHome, false},
    {HotkeyAction::Waypoint, L"WaypointHotkey", kEnd, false},
    {HotkeyAction::GameSpeed, L"GameSpeedHotkey", kNone, false},
    {HotkeyAction::ClearWanted, L"ClearWantedHotkey", kNone, false},
    {HotkeyAction::BringSecondCharacter, L"BringSecondCharacterHotkey", kNone, false},
    {HotkeyAction::CopyCoordinates, L"CopyCoordinatesHotkey", kNone, false},
    {HotkeyAction::GoToCoordinates, L"GoToCoordinatesHotkey", kNone, false},
    {HotkeyAction::ReloadTrainer, L"ReloadTrainerHotkey", kNone, false},
};
static_assert(std::size(hotkey_specs) == kActionCount);
constexpr bool hotkey_specs_in_order() {
    for (std::size_t i = 0; i < kActionCount; ++i)
        if (static_cast<std::size_t>(hotkey_specs[i].action) != i) return false;
    return true;
}
static_assert(hotkey_specs_in_order(), "hotkey_specs must follow the HotkeyAction order");

// Every key a hotkey can use, in menu order. None comes first and is not offered for a
// required hotkey.
inline constexpr Key key_options[]{
    kNone, kInsert, kF5, kHome, kF6, kF7, kF8, kF9, kF10, kEnd, kDelete, kPageUp, kPageDown,
    kNumpad0, kNumpad0 + 1, kNumpad0 + 2, kNumpad0 + 3, kNumpad0 + 4, kNumpad0 + 5, kNumpad0 + 6,
    kNumpad0 + 7, kNumpad0 + 8, kNumpad0 + 9,
};
// English key names, parallel to key_options. The menu translates None itself.
inline constexpr const char* key_names[]{
    "None", "Insert", "F5", "Home", "F6", "F7", "F8", "F9", "F10", "End", "Delete", "Page Up",
    "Page Down", "Numpad 0", "Numpad 1", "Numpad 2", "Numpad 3", "Numpad 4", "Numpad 5",
    "Numpad 6", "Numpad 7", "Numpad 8", "Numpad 9",
};
static_assert(std::size(key_names) == std::size(key_options));

using Bindings = std::array<Key, kActionCount>;
// A registry value per action; nullopt when it is missing or unreadable.
using StoredValues = std::array<std::optional<std::uint32_t>, kActionCount>;

[[nodiscard]] constexpr const HotkeySpec& spec(HotkeyAction action) {
    return hotkey_specs[static_cast<std::size_t>(action)];
}
[[nodiscard]] bool is_option(Key key);
// Index of `key` in key_options, or 0 (None) when it is not there.
[[nodiscard]] std::size_t option_index(Key key);

// Turns stored values into bindings. A missing or unknown value gives the default; 0 gives None
// unless the hotkey is required. Where two hotkeys hold the same key, the later one gives way:
// a required one moves to the first free key, an optional one becomes None.
[[nodiscard]] Bindings resolve(const StoredValues& stored);
// True when `action` may use `key`: None only for an optional hotkey, and a real key only when no
// other hotkey holds it.
[[nodiscard]] bool can_assign(const Bindings& bindings, HotkeyAction action, Key key);

}  // namespace hotkeys
