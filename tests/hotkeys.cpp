// Hotkey bindings: defaults, None, unknown registry values, collisions and assignment checks.
#include "hotkeys.hpp"

#include <cstdio>

namespace {

using namespace hotkeys;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

constexpr std::size_t at(HotkeyAction action) { return static_cast<std::size_t>(action); }

}  // namespace

int main() {
    {
        const auto bindings = resolve({});
        expect(bindings[at(HotkeyAction::MenuPrimary)] == kInsert, "menu key 1 defaults to Insert");
        expect(bindings[at(HotkeyAction::MenuSecondary)] == kHome, "menu key 2 defaults to Home");
        expect(bindings[at(HotkeyAction::Waypoint)] == kEnd, "waypoint key defaults to End");
        expect(bindings[at(HotkeyAction::GameSpeed)] == kNone, "game speed key defaults to None");
        expect(bindings[at(HotkeyAction::ClearWanted)] == kNone, "clear wanted key defaults to None");
        expect(bindings[at(HotkeyAction::BringSecondCharacter)] == kNone, "bring key defaults to None");
        expect(bindings[at(HotkeyAction::CopyCoordinates)] == kNone, "copy coordinates key defaults to None");
        expect(bindings[at(HotkeyAction::GoToCoordinates)] == kNone, "go to coordinates key defaults to None");
        expect(bindings[at(HotkeyAction::ReloadTrainer)] == kNone, "reload trainer key defaults to None");
    }
    {
        StoredValues stored{};
        stored[at(HotkeyAction::MenuPrimary)] = kNone;
        stored[at(HotkeyAction::MenuSecondary)] = kNone;
        stored[at(HotkeyAction::Waypoint)] = kNone;
        stored[at(HotkeyAction::GameSpeed)] = kPageUp;
        stored[at(HotkeyAction::ClearWanted)] = kNumpad0 + 5;
        stored[at(HotkeyAction::CopyCoordinates)] = kF6;
        stored[at(HotkeyAction::GoToCoordinates)] = kF8;
        stored[at(HotkeyAction::ReloadTrainer)] = kF9;
        const auto bindings = resolve(stored);
        expect(bindings[at(HotkeyAction::MenuPrimary)] == kInsert, "menu key 1 cannot be None");
        expect(bindings[at(HotkeyAction::MenuSecondary)] == kNone, "menu key 2 keeps None");
        expect(bindings[at(HotkeyAction::Waypoint)] == kNone, "waypoint key keeps None");
        expect(bindings[at(HotkeyAction::GameSpeed)] == kPageUp, "stored Page Up is used");
        expect(bindings[at(HotkeyAction::ClearWanted)] == kNumpad0 + 5, "stored Numpad 5 is used");
        expect(bindings[at(HotkeyAction::CopyCoordinates)] == kF6, "stored F6 is used");
        expect(bindings[at(HotkeyAction::GoToCoordinates)] == kF8, "stored F8 is used");
        expect(bindings[at(HotkeyAction::ReloadTrainer)] == kF9, "stored F9 is used");
    }
    {
        StoredValues stored{};
        stored[at(HotkeyAction::Waypoint)] = 0x41;  // 'A' is not offered.
        stored[at(HotkeyAction::GameSpeed)] = 0x41;
        const auto bindings = resolve(stored);
        expect(bindings[at(HotkeyAction::Waypoint)] == kEnd, "unknown value falls back to the default");
        expect(bindings[at(HotkeyAction::GameSpeed)] == kNone, "unknown value on a new key gives None");
    }
    {
        StoredValues stored{};
        stored[at(HotkeyAction::MenuPrimary)] = kF7;
        stored[at(HotkeyAction::MenuSecondary)] = kF7;
        stored[at(HotkeyAction::ClearWanted)] = kEnd;
        stored[at(HotkeyAction::CopyCoordinates)] = kInsert;
        stored[at(HotkeyAction::GoToCoordinates)] = kInsert;
        const auto bindings = resolve(stored);
        expect(bindings[at(HotkeyAction::MenuPrimary)] == kF7, "first holder keeps a shared key");
        expect(bindings[at(HotkeyAction::MenuSecondary)] == kNone, "optional duplicate becomes None");
        expect(bindings[at(HotkeyAction::Waypoint)] == kEnd, "waypoint keeps End");
        expect(bindings[at(HotkeyAction::ClearWanted)] == kNone, "later duplicate of End becomes None");
        expect(bindings[at(HotkeyAction::CopyCoordinates)] == kInsert, "unique Insert is kept");
        expect(bindings[at(HotkeyAction::GoToCoordinates)] == kNone, "later duplicate of Insert becomes None");
    }
    {
        const auto bindings = resolve({});
        expect(!can_assign(bindings, HotkeyAction::GameSpeed, kInsert), "a key in use is refused");
        expect(can_assign(bindings, HotkeyAction::GameSpeed, kPageDown), "a free key is allowed");
        expect(can_assign(bindings, HotkeyAction::MenuPrimary, kInsert), "re-picking its own key is allowed");
        expect(!can_assign(bindings, HotkeyAction::MenuPrimary, kNone), "None is refused for menu key 1");
        expect(can_assign(bindings, HotkeyAction::Waypoint, kNone), "None is allowed for the waypoint key");
        expect(can_assign(bindings, HotkeyAction::ClearWanted, kNone), "None never conflicts");
        expect(!can_assign(bindings, HotkeyAction::ClearWanted, 0x41), "a key outside the list is refused");
        expect(can_assign(bindings, HotkeyAction::CopyCoordinates, kNumpad0 + 1), "copy coordinates accepts a free key");
        expect(!can_assign(bindings, HotkeyAction::GoToCoordinates, kHome), "go to coordinates refuses a key in use");
        expect(can_assign(bindings, HotkeyAction::GoToCoordinates, kNone), "go to coordinates allows None");
    }
    expect(option_index(kNone) == 0, "None is the first option");
    expect(option_index(kNumpad0 + 9) == std::size(key_options) - 1, "Numpad 9 is the last option");
    expect(option_index(0x41) == 0, "unknown keys map to None");

    if (failures == 0) std::printf("hotkeys: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
