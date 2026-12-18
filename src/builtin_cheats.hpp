#pragma once

// The game's built-in (button-combo) cheats as trainer features. Toggles re-implement the cheat's
// Natives (analysis of script c3607fd5, Scarlett 1.0.2.1) so that any number can be on at once and
// the game's single active-cheat slot is never touched. One-shot buttons that the game handles in
// script (cash, ammo, armour, weapons, vehicle spawns, weather cycle) call the game's own cheat
// handler through script_call. This header holds only pure logic and constants so that
// tests/builtin_cheats.cpp can compile it without the game.

#include <array>
#include <cstddef>
#include <cstdint>

namespace native_invoker { struct scrGuid; }
namespace i18n { enum class Text; }

namespace builtin_cheats {

// ---------------------------------------------------------------------------------------------
// Toggles. The three effects first, then the 16 screen filters in the game's postfx order.
// ---------------------------------------------------------------------------------------------
inline constexpr int kFilterCount = 16;

enum class Toggle {
    NoFallDamage,
    IncendiaryAmmo,
    ExplosiveShotgun,
    Filter00,
    Filter01,
    Filter02,
    Filter03,
    Filter04,
    Filter05,
    Filter06,
    Filter07,
    Filter08,
    Filter09,
    Filter10,
    Filter11,
    Filter12,
    Filter13,
    Filter14,
    Filter15,
    Count,
};
inline constexpr std::size_t kToggleCount = static_cast<std::size_t>(Toggle::Count);
inline constexpr std::size_t kFirstFilterToggle = static_cast<std::size_t>(Toggle::Filter00);

[[nodiscard]] constexpr Toggle filter_toggle(int postfx_index) noexcept {
    return static_cast<Toggle>(kFirstFilterToggle + static_cast<std::size_t>(postfx_index));
}

// One-shot actions, run on the script thread through game_features::queue_action. Cash, ammo,
// armour, the two weapon grants and the weather cycle call the game's own handler (script_call);
// the rest are Natives exactly as the spec lists them.
enum class Action {
    Cash,
    RaiseHeat,
    RaiseWanted,
    BodyArmor,
    Parachute,
    MaxAmmo,
    RocketLauncher,
    AllExplosiveWeapons,
    RepairVehicle,
    TimeForward,
    TimeBack,
    CycleWeather,
    ClearWeather,
    Count,
};

// ---------------------------------------------------------------------------------------------
// Constants taken from the native-call spec.
// ---------------------------------------------------------------------------------------------

// Screen filters: effect hash by postfx index (0 Golden Hour ... 15 Hellscape).
inline constexpr std::array<std::uint32_t, kFilterCount> kFilterHashes{
    0xDF663C05u, 0xA53CC7B3u, 0xB6F9EB2Du, 0x88C70EC8u, 0x1AAC3290u, 0xEBE65505u, 0xFDB1789Bu, 0xCF829C3Eu,
    0x2314C321u, 0x5546A784u, 0xC6AF96D0u, 0x1FEC494Cu, 0x115AAC29u, 0x8B90A093u, 0x88E59B3Du, 0xFB36FFDEu,
};

// Display names by postfx index. Proper names: never translated.
inline constexpr std::array<const char*, kFilterCount> kFilterNames{
    "Golden Hour", "Powdered Sugar", "Pinhole", "Neon Jungle", "Yesteryear", "Cataclysm", "Videotape",
    "Dark Mirror", "Migraine", "Dollhouse", "Bubblegum", "Fast Forward", "Fisheye", "Faded Glory",
    "Pixel Art", "Hellscape",
};

[[nodiscard]] constexpr std::uint32_t filter_hash(int postfx_index) noexcept {
    return postfx_index >= 0 && postfx_index < kFilterCount ? kFilterHashes[static_cast<std::size_t>(postfx_index)] : 0u;
}

// No Fall Damage.
inline constexpr float kNoFallPedEnableValue = -1.0f;   // 0x904A2993EA9F3327(ped, -1.0f)
inline constexpr float kNoFallPedDisableValue = 15.0f;  // 0x904A2993EA9F3327(ped, 15.0f)
inline constexpr std::int32_t kNoFallPlayerSlot = 10;   // 0x1AC032FA6C0B6635(playerIdx, 10, value)
inline constexpr float kNoFallSlotEnableValue = 0.0f;
inline constexpr float kNoFallSlotDisableValue = 1.0f;

// Weapons.
inline constexpr std::uint32_t kShortstrawWeapon = 0xDD26FA33u;    // Mason & Keen Shortstraw

// Heat (7-step enum stored as hashes) and wanted level.
inline constexpr std::uint32_t kHeatCategory = 0x11CA4541u;
inline constexpr std::array<std::uint32_t, 7> kHeatLevels{
    0u, 0xDCE6E966u, 0xB846A9F9u, 0x79899614u, 0x622EEB4Eu, 0x5D81EFFBu, 0x9326A70Cu,
};
inline constexpr int kCheatMaxStartLevel = 5;  // at or above this a press changes nothing

// ---------------------------------------------------------------------------------------------
// The game's cheat handlers (program c3607fd5). Each is f(manager, enable:bool); the value is the
// code offset (the spec's f_xxxxxx). Calling a handler directly does not apply the save penalty or
// touch the active slot (those are f_09c10e and f_09c959, which are never called).
// ---------------------------------------------------------------------------------------------
inline constexpr std::uint32_t kCheatsProgramHash = 0xC3607FD5u;
// The main story context also runs gamemodes; the handlers are called in that context.
inline constexpr std::uint32_t kGamemodesProgramHash = 0x17CA1D94u;
inline constexpr std::uint32_t kActivateCheatSystem = 0x0975A2u;  // f_0975a2(manager, true)
inline constexpr std::uint32_t kHandlerCash = 0x040FF1u;           // $250,000
inline constexpr std::uint32_t kHandlerMaxAmmo = 0x040EA8u;
inline constexpr std::uint32_t kHandlerBodyArmor = 0x0417B3u;
inline constexpr std::uint32_t kHandlerRocketLauncher = 0x0412D2u;  // Hauners H-AT
inline constexpr std::uint32_t kHandlerAllExplosives = 0x041314u;
inline constexpr std::uint32_t kHandlerCycleWeather = 0x0694BFu;
inline constexpr std::uint32_t kHandlerExplosiveShotgun = 0x041694u;

// Manager fields as raw offsets (VM field +N is at object + 8 + N).
inline constexpr std::size_t kManagerFlagsOffset = 8 + 600;           // bit 1 (value 2): cheat system active
inline constexpr std::uint32_t kManagerActiveBit = 2;
inline constexpr std::size_t kManagerSpawnRequestOffset = 8 + 24;     // pointer to the spawn request object
inline constexpr std::size_t kManagerVariantOffset = 8 + 128;         // byte: handler variant
inline constexpr std::size_t kSpawnRequestStateOffset = 8 + 104;      // int32 state; nonzero = a spawn is running
inline constexpr std::size_t kSpawnRequestModelOffset = 8 + 16;       // u64 model key
inline constexpr std::size_t kSpawnRequestVariantOffset = 8 + 24;     // u32 variant key; 0 = the plain model
inline constexpr std::size_t kSpawnRequestVehicleOffset = 8 + 28;     // Entity (16 bytes): the created vehicle
inline constexpr std::size_t kSpawnRequestEnteredOffset = 8 + 108;    // u8: the state's first pass has run

[[nodiscard]] constexpr bool cheat_system_active(std::uint32_t flags) noexcept {
    return (flags & kManagerActiveBit) != 0;
}
[[nodiscard]] constexpr bool spawn_running(std::int32_t state) noexcept { return state != 0; }

// ---------------------------------------------------------------------------------------------
// Vehicle spawns (21 cheats): display name and model key (the trainer's vehicle_catalog.inc key).
// ---------------------------------------------------------------------------------------------
struct VehicleCheat {
    const char* name;
    std::uint64_t model;     // the trainer's vehicle_catalog.inc key (documentation and tests)
    std::uint32_t handler;   // the game's handler (code offset in c3607fd5)
};
inline constexpr std::array<VehicleCheat, 21> kVehicleCheats{{
    {"Airboat 09", 0x10880FEC5B245C35ull, 0x09A2FEU},
    {"Interstate Ambulance", 0x4987C27AFC041E6Dull, 0x09A86FU},
    {"Bravado Banshee", 0x4892BE1F9E76DE37ull, 0x09A6E1U},
    {"Tuff BMX", 0x70D54E4D43616BCBull, 0x09AD15U},
    {"HVY Bulldozer", 0xDB4399E43A1C19DEull, 0x09A936U},
    {"Nagasaki Carbon RS", 0x736D06980A834213ull, 0x09AB87U},
    {"'65 Vapid Dominator", 0x5C47104599AA0B25ull, 0x09AC4EU},
    {"Progen Emerus", 0x9132B1FA6B156C7Cull, 0x09A553U},
    {"MTL Pumper", 0x9F174535F0776A5Bull, 0x09A7A8U},
    {"Inflatable Flamingo", 0x3B2B126772B99471ull, 0x09A3C5U},
    {"Brimstone Golfer", 0xB59FFDA014CF5C1Aull, 0x09A61AU},
    {"Lapwing Mallard", 0xF9C61F0E90752BEDull, 0x099FE2U},
    {"Maibatsu Boomazoom", 0x3CBD42C50F146E14ull, 0x09ADDCU},
    {"Hauners P-996 Lazer", 0x6C0088BE0B1440A1ull, 0x09A170U},
    {"Hauners Rhino Tank", 0x833F7939ECB6A4E3ull, 0x09AAC0U},
    {"Maibatsu Sanchez", 0x10D323D555AC74DBull, 0x09AF6AU},
    {"Nagasaki Sea Sparrow", 0xA71A14DE62ABC578ull, 0x09A0A9U},
    {"Speeder 700 GT", 0xEED924E131E0F119ull, 0x09A237U},
    {"Vapid Stanier G2 Taxi", 0x72373068D9E0599Eull, 0x09A9F9U},
    {"Truffade Thrax", 0x98616824B640027Aull, 0x09A48CU},
    {"Western Zombie Bobber", 0xABC6A0AF403D7B74ull, 0x09AEA3U},
}};

// ---------------------------------------------------------------------------------------------
// The cheats' spawn placement for any model (Vehicle tab). All 21 handlers are the same code: they
// fill the request with a model and a variant key and set state 1; the game's own script then does
// the rest (f_0706d5: fade out, find a place, create, seat the player, fade in). So the Bulldozer's
// handler, the only one with variant key 0, is run and the model replaced inside the same script VM
// lock, before the state machine has seen the request.
// ---------------------------------------------------------------------------------------------
inline constexpr std::uint32_t kPlacementHandler = 0x09A936u;
inline constexpr std::uint64_t kPlacementHandlerModel = 0xDB4399E43A1C19DEull;

struct SpawnRequestView {
    std::uint64_t model{};
    std::uint32_t variant{};
    std::int32_t state{};
    std::uint8_t entered{};
};
// True only for the request exactly as the handler leaves it: the model may still be replaced.
[[nodiscard]] constexpr bool placement_request_fresh(const SpawnRequestView& request) noexcept {
    return request.state == 1 && request.entered == 0 && request.variant == 0 &&
           request.model == kPlacementHandlerModel;
}

// The screen is black from state 1 to state 9, and states 6 to 8 wait for things the 21 cheat
// vehicles always reach but another model may not (loading, the player being seated, the vehicle
// being ready). Returns the state to move a stuck spawn to, or 0 to leave it alone. Seating goes
// on to 8, which hands the vehicle back to the game; the others go to 9, which fades back in.
[[nodiscard]] constexpr std::int32_t unstick_spawn_state(std::int32_t state, std::uint64_t ms_in_state) noexcept {
    if (state == 6 && ms_in_state >= 30000) return 9;
    if (state == 7 && ms_in_state >= 10000) return 8;
    if (state == 8 && ms_in_state >= 15000) return 9;
    return 0;
}

// ---------------------------------------------------------------------------------------------
// Pure logic.
// ---------------------------------------------------------------------------------------------

// Heat level hash -> index 0..6 (anything unknown is 0).
[[nodiscard]] constexpr int heat_index_from_hash(std::uint32_t hash) noexcept {
    for (std::size_t i = 1; i < kHeatLevels.size(); ++i)
        if (kHeatLevels[i] == hash) return static_cast<int>(i);
    return 0;
}

// Index -> level hash. Negative is 0; 7 and above is the top level.
[[nodiscard]] constexpr std::uint32_t heat_hash_for_index(int index) noexcept {
    if (index < 0) return kHeatLevels[0];
    if (index >= static_cast<int>(kHeatLevels.size())) return kHeatLevels.back();
    return kHeatLevels[static_cast<std::size_t>(index)];
}

enum class StepKind {
    AtCap,      // already at the cap: the game only sets a flag, nothing changes
    ClearOnly,  // the new level is below 1: clear
    Nothing,    // the new level is 6 or more: nothing to do
    Set,        // set the new level
};
struct Step {
    StepKind kind;
    int target;  // the new level for Set, otherwise the input level
};

// One "raise" press (the game's variant 1) for heat and wanted level alike: from 5 or more
// nothing is changed; otherwise the level goes up by one.
[[nodiscard]] constexpr Step raise_step(int level) noexcept {
    if (level >= kCheatMaxStartLevel) return {StepKind::AtCap, level};
    const int next = level + 1;
    if (next < 1) return {StepKind::ClearOnly, 0};
    if (next >= 6) return {StepKind::Nothing, next};
    return {StepKind::Set, next};
}

// Hour after moving by delta hours (+6 / -6): wraps in both directions.
[[nodiscard]] constexpr int shifted_hour(int hour, int delta) noexcept {
    return (((hour + delta) % 24) + 24) % 24;
}

// Screen-filter bookkeeping. Starting an effect twice adds a second entry, so the module tracks
// what is applied (bit n = postfx index n) and starts and stops each filter exactly once.
struct FilterOps {
    std::uint16_t stop;
    std::uint16_t start;
};

// restart_all (the player ped changed): stop everything applied, start everything wanted.
[[nodiscard]] constexpr FilterOps plan_filter_ops(std::uint16_t desired, std::uint16_t applied,
                                                  bool restart_all) noexcept {
    if (restart_all) return {applied, desired};
    return {static_cast<std::uint16_t>(applied & ~desired), static_cast<std::uint16_t>(desired & ~applied)};
}
[[nodiscard]] constexpr std::uint16_t apply_filter_ops(std::uint16_t applied, FilterOps ops) noexcept {
    return static_cast<std::uint16_t>((applied & ~ops.stop) | ops.start);
}

// ---------------------------------------------------------------------------------------------
// Runtime (src/builtin_cheats.cpp).
// ---------------------------------------------------------------------------------------------
[[nodiscard]] bool toggle_available(Toggle toggle) noexcept;
[[nodiscard]] bool toggle_enabled(Toggle toggle) noexcept;
// Menu thread: records the desired state; the script-thread tick applies and undoes it.
bool set_toggle(Toggle toggle, bool value);

// True when the game's own cheat handlers can be called (script_call found and not latched off,
// heap globals found). The buttons that need them are disabled otherwise.
[[nodiscard]] bool game_cheats_available() noexcept;
[[nodiscard]] bool action_available(Action action) noexcept;
bool run_action(Action action);
// Vehicle spawn cheat by index into kVehicleCheats: the game's handler spawns it.
[[nodiscard]] bool vehicle_available() noexcept;
bool spawn_vehicle(std::size_t index);

// Any model through the cheats' spawn placement. Script thread only, one at a time. start returns
// false with the reason in `status`. poll reports Finished or Lost once, then None; the vehicle is
// invalid when the game ended the spawn without creating one (it found no place).
enum class PlacedSpawn { None, Running, Finished, Lost };
bool start_placed_spawn(std::uint64_t model, i18n::Text& status);
PlacedSpawn poll_placed_spawn(native_invoker::scrGuid& vehicle);

void tick();      // Game script thread only.
void shutdown();  // Game script thread only: undoes every effect.

} // namespace builtin_cheats
