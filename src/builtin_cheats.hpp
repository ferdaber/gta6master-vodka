#pragma once

// The game's built-in (button-combo) cheats as trainer features. Toggles re-implement the cheat's
// Natives (analysis of script c3607fd5, Scarlett 1.0.2.1) so that any number can be on at once and
// the game's single active-cheat slot is never touched. One-shot buttons that the game handles in
// script (cash, ammo, armour, weapons, vehicle spawns, weather cycle) call the game's own cheat
// handler through script_call. This header holds only pure logic and constants so that
// tests/builtin_cheats.cpp can compile it without the game.

#include "script_context.hpp"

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
// The four slot cheats (re-kit/reports/slot-cheats-re-report.md, sections 4 and 7). The game has
// one active-cheat slot (manager VM +72); a check in the game's event code passes only when the
// slot holds the cheat's ID. The trainer runs the cheat's own handler through script_call and then
// writes the ID to the slot itself, which applies no save penalty. Never call f_09c10e or
// f_09c959: they apply the penalty. One holds the slot; Exploding Bottles (+76 patch) and Vehicle
// Force beside Attack Force (force pair patch) are the exceptions, further down.
// ---------------------------------------------------------------------------------------------
enum class SlotCheat : std::uint8_t { None, AttackForce, VehicleForce, ExplodingBalls, ExplodingBottles };
inline constexpr std::size_t kSlotCheatCount = 4;

struct SlotCheatInfo {
    SlotCheat cheat;
    const char* name;            // log name (the menu uses i18n texts)
    std::uint32_t id;            // the value the game's checks compare the slot with
    std::uint32_t on_handler;    // f(manager, true)
    std::uint32_t off_function;  // AF: the shared worker f_07306d(manager, 0, AF); others: the handler
    std::uint32_t off_argc;
};
inline constexpr std::uint32_t kAttackForceId = 0x32A32690u;
inline constexpr std::uint32_t kVehicleForceId = 0xE6B6334Bu;
inline constexpr std::uint32_t kExplodingBallsId = 0xE1BCA3CAu;
inline constexpr std::uint32_t kExplodingBottlesId = 0xD53A84B1u;
// Attack Force's own handler returns without cleaning up unless the slot holds VF (a game bug), so
// its off path calls the shared AF/VF worker directly with enable 0 and the AF ID.
inline constexpr std::uint32_t kForceWorker = 0x07306Du;
inline constexpr std::array<SlotCheatInfo, kSlotCheatCount> kSlotCheats{{
    {SlotCheat::AttackForce, "Attack Force", kAttackForceId, 0x077271u, kForceWorker, 3},
    {SlotCheat::VehicleForce, "Vehicle Force", kVehicleForceId, 0x0772EDu, 0x0772EDu, 2},
    {SlotCheat::ExplodingBalls, "Exploding Balls", kExplodingBallsId, 0x0418A5u, 0x0418A5u, 2},
    {SlotCheat::ExplodingBottles, "Exploding Bottles", kExplodingBottlesId, 0x041C70u, 0x041C70u, 2},
}};

[[nodiscard]] constexpr const SlotCheatInfo* slot_cheat_info(SlotCheat cheat) noexcept {
    for (const auto& info : kSlotCheats)
        if (info.cheat == cheat) return &info;
    return nullptr;
}
[[nodiscard]] constexpr std::uint32_t slot_cheat_id(SlotCheat cheat) noexcept {
    const auto* info = slot_cheat_info(cheat);
    return info ? info->id : 0u;
}
[[nodiscard]] constexpr const char* slot_cheat_name(SlotCheat cheat) noexcept {
    const auto* info = slot_cheat_info(cheat);
    return info ? info->name : "none";
}
[[nodiscard]] constexpr SlotCheat slot_cheat_from_id(std::uint32_t id) noexcept {
    for (const auto& info : kSlotCheats)
        if (id != 0 && info.id == id) return info.cheat;
    return SlotCheat::None;
}

// One script function call: code offset in c3607fd5, argument count and arguments.
struct SlotCall {
    std::uint32_t offset{};
    std::uint32_t argc{};
    std::uint64_t args[3]{};
};
[[nodiscard]] constexpr SlotCall slot_on_call(SlotCheat cheat, std::uintptr_t manager) noexcept {
    const auto* info = slot_cheat_info(cheat);
    if (!info) return {};
    return {info->on_handler, 2, {manager, 1, 0}};
}
[[nodiscard]] constexpr SlotCall slot_off_call(SlotCheat cheat, std::uintptr_t manager) noexcept {
    const auto* info = slot_cheat_info(cheat);
    if (!info) return {};
    if (info->off_argc == 3) return {info->off_function, 3, {manager, 0, info->id}};
    return {info->off_function, 2, {manager, 0, 0}};
}

// Manager fields (object offsets; VM +N is at object + 8 + N) and flag bits.
inline constexpr std::size_t kManagerSlotOffset = 8 + 72;      // u32: the active slot cheat ID (0 = none)
inline constexpr std::uint32_t kManagerPenaltyBit = 0x08;      // save penalty applied (also set by Keep saving)
inline constexpr std::uint32_t kManagerSuspendedBit = 0x20;    // cheats suspended by the game (mission)

// Statics of c3607fd5 in the main story context (report section 3.4).
inline constexpr std::uintptr_t kContextStaticsOffset = 0x2C0;  // context: pointer to the statics block
inline constexpr std::uintptr_t kImportStaticsBaseOffset = 0x0C;  // import record: u32 offset of its statics
inline constexpr std::uint32_t kCheatsStaticsSize = 0x498;      // c3607fd5's own static size (file data)
inline constexpr std::uint32_t kStaticSuspended = 0x220;        // u8: 1 between suspend and resume
inline constexpr std::uint32_t kStaticSavedId = 0x224;          // i32: slot ID saved at suspend
inline constexpr std::uint32_t kStaticBallsSpawned = 0x438;     // object pointer: set of spawned balls
inline constexpr std::uint32_t kStaticBallsArmed = 0x440;       // object pointer: set of armed balls
inline constexpr std::size_t kSetCountOffset = 8;               // i32 element count (VM +0)
inline constexpr std::int32_t kBallsSpawnCount = 4;

struct CheatStatics {
    bool ok{};
    const char* failure{};          // literal; set when !ok
    std::uintptr_t root{};          // root program of the context
    std::uint32_t root_hash{};
    std::uintptr_t statics{};       // the context's statics block
    std::uintptr_t program{};       // the c3607fd5 program the record names
    std::uint32_t record_index{};
    std::uintptr_t record{};
    std::uint32_t base{};           // u32 at record + 0x0C
    bool size_checked{};            // the next record proved the static size (0x498)
    [[nodiscard]] constexpr std::uintptr_t address(std::uint32_t offset) const noexcept {
        return statics + base + offset;
    }
};

// Finds c3607fd5's statics in `context` with guarded reads only (no allocation):
//   root = [context+0x270], statics = [context+0x2C0], record = the import record of root whose
//   program has hash 0xC3607FD5 (record 0 when root itself is c3607fd5), address = statics +
//   u32[record+0x0C] + offset.
// Refuses unless every pointer reads, exactly one record matches, the record's program equals
// `expected_program` (the manager's own program; 0 skips that check), the next record (if any)
// proves the static size 0x498, and the saved-ID and suspended statics are readable.
[[nodiscard]] inline CheatStatics resolve_cheat_statics(const script_context::MemoryReader& reader,
                                                        std::uintptr_t context,
                                                        std::uintptr_t expected_program) noexcept {
    using script_context::read_value;
    CheatStatics out;
    auto fail = [&](const char* why) {
        out.ok = false;
        out.failure = why;
        return out;
    };
    if (context < 0x10000) return fail("no script context");
    if (!read_value(reader, context + script_context::kRootProgramOffset, out.root) || out.root < 0x10000 ||
        (out.root & 7u) != 0)
        return fail("the context's root program could not be read");
    if (!read_value(reader, out.root + script_context::kProgramHashOffset, out.root_hash))
        return fail("the root program's hash could not be read");
    if (!read_value(reader, context + kContextStaticsOffset, out.statics) || out.statics < 0x10000 ||
        (out.statics & 7u) != 0)
        return fail("the context's statics pointer could not be read");
    std::uint32_t count = 0;
    std::uintptr_t table = 0;
    if (!read_value(reader, out.root + script_context::kImportCountOffset, count) || count == 0 ||
        count > 64)
        return fail("the root program's import count could not be read or is implausible");
    if (!read_value(reader, out.root + script_context::kImportTableOffset, table) || table < 0x10000)
        return fail("the root program's import table could not be read");
    bool found = false;
    if (out.root_hash == kCheatsProgramHash) {
        out.record_index = 0;
        out.program = out.root;
        found = true;
    } else {
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uintptr_t entry = table + i * script_context::kImportEntrySize;
            std::uintptr_t program = 0;
            std::uint32_t hash = 0;
            if (!read_value(reader, entry + script_context::kImportProgramOffset, program) || program < 0x10000)
                continue;  // record 0 (the root itself) has no program
            if (!read_value(reader, program + script_context::kProgramHashOffset, hash) || hash != kCheatsProgramHash)
                continue;
            if (found) return fail("more than one import record names c3607fd5");
            found = true;
            out.record_index = i;
            out.program = program;
        }
    }
    if (!found) return fail("no import record of the root program names c3607fd5");
    out.record = table + out.record_index * script_context::kImportEntrySize;
    if (expected_program && out.program != expected_program)
        return fail("the import record's program is not the cheat manager's program");
    if (!read_value(reader, out.record + kImportStaticsBaseOffset, out.base))
        return fail("the import record's statics offset could not be read");
    if (out.record_index + 1 < count) {
        std::uint32_t next = 0;
        if (!read_value(reader, out.record + script_context::kImportEntrySize + kImportStaticsBaseOffset, next))
            return fail("the next import record's statics offset could not be read");
        if (next < out.base || next - out.base != kCheatsStaticsSize)
            return fail("the statics size from the import records is not c3607fd5's (0x498)");
        out.size_checked = true;
    }
    std::uint8_t suspended = 0;
    std::uint32_t saved = 0;
    if (!read_value(reader, out.address(kStaticSuspended), suspended) ||
        !read_value(reader, out.address(kStaticSavedId), saved))
        return fail("the suspend statics (0x220, 0x224) could not be read");
    out.ok = true;
    return out;
}

// May a slot cheat be switched on? Checked before the rounds (with `allow_inactive`, because the
// activation round may still switch the cheat system on) and again inside the VM lock.
enum class SlotRefusal : std::uint8_t {
    None,
    NoManager,      // the cheat manager is not found or not valid
    NoSaveGuard,    // static 0x224 could not be resolved: the suspend protection would be missing
    GuardMismatch,  // the suspend statics are not consistent with the manager's flags
    Inactive,       // the cheat system is not active
    Suspended,      // the game has suspended cheats (a mission)
    SlotInUse,      // the slot holds a cheat that the user or the game switched on
};
struct OnCheck {
    bool manager_valid{};
    std::uint32_t flags{};
    std::uint32_t slot{};
    bool statics_ok{};
    std::uint8_t static_suspended{};
    std::uint32_t static_saved_id{};
    bool allow_inactive{};
};
[[nodiscard]] constexpr SlotRefusal may_switch_on(const OnCheck& c) noexcept {
    if (!c.manager_valid) return SlotRefusal::NoManager;
    if (!c.statics_ok) return SlotRefusal::NoSaveGuard;
    if (!cheat_system_active(c.flags) && !c.allow_inactive) return SlotRefusal::Inactive;
    if ((c.flags & kManagerSuspendedBit) != 0 || c.static_suspended != 0) return SlotRefusal::Suspended;
    // Outside a suspension both statics are 0 (suspend sets 0x220 first, resume clears it last).
    if (c.static_saved_id != 0) return SlotRefusal::GuardMismatch;
    if (c.slot != 0) return SlotRefusal::SlotInUse;
    return SlotRefusal::None;
}
[[nodiscard]] constexpr const char* describe(SlotRefusal refusal) noexcept {
    switch (refusal) {
    case SlotRefusal::None: return "none";
    case SlotRefusal::NoManager: return "the cheat manager is not available";
    case SlotRefusal::NoSaveGuard: return "static 0x224 of c3607fd5 could not be resolved, so the protection against the save penalty would be missing";
    case SlotRefusal::GuardMismatch: return "the suspend statics are not consistent (0x224 is set outside a suspension)";
    case SlotRefusal::Inactive: return "the cheat system is not active";
    case SlotRefusal::Suspended: return "the game has paused cheats (mission)";
    case SlotRefusal::SlotInUse: return "a cheat from the game is active";
    }
    return "?";
}

// Should the copy of our ID that the game saved at suspend (static 0x224) be zeroed? Only while
// the suspended static is 1, which also proves the statics address: suspend writes 0x220 = 1 before
// 0x224 and resume clears 0x224 before 0x220.
[[nodiscard]] constexpr bool should_zero_saved_id(std::uint32_t guard_id, bool statics_ok, std::uint8_t static_suspended,
                                                  std::uint32_t static_saved_id) noexcept {
    return guard_id != 0 && statics_ok && static_suspended == 1 && static_saved_id == guard_id;
}

// What one script tick finds while the trainer owns a slot cheat (spec 7.3).
enum class TickState : std::uint8_t {
    Idle,           // nothing is owned
    ManagerLost,    // the manager could not be validated: keep the guard, look for it again
    Inactive,       // the cheat system was switched off: forget the cheat
    Suspended,      // the game suspended cheats; our ID was cleared from the slot by the game
    Resume,         // the suspension ended and the slot is free: switch our cheat back on
    WaitPlayer,     // as Resume, but the player ped does not exist yet
    ResumedByGame,  // the suspension ended and the game put our ID back itself (flag 0x08 was set)
    Owned,          // the slot holds our ID: nothing to do
    Taken,          // the slot was cleared or holds another ID: forget the cheat, never touch the slot
};
struct TickInput {
    SlotCheat owned{SlotCheat::None};
    bool suspended{};          // our record that the game suspended our cheat
    bool af_cleanup_done{};    // AF's cleanup already ran after the game switched it off
    bool manager_valid{};
    bool manager_moved{};      // the validated manager is at another address than when we switched on
    std::uint32_t flags{};
    std::uint32_t slot{};
    bool prev_flags_known{};
    std::uint32_t prev_flags{};
    bool keep_saving{};        // "Keep saving" now or at the previous tick: it sets flag 0x08 itself
    bool player_ready{};
};
struct TickDecision {
    TickState state{TickState::Idle};
    bool forget{};             // owned -> None
    bool clear_desired{};      // desired -> None (only if it is still the owned cheat)
    bool af_cleanup{};         // run f_07306d(manager, 0, AF), with slot not AF and not VF
    bool af_cleanup_needs_zero_slot{};  // the cleanup's condition is slot == 0 (during a suspension)
    bool warn_penalty{};       // flag 0x08 newly set while Keep saving is off: the game applied the penalty
};
[[nodiscard]] constexpr TickDecision decide_tick(const TickInput& in) noexcept {
    TickDecision d;
    const std::uint32_t id = slot_cheat_id(in.owned);
    if (in.owned == SlotCheat::None || id == 0) return d;
    if (!in.manager_valid) {
        d.state = TickState::ManagerLost;
        return d;
    }
    if (!cheat_system_active(in.flags)) {
        d.state = TickState::Inactive;
        d.forget = true;
        d.clear_desired = true;
        return d;
    }
    const bool af = in.owned == SlotCheat::AttackForce;
    if ((in.flags & kManagerSuspendedBit) != 0) {
        if (in.slot == 0 || in.slot == id) {
            d.state = TickState::Suspended;
            // The game's off call ran AF's broken handler: clean up once, while the slot is empty.
            d.af_cleanup = af && in.slot == 0 && !in.af_cleanup_done && !in.manager_moved;
            d.af_cleanup_needs_zero_slot = d.af_cleanup;
            return d;
        }
        d.state = TickState::Taken;
        d.forget = true;
        d.clear_desired = true;
        d.af_cleanup = af && in.slot != kVehicleForceId && !in.af_cleanup_done && !in.manager_moved;
        return d;
    }
    if (in.slot == id) {
        d.state = in.suspended ? TickState::ResumedByGame : TickState::Owned;
        d.warn_penalty = in.prev_flags_known && (in.flags & kManagerPenaltyBit) != 0 &&
            (in.prev_flags & kManagerPenaltyBit) == 0 && !in.keep_saving;
        return d;
    }
    if (in.suspended && in.slot == 0) {
        d.state = in.player_ready ? TickState::Resume : TickState::WaitPlayer;
        return d;
    }
    // The slot was cleared (the same cheat by button combination, or the game forbade it) or holds
    // another cheat (switched on in the game). AF leaves its residue unless VF now uses the fields.
    d.state = TickState::Taken;
    d.forget = true;
    d.clear_desired = true;
    d.af_cleanup = af && in.slot != kVehicleForceId && in.slot != kAttackForceId &&
        !in.af_cleanup_done && !in.manager_moved;
    return d;
}

// When Exploding Balls may be switched off (spec 7.4). Its handler dereferences the spawned set,
// the spawn continuations add to it, and the armed-ball tick uses the armed set: switching off at a
// bad moment leaves script code using a null set.
enum class BallsOff : std::uint8_t {
    Now,
    WaitNoSet,     // the spawned set is null
    WaitSpawning,  // fewer than 4 balls and less than 10 s since switching on
    WaitArmed,     // a thrown ball is armed, or the armed set has been empty for less than 1 s
    Timeout,       // waited 15 s: write slot = 0 without the handler and leave both sets
};
struct BallsInput {
    bool spawned_present{};
    std::int32_t spawned_count{};
    bool armed_present{};
    std::int32_t armed_count{};
    std::uint64_t ms_since_on{};
    std::uint64_t ms_armed_empty{};  // how long the armed set has been empty without a break (0 if not)
    std::uint64_t ms_waiting{};      // how long the off has been waiting
};
inline constexpr std::uint64_t kBallsSpawnWaitMs = 10000;
inline constexpr std::uint64_t kBallsArmedEmptyMs = 1000;
inline constexpr std::uint64_t kBallsTimeoutMs = 15000;

// Tracks since when the armed-balls set has been present and empty (0 = not empty now). Called on
// every tick while Exploding Balls is ours and not suspended, and again right before each off
// decision, so the 1 s rule of balls_off_decision is already met when an off or the trainer close
// comes. `read` false (the sets could not be read), a missing set or any armed ball resets it.
constexpr std::uint64_t track_armed_empty_since(std::uint64_t since, bool read, bool armed_present,
                                                std::int32_t armed_count, std::uint64_t now) noexcept {
    if (!read || !armed_present || armed_count != 0) return 0;
    if (since) return since;
    return now ? now : 1;  // 0 means "not empty"
}
[[nodiscard]] constexpr BallsOff balls_off_decision(const BallsInput& in) noexcept {
    const bool spawned_ok = in.spawned_present &&
        (in.spawned_count == kBallsSpawnCount || in.ms_since_on >= kBallsSpawnWaitMs);
    const bool armed_ok = !in.armed_present || (in.armed_count == 0 && in.ms_armed_empty >= kBallsArmedEmptyMs);
    if (spawned_ok && armed_ok) return BallsOff::Now;
    if (in.ms_waiting >= kBallsTimeoutMs) return BallsOff::Timeout;
    if (!in.spawned_present) return BallsOff::WaitNoSet;
    if (!spawned_ok) return BallsOff::WaitSpawning;
    return BallsOff::WaitArmed;
}

// Favorites autostart: of several slot-cheat favorites only the first (in favorites order) is
// started, so autostart never switches between them. `is_slot[i]` says whether favorite i is a slot
// cheat; `keep[i]` receives whether it is started. Other favorites are always kept.
constexpr void autostart_slot_filter(const bool* is_slot, bool* keep, std::size_t count) noexcept {
    bool seen = false;
    for (std::size_t i = 0; i < count; ++i) {
        keep[i] = !is_slot[i] || !seen;
        seen = seen || is_slot[i];
    }
}

// ---------------------------------------------------------------------------------------------
// Exploding Bottles beside one of the other three (report section 5 and "Bottles beside another
// cheat"). The Bottles effect has exactly one gate: in f_0675fb, at code offset 0x6762F,
// `ldthis.i32 +72` (bytes 89 82 ED) reads the slot and compares it with the Bottles ID. Changing the
// operand byte to 0x79 makes it read VM +76 (object +0x54), an alignment gap of the manager that no
// script code uses. The trainer then writes the Bottles ID to +76 and leaves the slot to the others.
// Its handler f_041c70 is empty, so nothing else is needed. The byte is put back as soon as Bottles
// is off, so the game's own Bottles combination works whenever the trainer's Bottles is not on.
// ---------------------------------------------------------------------------------------------
inline constexpr std::size_t kManagerBottlesFieldOffset = 8 + 76;  // u32: the ID our Bottles check reads
inline constexpr std::uintptr_t kProgramCodeOffset = 0xE8;        // program: u64 loaded code base
inline constexpr std::uintptr_t kProgramCodeSizeOffset = 0xF8;    // program: u32 code size
inline constexpr std::uint32_t kBottlesCheckOffset = 0x6762Fu;    // `ldthis.i32 +72` in f_0675fb
inline constexpr std::uint32_t kBottlesPatchOffset = kBottlesCheckOffset + 2;  // its operand byte
inline constexpr std::uint8_t kBottlesOpcode0 = 0x89;
inline constexpr std::uint8_t kBottlesOpcode1 = 0x82;
inline constexpr std::uint8_t kBottlesByteOriginal = 0xED;        // operand +72 (the slot)
inline constexpr std::uint8_t kBottlesBytePatched = 0x79;         // operand +76
// The code around the check (offsets 0x67612..0x67636 of c3607fd5, from the game files): ldarg.0,
// push Bottles ID, call f_042c5a, brfalse, push 0, br, push Bottles ID, ldthis.i32 +72, ceq, brfalse.
// The patch byte may be either value; every other byte must match before anything is written.
inline constexpr std::uint32_t kBottlesWindowOffset = 0x67612u;
inline constexpr std::array<std::uint8_t, 37> kBottlesWindow{
    0x7A, 0x08, 0xF6, 0xC2, 0x50, 0x80, 0x45, 0xBF, 0xB1, 0xB3, 0x85, 0x16, 0xFB, 0x22, 0xC1, 0x20, 0xA6, 0xDB, 0xDD,
    0x0B, 0x69, 0x19, 0x39, 0xF6, 0xC2, 0x50, 0x80, 0x45, 0xBF, 0x89, 0x82, 0xED, 0xE5, 0xD3, 0x20, 0xA6, 0x26,
};
inline constexpr std::size_t kBottlesWindowPatchIndex = kBottlesPatchOffset - kBottlesWindowOffset;
static_assert(kBottlesWindowPatchIndex == 31);
static_assert(kBottlesWindow[kBottlesWindowPatchIndex - 2] == kBottlesOpcode0 &&
              kBottlesWindow[kBottlesWindowPatchIndex - 1] == kBottlesOpcode1 &&
              kBottlesWindow[kBottlesWindowPatchIndex] == kBottlesByteOriginal);

// The VM decodes an operand byte b as ((b ^ 0x85) * 0x6D) & 0xFF (first operand byte, REFERENCE
// section 1). Kept here so the tests can prove that ED is +72 and 79 is +76.
[[nodiscard]] constexpr std::uint8_t decode_first_operand(std::uint8_t raw) noexcept {
    return static_cast<std::uint8_t>(((raw ^ 0x85u) * 0x6Du) & 0xFFu);
}

enum class PatchSite : std::uint8_t {
    Original,  // 89 82 ED: reads the slot
    Patched,   // 89 82 79: reads +76
    Foreign,   // anything else: never written
};
// The three bytes of the instruction at kBottlesCheckOffset.
[[nodiscard]] constexpr PatchSite classify_patch_site(std::uint8_t b0, std::uint8_t b1, std::uint8_t b2) noexcept {
    if (b0 != kBottlesOpcode0 || b1 != kBottlesOpcode1) return PatchSite::Foreign;
    if (b2 == kBottlesByteOriginal) return PatchSite::Original;
    if (b2 == kBottlesBytePatched) return PatchSite::Patched;
    return PatchSite::Foreign;
}
// The window read from the loaded code: every byte equals the game file's, except the patch byte,
// which must be ED or 79.
[[nodiscard]] constexpr bool bottles_window_matches(const std::uint8_t* window, std::size_t size) noexcept {
    if (!window || size != kBottlesWindow.size()) return false;
    for (std::size_t i = 0; i < size; ++i) {
        if (i == kBottlesWindowPatchIndex) {
            if (window[i] != kBottlesByteOriginal && window[i] != kBottlesBytePatched) return false;
        } else if (window[i] != kBottlesWindow[i]) {
            return false;
        }
    }
    return true;
}

enum class PatchStep : std::uint8_t { Keep, Apply, Restore, Refuse };
[[nodiscard]] constexpr PatchStep patch_step(PatchSite site, bool want_patched) noexcept {
    if (site == PatchSite::Foreign) return PatchStep::Refuse;
    if (want_patched) return site == PatchSite::Original ? PatchStep::Apply : PatchStep::Keep;
    return site == PatchSite::Patched ? PatchStep::Restore : PatchStep::Keep;
}

// +76 may only be used while it holds 0 or our ID; anything else means some code we do not know
// uses it, and the trainer never touches it.
[[nodiscard]] constexpr bool bottles_field_usable(std::uint32_t value) noexcept {
    return value == 0 || value == kExplodingBottlesId;
}
// What +76 should hold: the ID only while Bottles is wanted, the cheat system is active, the game
// has not suspended cheats and the check reads +76. Everything else is 0, which makes the check fail.
[[nodiscard]] constexpr std::uint32_t bottles_field_target(bool wanted, bool active, bool suspended,
                                                           bool patched) noexcept {
    return wanted && active && !suspended && patched ? kExplodingBottlesId : 0u;
}
// Suspended as the game means it: flag 0x20, or static 0x220 when the statics resolve.
[[nodiscard]] constexpr bool cheats_suspended(std::uint32_t flags, bool statics_ok, std::uint8_t static_suspended) noexcept {
    return (flags & kManagerSuspendedBit) != 0 || (statics_ok && static_suspended != 0);
}

// Page protection for the one code byte (Windows PAGE_* and MEM_COMMIT values, so the header does
// not need <Windows.h>). Writable pages are written directly; read-only ones are made writable for
// the write and restored right after; anything else is refused.
inline constexpr std::uint32_t kMemCommit = 0x1000;
inline constexpr std::uint32_t kPageNoAccess = 0x01, kPageReadOnly = 0x02, kPageReadWrite = 0x04,
    kPageWriteCopy = 0x08, kPageExecute = 0x10, kPageExecuteRead = 0x20, kPageExecuteReadWrite = 0x40,
    kPageExecuteWriteCopy = 0x80, kPageGuard = 0x100;
enum class ProtectPlan : std::uint8_t { Direct, Change, Refuse };
struct ProtectDecision {
    ProtectPlan plan{ProtectPlan::Refuse};
    std::uint32_t temporary{};  // Change: the protection to set for the write
};
[[nodiscard]] constexpr ProtectDecision code_protect_plan(std::uint32_t state, std::uint32_t protect) noexcept {
    if (state != kMemCommit || (protect & kPageGuard) != 0) return {};
    switch (protect & 0xFFu) {
    case kPageReadWrite:
    case kPageWriteCopy:
    case kPageExecuteReadWrite:
    case kPageExecuteWriteCopy:
        return {ProtectPlan::Direct, 0};
    case kPageReadOnly: return {ProtectPlan::Change, kPageReadWrite};
    case kPageExecuteRead: return {ProtectPlan::Change, kPageExecuteReadWrite};
    default: return {};
    }
}

enum class StackRefusal : std::uint8_t {
    None,
    NoManager,       // transient: the manager is not valid
    Inactive,        // transient: the cheat system is not active (the caller activates it first)
    Suspended,       // transient: switching on is refused while the game has cheats suspended
    CodeUnreadable,  // permanent: the program's code could not be read
    ProgramMismatch, // permanent: the program is not c3607fd5
    CodeMismatch,    // permanent: the code around the check is not the game file's
    SiteForeign,     // permanent: the instruction is neither 89 82 ED nor 89 82 79
    FieldForeign,    // permanent: +76 holds something other than 0 or our ID
    CodeWritesOff,   // permanent: a protection restore failed earlier, no more code writes this session
};
// Permanent refusals switch Bottles back to the single slot (today's behaviour) for the session.
[[nodiscard]] constexpr bool stack_refusal_permanent(StackRefusal refusal) noexcept {
    return refusal == StackRefusal::CodeUnreadable || refusal == StackRefusal::ProgramMismatch ||
        refusal == StackRefusal::CodeMismatch || refusal == StackRefusal::SiteForeign ||
        refusal == StackRefusal::FieldForeign || refusal == StackRefusal::CodeWritesOff;
}
[[nodiscard]] constexpr const char* describe(StackRefusal refusal) noexcept {
    switch (refusal) {
    case StackRefusal::None: return "none";
    case StackRefusal::NoManager: return "the cheat manager is not available";
    case StackRefusal::Inactive: return "the cheat system is not active";
    case StackRefusal::Suspended: return "the game has paused cheats (mission)";
    case StackRefusal::CodeUnreadable: return "the cheats program's code could not be read";
    case StackRefusal::ProgramMismatch: return "the program is not c3607fd5";
    case StackRefusal::CodeMismatch: return "the code around the Bottles check is not the expected code";
    case StackRefusal::SiteForeign: return "the Bottles check instruction is neither 89 82 ED nor 89 82 79";
    case StackRefusal::FieldForeign: return "manager VM +76 holds a value that is neither 0 nor the Bottles ID";
    case StackRefusal::CodeWritesOff: return "code writes are off for this session (a page protection could not be restored)";
    }
    return "?";
}

// Everything one look at the game found, read with guarded reads (inside the VM lock for a round).
struct StackInput {
    bool wanted{};             // false to switch off (and at the trainer's close)
    bool first_on{};           // switching on now (not yet ours): suspension refuses
    bool manager_valid{};
    std::uint32_t flags{};
    std::uint32_t field{};     // manager VM +76
    bool code_read{};          // program hash, code base, size and window were all read
    std::uint32_t program_hash{};
    std::uint32_t code_size{};
    std::array<std::uint8_t, kBottlesWindow.size()> window{};
    bool statics_ok{};
    std::uint8_t static_suspended{};
    bool code_writes_allowed{true};  // false after a failed protection restore
};
struct StackPlan {
    StackRefusal refusal{StackRefusal::None};
    bool code_ok{};                    // the code around the check is exactly the expected code
    PatchSite site{PatchSite::Foreign};
    PatchStep patch{PatchStep::Keep};  // Apply or Restore: write the byte; Keep: leave it
    bool suspended{};
    bool write_field{};
    std::uint32_t field_value{};
    [[nodiscard]] constexpr bool writes() const noexcept {
        return write_field || patch == PatchStep::Apply || patch == PatchStep::Restore;
    }
};
// The decision of one round. Switching on refuses unless every check passes; switching off still
// does what is safe when a check fails: +76 goes to 0 when it holds our ID, and the byte is put back
// only when the code around it is exactly the expected code.
[[nodiscard]] constexpr StackPlan plan_stack_round(const StackInput& in) noexcept {
    StackPlan p;
    p.suspended = in.manager_valid && cheats_suspended(in.flags, in.statics_ok, in.static_suspended);
    const bool code_ok = in.code_read && in.program_hash == kCheatsProgramHash &&
        in.code_size >= kBottlesWindowOffset + kBottlesWindow.size() &&
        bottles_window_matches(in.window.data(), in.window.size());
    p.code_ok = code_ok;
    if (code_ok) {
        const auto i = kBottlesWindowPatchIndex;
        p.site = classify_patch_site(in.window[i - 2], in.window[i - 1], in.window[i]);
    }
    StackRefusal code_refusal = StackRefusal::None;
    if (!in.code_read) code_refusal = StackRefusal::CodeUnreadable;
    else if (in.program_hash != kCheatsProgramHash) code_refusal = StackRefusal::ProgramMismatch;
    else if (!code_ok) code_refusal = StackRefusal::CodeMismatch;
    else if (p.site == PatchSite::Foreign) code_refusal = StackRefusal::SiteForeign;
    const bool field_ok = in.manager_valid && bottles_field_usable(in.field);

    if (!in.wanted) {
        // Off: put the byte back first, then clear +76 (inside one locked round both happen).
        p.patch = code_refusal == StackRefusal::None ? patch_step(p.site, false) : PatchStep::Keep;
        if (p.patch == PatchStep::Restore && !in.code_writes_allowed) p.patch = PatchStep::Keep;
        if (in.manager_valid && !bottles_field_usable(in.field)) p.refusal = StackRefusal::FieldForeign;
        else p.refusal = code_refusal;
        p.write_field = field_ok && in.field != 0;
        p.field_value = 0;
        return p;
    }
    if (!in.manager_valid) { p.refusal = StackRefusal::NoManager; return p; }
    if (!field_ok) { p.refusal = StackRefusal::FieldForeign; return p; }
    if (code_refusal != StackRefusal::None) { p.refusal = code_refusal; return p; }
    if (!cheat_system_active(in.flags)) { p.refusal = StackRefusal::Inactive; return p; }
    if (in.first_on && p.suspended) { p.refusal = StackRefusal::Suspended; return p; }
    p.patch = patch_step(p.site, true);
    if (p.patch == PatchStep::Apply && !in.code_writes_allowed) {
        p.patch = PatchStep::Keep;
        p.refusal = StackRefusal::CodeWritesOff;
        return p;
    }
    const auto target = bottles_field_target(true, true, p.suspended, true);
    p.write_field = in.field != target;
    p.field_value = target;
    return p;
}

// What the reads after a round (or a plain look) show about the effect. The byte only counts when
// the code around it is exactly the expected code; +76 only when the manager was validated.
struct BottlesEvidence {
    bool code_ok{};
    bool byte_read{};
    std::uint8_t byte{};
    bool field_read{};
    std::uint32_t field{};
};
// The effect is certainly on: the check reads +76 and +76 holds our ID.
[[nodiscard]] constexpr bool bottles_effect_live(const BottlesEvidence& e) noexcept {
    return e.code_ok && e.byte_read && e.byte == kBottlesBytePatched && e.field_read && e.field == kExplodingBottlesId;
}
// Switching off is confirmed only by a read: the byte reads ED again (the check reads the slot), or
// +76 reads something other than our ID (the check fails). Nothing read is not done: retry later.
[[nodiscard]] constexpr bool bottles_off_confirmed(const BottlesEvidence& e) noexcept {
    return (e.code_ok && e.byte_read && e.byte == kBottlesByteOriginal) ||
        (e.field_read && e.field != kExplodingBottlesId);
}
// A round counts as clean only when a page protection it changed was restored.
[[nodiscard]] constexpr bool bottles_off_done(const BottlesEvidence& after, bool protection_changed,
                                              bool protection_restored) noexcept {
    return bottles_off_confirmed(after) && (!protection_changed || protection_restored);
}
// Can a cleanup round run at all? It needs script_call (the VM lock), and either code writes (to put
// the byte back) or the manager (to clear +76).
[[nodiscard]] constexpr bool bottles_cleanup_possible(bool script_call_usable, bool code_writes_allowed,
                                                      bool manager_valid) noexcept {
    return script_call_usable && (code_writes_allowed || manager_valid);
}
// The box stays ticked, with a status line, while Bottles is known to be on and cannot be switched
// off (the game's own combination cannot switch it off either: it only clears the slot).
[[nodiscard]] constexpr bool bottles_shown_stuck(const BottlesEvidence& now, bool cleanup_possible) noexcept {
    return bottles_effect_live(now) && !cleanup_possible;
}

// What to do with a refusal. Reads taken outside the VM lock are only a reason to look again inside
// a locked round; a permanent refusal found there switches Bottles to the slot when none of the
// other three is wanted or on, otherwise it unticks Bottles with a message.
enum class FallbackAction : std::uint8_t { None, RecheckLocked, ToSlot, Untick };
// Unreadable code is permanent only when it lasts: a script reload can make it unreadable for a moment.
inline constexpr std::uint64_t kCodeUnreadablePermanentMs = 30000;
[[nodiscard]] constexpr bool code_unreadable_long(std::uint64_t since, std::uint64_t now) noexcept {
    return since != 0 && now >= since && now - since >= kCodeUnreadablePermanentMs;
}
// Tracks since when the code has been unreadable (0 = it was read). `now` 0 counts as 1.
[[nodiscard]] constexpr std::uint64_t track_code_unreadable(std::uint64_t since, bool code_read, std::uint64_t now) noexcept {
    if (code_read) return 0;
    return since ? since : (now ? now : 1);
}
[[nodiscard]] constexpr FallbackAction bottles_fallback_action(StackRefusal refusal, bool inside_lock,
                                                               bool other_slot_cheat_on, bool unreadable_long = true) noexcept {
    if (!stack_refusal_permanent(refusal)) return FallbackAction::None;
    if (refusal == StackRefusal::CodeUnreadable && !unreadable_long) return FallbackAction::None;  // retried
    if (!inside_lock) return FallbackAction::RecheckLocked;
    return other_slot_cheat_on ? FallbackAction::Untick : FallbackAction::ToSlot;
}

// ---------------------------------------------------------------------------------------------
// Attack Force and Vehicle Force together (report section 9). Both cheats use the same worker
// f_07306d(manager, enable, id); its shared part (config flag 1033, the collision flag, the no-op
// tick, dictionary +160, queue +168, object +484) does not depend on the ID. Vehicle Force's own
// part is only +180 (the player's vehicle) and two Natives, which its "entered a vehicle" event
// f_068025 also does. So "both" is Attack Force switched on the normal way (slot = AF) plus the
// three Vehicle Force checks made to pass while the slot holds AF: in f_0679fb (collision, throws
// the other entity), f_068025 (entered a vehicle) and f_068308 (left a vehicle), the constant of
// `push.i32 VF; ldthis.i32 +72; ceq` is changed from the VF ID to the AF ID (4 operand bytes each).
// Vehicle Force's code reads only +180 and the event; Attack Force's reads +160, +168 and +196.
// The patch is removed as soon as the pair ends (or the game suspends cheats), and +180 is zeroed
// then, as Vehicle Force's own off does. Vehicle Force's part starts at the next vehicle entry.
// ---------------------------------------------------------------------------------------------
inline constexpr std::size_t kManagerVehicleOffset = 8 + 180;  // Entity (16 bytes): Vehicle Force's vehicle
inline constexpr std::size_t kManagerVehicleSize = 16;
inline constexpr std::size_t kForceSiteCount = 3;
inline constexpr std::size_t kForcePatchSize = 4;
inline constexpr std::size_t kForceWindowMax = 40;
// The operand of push.i32 as stored (operand byte i is decoded with key byte i, REFERENCE section 1).
inline constexpr std::array<std::uint8_t, kForcePatchSize> kForceOperandVf{0x12, 0x8B, 0x69, 0x08};  // 0xE6B6334B
inline constexpr std::array<std::uint8_t, kForcePatchSize> kForceOperandAf{0x55, 0x6A, 0xE8, 0x0C};  // 0x32A32690

// One check: the code from `ldarg.0` before `push.i32 VF; call f_042c5a` to the `brfalse` after
// `push.i32 VF; ldthis.i32 +72; ceq` (game files). Only the second push's operand is patched; the
// first (the argument of f_042c5a, which only says whether an ID is a one-shot cheat) stays VF.
struct ForceSite {
    const char* function;
    std::uint32_t window_offset;
    std::uint32_t push_offset;  // the `push.i32 VF` that is compared with the slot
    std::size_t size;
    std::array<std::uint8_t, kForceWindowMax> window;
    [[nodiscard]] constexpr std::uint32_t patch_offset() const noexcept { return push_offset + 2; }
    [[nodiscard]] constexpr std::size_t patch_index() const noexcept { return patch_offset() - window_offset; }
    [[nodiscard]] constexpr std::uint32_t end() const noexcept { return window_offset + static_cast<std::uint32_t>(size); }
};
inline constexpr std::array<ForceSite, kForceSiteCount> kForceSites{{
    {"f_0679fb (collision)", 0x67A14u, 0x67A2Bu, 37,
     {0x7A, 0x08, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0xB1, 0xB3, 0x85, 0x16, 0xFB, 0x22, 0xC1, 0x20, 0xA6, 0xDB, 0xDD,
      0x0B, 0x69, 0x19, 0x39, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0x89, 0x82, 0xED, 0xE5, 0xD3, 0x20, 0xA6, 0x39}},
    {"f_068025 (entered a vehicle)", 0x6808Au, 0x680A1u, 40,
     {0x7A, 0x08, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0xB1, 0xB3, 0x85, 0x16, 0xFB, 0x22, 0xC1, 0x20, 0xA6, 0xDB, 0xDD,
      0x0B, 0x69, 0x19, 0x39, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0x89, 0x82, 0xED, 0xE5, 0xD3, 0xE3, 0x21, 0x7C, 0xF1,
      0xA7, 0xB6}},
    {"f_068308 (left a vehicle)", 0x6836Du, 0x68384u, 40,
     {0x7A, 0x08, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0xB1, 0xB3, 0x85, 0x16, 0xFB, 0x22, 0xC1, 0x20, 0xA6, 0xDB, 0xDD,
      0x0B, 0x69, 0x19, 0x39, 0xF6, 0xC2, 0x12, 0x8B, 0x69, 0x08, 0x89, 0x82, 0xED, 0xE5, 0xD3, 0xE3, 0x21, 0x9B, 0x94,
      0xA7, 0xB6}},
}};

// The VM decodes the 4 operand bytes of push.i32 one by one: ((b ^ key[i]) * 0x6D) & 0xFF, little
// endian. Kept here so the tests can prove which ID each byte pattern is.
[[nodiscard]] constexpr std::uint32_t decode_i32_operand(const std::uint8_t* raw) noexcept {
    constexpr std::uint8_t key[4]{0x85, 0x94, 0xA7, 0xB6};
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(((raw[i] ^ key[i]) * 0x6Du) & 0xFFu) << (8 * i);
    return value;
}
static_assert(decode_i32_operand(kForceOperandVf.data()) == kVehicleForceId);
static_assert(decode_i32_operand(kForceOperandAf.data()) == kAttackForceId);

enum class ForceSiteState : std::uint8_t {
    Original,  // compares the slot with the VF ID
    Patched,   // compares the slot with the AF ID
    Foreign,   // any other byte differs: never written
};
// A window read from the loaded code: every byte equals the game file's, except the 4 patch bytes,
// which must be exactly the VF or the AF operand.
[[nodiscard]] constexpr ForceSiteState classify_force_site(const ForceSite& site, const std::uint8_t* window,
                                                           std::size_t size) noexcept {
    if (!window || size != site.size || site.size > kForceWindowMax) return ForceSiteState::Foreign;
    const auto p = site.patch_index();
    for (std::size_t i = 0; i < size; ++i)
        if ((i < p || i >= p + kForcePatchSize) && window[i] != site.window[i]) return ForceSiteState::Foreign;
    bool vf = true, af = true;
    for (std::size_t i = 0; i < kForcePatchSize; ++i) {
        vf = vf && window[p + i] == kForceOperandVf[i];
        af = af && window[p + i] == kForceOperandAf[i];
    }
    return vf ? ForceSiteState::Original : af ? ForceSiteState::Patched : ForceSiteState::Foreign;
}
[[nodiscard]] constexpr PatchStep force_patch_step(ForceSiteState site, bool want_patched) noexcept {
    if (site == ForceSiteState::Foreign) return PatchStep::Refuse;
    if (want_patched) return site == ForceSiteState::Original ? PatchStep::Apply : PatchStep::Keep;
    return site == ForceSiteState::Patched ? PatchStep::Restore : PatchStep::Keep;
}

enum class PairRefusal : std::uint8_t {
    None,
    NoManager,       // transient: the manager is not valid
    Inactive,        // transient: the cheat system is not active
    Suspended,       // transient: the game has cheats suspended
    NotAttackForce,  // transient: the slot does not hold Attack Force (it is switched on first)
    CodeUnreadable,  // permanent: the program's code could not be read
    ProgramMismatch, // permanent: the program is not c3607fd5
    CodeMismatch,    // permanent: the code around one of the three checks is not the expected code
    CodeWritesOff,   // permanent: a protection restore failed earlier, no more code writes this session
};
[[nodiscard]] constexpr bool pair_refusal_permanent(PairRefusal refusal) noexcept {
    return refusal == PairRefusal::CodeUnreadable || refusal == PairRefusal::ProgramMismatch ||
        refusal == PairRefusal::CodeMismatch || refusal == PairRefusal::CodeWritesOff;
}
[[nodiscard]] constexpr const char* describe(PairRefusal refusal) noexcept {
    switch (refusal) {
    case PairRefusal::None: return "none";
    case PairRefusal::NoManager: return "the cheat manager is not available";
    case PairRefusal::Inactive: return "the cheat system is not active";
    case PairRefusal::Suspended: return "the game has paused cheats (mission)";
    case PairRefusal::NotAttackForce: return "the slot does not hold Attack Force";
    case PairRefusal::CodeUnreadable: return "the cheats program's code could not be read";
    case PairRefusal::ProgramMismatch: return "the program is not c3607fd5";
    case PairRefusal::CodeMismatch: return "the code around a Vehicle Force check is not the expected code";
    case PairRefusal::CodeWritesOff: return "code writes are off for this session (a page protection could not be restored)";
    }
    return "?";
}

// Everything one look found (inside the VM lock for a round). Guarded reads only.
struct PairInput {
    bool wanted{};            // false to remove the patch (pair ended, suspension, trainer close)
    bool manager_valid{};
    std::uint32_t flags{};
    std::uint32_t slot{};
    bool vehicle_read{};      // +180 was read (manager valid)
    bool vehicle_set{};       // +180 is not all zero
    bool code_read{};         // program hash, code base, size and the three windows were read
    std::uint32_t program_hash{};
    std::uint32_t code_size{};
    std::array<std::array<std::uint8_t, kForceWindowMax>, kForceSiteCount> windows{};
    bool statics_ok{};
    std::uint8_t static_suspended{};
    bool code_writes_allowed{true};
};
struct PairPlan {
    PairRefusal refusal{PairRefusal::None};
    bool code_ok{};
    std::array<ForceSiteState, kForceSiteCount> sites{ForceSiteState::Foreign, ForceSiteState::Foreign,
                                                      ForceSiteState::Foreign};
    std::array<PatchStep, kForceSiteCount> steps{PatchStep::Keep, PatchStep::Keep, PatchStep::Keep};
    bool suspended{};
    bool clear_vehicle{};     // zero +180 (as Vehicle Force's own off does)
    [[nodiscard]] constexpr bool writes() const noexcept {
        for (const auto step : steps)
            if (step == PatchStep::Apply || step == PatchStep::Restore) return true;
        return clear_vehicle;
    }
};
[[nodiscard]] constexpr std::uint32_t force_sites_end() noexcept {
    std::uint32_t end = 0;
    for (const auto& site : kForceSites) end = site.end() > end ? site.end() : end;
    return end;
}
// The decision of one round. Switching on needs every check: the manager, the exact code at all
// three sites, the cheat system active, no suspension, and Attack Force in the slot (so its
// dictionary +160 exists). Switching off puts back every patched site when the code is exactly the
// expected code, and zeroes +180 unless Vehicle Force itself holds the slot (then +180 is its own).
[[nodiscard]] constexpr PairPlan plan_pair_round(const PairInput& in) noexcept {
    PairPlan p;
    p.suspended = in.manager_valid && cheats_suspended(in.flags, in.statics_ok, in.static_suspended);
    bool sites_ok = in.code_read;
    for (std::size_t i = 0; i < kForceSiteCount; ++i) {
        p.sites[i] = in.code_read ? classify_force_site(kForceSites[i], in.windows[i].data(), kForceSites[i].size)
                                  : ForceSiteState::Foreign;
        sites_ok = sites_ok && p.sites[i] != ForceSiteState::Foreign;
    }
    const bool program_ok = in.code_read && in.program_hash == kCheatsProgramHash && in.code_size >= force_sites_end();
    p.code_ok = program_ok && sites_ok;
    PairRefusal code_refusal = PairRefusal::None;
    if (!in.code_read) code_refusal = PairRefusal::CodeUnreadable;
    else if (in.program_hash != kCheatsProgramHash) code_refusal = PairRefusal::ProgramMismatch;
    else if (!p.code_ok) code_refusal = PairRefusal::CodeMismatch;

    if (!in.wanted) {
        bool restore_needed = false;
        for (std::size_t i = 0; i < kForceSiteCount; ++i) {
            const auto step = p.code_ok ? force_patch_step(p.sites[i], false) : PatchStep::Keep;
            restore_needed = restore_needed || step == PatchStep::Restore;
            p.steps[i] = step == PatchStep::Restore && in.code_writes_allowed ? step : PatchStep::Keep;
        }
        p.refusal = code_refusal != PairRefusal::None ? code_refusal
            : restore_needed && !in.code_writes_allowed ? PairRefusal::CodeWritesOff : PairRefusal::None;
        p.clear_vehicle = in.manager_valid && in.vehicle_read && in.vehicle_set && in.slot != kVehicleForceId;
        return p;
    }
    if (!in.manager_valid) { p.refusal = PairRefusal::NoManager; return p; }
    if (code_refusal != PairRefusal::None) { p.refusal = code_refusal; return p; }
    if (!cheat_system_active(in.flags)) { p.refusal = PairRefusal::Inactive; return p; }
    if (p.suspended) { p.refusal = PairRefusal::Suspended; return p; }
    if (in.slot != kAttackForceId) { p.refusal = PairRefusal::NotAttackForce; return p; }
    bool apply = false;
    for (std::size_t i = 0; i < kForceSiteCount; ++i) {
        p.steps[i] = force_patch_step(p.sites[i], true);
        apply = apply || p.steps[i] == PatchStep::Apply;
    }
    if (apply && !in.code_writes_allowed) {
        p.steps = {PatchStep::Keep, PatchStep::Keep, PatchStep::Keep};
        p.refusal = PairRefusal::CodeWritesOff;
    }
    return p;
}

// What the reads after a round (or a plain look) show.
struct PairEvidence {
    bool code_ok{};           // all three windows read and match (patch bytes either value)
    std::array<ForceSiteState, kForceSiteCount> sites{ForceSiteState::Foreign, ForceSiteState::Foreign,
                                                      ForceSiteState::Foreign};
    bool vehicle_read{};
    bool vehicle_set{};
    bool slot_read{};
    std::uint32_t slot{};
};
[[nodiscard]] constexpr bool pair_sites_all(const PairEvidence& e, ForceSiteState state) noexcept {
    if (!e.code_ok) return false;
    for (const auto site : e.sites)
        if (site != state) return false;
    return true;
}
// The pair is on: all three checks compare the slot with the AF ID.
[[nodiscard]] constexpr bool pair_on_done(const PairEvidence& e, bool protection_ok) noexcept {
    return protection_ok && pair_sites_all(e, ForceSiteState::Patched);
}
// The pair is off only when a read shows all three checks compare with the VF ID again (unlike
// Bottles there is no field that can make them fail: the slot holds AF whenever Attack Force is on),
// and +180 is zero unless Vehicle Force itself holds the slot. Without a manager only the code counts.
[[nodiscard]] constexpr bool pair_off_done(const PairEvidence& e, bool protection_ok) noexcept {
    if (!protection_ok || !pair_sites_all(e, ForceSiteState::Original)) return false;
    return !e.vehicle_read || !e.vehicle_set || (e.slot_read && e.slot == kVehicleForceId);
}
// A permanent refusal read outside the lock is checked again inside it; found there, Vehicle
// Force is unticked (Attack Force stays) and Attack Force and Vehicle Force exclude each other again.
enum class PairFallback : std::uint8_t { None, RecheckLocked, Untick };
[[nodiscard]] constexpr PairFallback pair_fallback_action(PairRefusal refusal, bool inside_lock,
                                                          bool unreadable_long = true) noexcept {
    if (!pair_refusal_permanent(refusal)) return PairFallback::None;
    if (refusal == PairRefusal::CodeUnreadable && !unreadable_long) return PairFallback::None;  // retried
    return inside_lock ? PairFallback::Untick : PairFallback::RecheckLocked;
}
// The 4 operand bytes at one patch site, read on their own (cheap; the full window is checked
// inside the lock before any write).
enum class ForceOperand : std::uint8_t { Vf, Af, Other };
[[nodiscard]] constexpr ForceOperand classify_force_operand(const std::uint8_t* bytes) noexcept {
    if (!bytes) return ForceOperand::Other;
    bool vf = true, af = true;
    for (std::size_t i = 0; i < kForcePatchSize; ++i) {
        vf = vf && bytes[i] == kForceOperandVf[i];
        af = af && bytes[i] == kForceOperandAf[i];
    }
    return vf ? ForceOperand::Vf : af ? ForceOperand::Af : ForceOperand::Other;
}
// Whether the pair may have left something behind after a round or a look (the "touched" state
// that keeps the cleanup going and closes the gate for Attack Force or Vehicle Force alone):
// - an AF operand at any site: always (it acts as the patch, whoever wrote it);
// - an operand that is neither VF nor AF, or code that cannot be read: only when the pair wrote to
//   this program before or in this round (a half write may be there), and only until the program
//   is reloaded (its program or code base changed: the patched code is gone);
// - +180 holding a vehicle while the slot is not VF's: only when the pair was ours.
// A round that was refused before any write therefore leaves nothing, and the gate stays open.
struct PairResidue {
    bool previously_touched{};
    bool wrote_code{};        // this round attempted a code write (patch or rollback)
    bool operands_read{};
    std::array<ForceOperand, kForceSiteCount> operands{ForceOperand::Other, ForceOperand::Other, ForceOperand::Other};
    bool program_changed{};   // program or code base known now and at the patch, and different
    bool vehicle_pending{};   // manager valid, +180 set, slot not VF
};
[[nodiscard]] constexpr bool pair_touched_after(const PairResidue& r) noexcept {
    const bool ours = r.previously_touched || r.wrote_code;
    if (r.operands_read)
        for (const auto op : r.operands)
            if (op == ForceOperand::Af) return true;
    if (ours && r.vehicle_pending) return true;
    if (!ours || r.program_changed) return false;
    if (!r.operands_read) return true;
    for (const auto op : r.operands)
        if (op == ForceOperand::Other) return true;
    return false;
}
// While the pair is on: a locked round is needed unless the program is the one we patched and all
// three operands still read AF (a reloaded program shows a new code base or VF operands).
[[nodiscard]] constexpr bool pair_keep_ok(bool same_program, bool operands_read,
                                          const std::array<ForceOperand, kForceSiteCount>& operands) noexcept {
    if (!same_program || !operands_read) return false;
    for (const auto op : operands)
        if (op != ForceOperand::Af) return false;
    return true;
}
// Vehicle Force stays shown ticked, with a status line, while the patch is known to act (an AF
// operand is in place and Attack Force holds the slot) and it cannot be put back (no script_call,
// or code writes are off for the session).
[[nodiscard]] constexpr bool pair_shown_stuck(bool af_operand_seen, bool slot_is_af, bool cleanup_possible) noexcept {
    return af_operand_seen && slot_is_af && !cleanup_possible;
}

// While the patch may still be in place (`pair_touched`), neither force cheat is switched on alone:
// Attack Force alone would get Vehicle Force's effects, and Vehicle Force's own checks would
// compare with AF. Attack Force may go on when the pair is wanted with it (`pair_desired`).
[[nodiscard]] constexpr bool pair_blocks_slot_on(SlotCheat cheat, bool pair_touched, bool pair_desired) noexcept {
    if (!pair_touched) return false;
    if (cheat == SlotCheat::AttackForce) return !pair_desired;
    return cheat == SlotCheat::VehicleForce;
}
// The pair is wanted when the user wants both and Attack Force is ours in the slot (not suspended).
[[nodiscard]] constexpr bool pair_wanted(bool pair_desired, SlotCheat slot_desired, SlotCheat slot_owned,
                                         bool slot_suspended) noexcept {
    return pair_desired && slot_desired == SlotCheat::AttackForce && slot_owned == SlotCheat::AttackForce &&
        !slot_suspended;
}

// The menu's wish for the slot: the slot cheat, and whether Vehicle Force runs beside Attack Force
// (`pair`, only with `cheat` == AttackForce). One tick or untick of a box gives the next wish.
struct SlotWish {
    SlotCheat cheat{SlotCheat::None};
    bool pair{};
    constexpr bool operator==(const SlotWish&) const = default;
};
[[nodiscard]] constexpr SlotWish next_slot_wish(SlotWish now, SlotCheat box, bool value, bool forces_stack) noexcept {
    const bool af = box == SlotCheat::AttackForce, vf = box == SlotCheat::VehicleForce;
    const bool both_now = now.cheat == SlotCheat::AttackForce && now.pair;
    if (value) {
        if (forces_stack && vf && now.cheat == SlotCheat::AttackForce) return {SlotCheat::AttackForce, true};
        if (forces_stack && af && now.cheat == SlotCheat::VehicleForce) return {SlotCheat::AttackForce, true};
        if (af && now.cheat == SlotCheat::AttackForce) return now;
        return {box, false};
    }
    if (both_now && af) return {SlotCheat::VehicleForce, false};
    if (both_now && vf) return {SlotCheat::AttackForce, false};
    if (now.cheat == box) return {};
    return now;
}
// Whether the box is ticked for the wish.
[[nodiscard]] constexpr bool slot_wish_shows(SlotWish wish, SlotCheat box) noexcept {
    if (box == SlotCheat::None) return false;
    return wish.cheat == box || (box == SlotCheat::VehicleForce && wish.cheat == SlotCheat::AttackForce && wish.pair);
}

// The exclusion rule of the four boxes. With the patch available (`bottles_stacks`), Exploding
// Bottles runs beside any of the other three. With the force pair available (`forces_stack`),
// Attack Force and Vehicle Force run together; Exploding Balls still excludes both. Without the
// patches (the fallbacks), the cheats share the slot exactly as before.
[[nodiscard]] constexpr bool slot_cheat_exclusive(SlotCheat cheat, bool bottles_stacks) noexcept {
    return cheat != SlotCheat::None && !(bottles_stacks && cheat == SlotCheat::ExplodingBottles);
}
[[nodiscard]] constexpr bool slot_cheats_conflict(SlotCheat a, SlotCheat b, bool bottles_stacks,
                                                  bool forces_stack = false) noexcept {
    const bool force_pair = (a == SlotCheat::AttackForce && b == SlotCheat::VehicleForce) ||
        (a == SlotCheat::VehicleForce && b == SlotCheat::AttackForce);
    return a != b && slot_cheat_exclusive(a, bottles_stacks) && slot_cheat_exclusive(b, bottles_stacks) &&
        !(forces_stack && force_pair);
}
// Favorites autostart: a slot-cheat favorite is started only when no favorite started before it
// (in favorites order) conflicts with it, so autostart never switches between them. `cheats[i]` is
// the slot cheat of favorite i (None for other options, which are always kept).
constexpr void autostart_slot_keep(const SlotCheat* cheats, bool* keep, std::size_t count, bool bottles_stacks,
                                   bool forces_stack) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        keep[i] = true;
        for (std::size_t j = 0; j < i && keep[i]; ++j)
            if (keep[j] && slot_cheats_conflict(cheats[j], cheats[i], bottles_stacks, forces_stack)) keep[i] = false;
    }
}

// What the menu shows for the four boxes and the status line.
enum class SlotStatus : std::uint8_t {
    Idle,
    GameCheatActive,  // the slot holds a cheat from the game: ours cannot be switched on
    Paused,           // the game suspended cheats while ours is on
    WaitingForBalls,  // Exploding Balls is waiting for a safe moment to switch off
    NoSaveGuard,      // static 0x224 could not be resolved: none can be switched on
    PenaltyApplied,   // a suspend and resume fell between two ticks and the game applied the penalty
    CallsOff,         // script_call is latched off while ours holds the slot
    SuspendedRefused, // switching on was refused because the game has cheats suspended
};

// Whether a refusal status shown while none of ours is on is out of date (polled once a second).
// GameCheatActive ends when the slot is free; SuspendedRefused when the game's suspension ended;
// NoSaveGuard when the statics resolve and 0x224 and 0x220 are clear again. A manager that is not
// valid ends every one of them (new session, Story Mode left).
struct IdleStatusInput {
    bool manager_valid{};
    std::uint32_t flags{};
    std::uint32_t slot{};
    bool statics_ok{};
    std::uint8_t static_suspended{};
    std::uint32_t static_saved_id{};
};
constexpr bool idle_status_polled(SlotStatus status) noexcept {
    return status == SlotStatus::GameCheatActive || status == SlotStatus::SuspendedRefused ||
        status == SlotStatus::NoSaveGuard;
}
constexpr bool idle_status_stale(SlotStatus status, const IdleStatusInput& in) noexcept {
    if (!idle_status_polled(status)) return false;
    if (!in.manager_valid) return true;
    switch (status) {
    case SlotStatus::GameCheatActive: return in.slot == 0;
    case SlotStatus::SuspendedRefused:
        return (in.flags & kManagerSuspendedBit) == 0 && (!in.statics_ok || in.static_suspended == 0);
    case SlotStatus::NoSaveGuard: return in.statics_ok && in.static_suspended == 0 && in.static_saved_id == 0;
    default: return false;
    }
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

// Slot cheats. Menu thread: records which one is wanted (None = all off); the script-thread tick
// switches, at most one at a time. Ticking another one switches. Exploding Bottles is the exception
// while bottles_stacks() is true: it runs beside the others through the +76 patch.
[[nodiscard]] bool slot_cheats_available() noexcept;
// False once the +76 patch was refused for this session (Bottles then uses the slot as before).
[[nodiscard]] bool bottles_stacks() noexcept;
// False once the force-pair patch was refused for this session (Attack Force and Vehicle Force then
// exclude each other as before).
[[nodiscard]] bool forces_stack() noexcept;
// True while Vehicle Force beside Attack Force is known to act and cannot be put back: the box stays
// ticked and the menu says it stays on with Attack Force until the story scripts are reloaded.
[[nodiscard]] bool pair_stuck() noexcept;
// True while Bottles is known to be on and cannot be switched off (script_call unusable): the box
// stays ticked and the menu says it stays on until the story scripts are reloaded.
[[nodiscard]] bool bottles_stuck() noexcept;
// True when the menu should show this cheat ticked: it is the wanted one, or it is Exploding Balls
// waiting for a safe moment to switch off while nothing else is wanted.
[[nodiscard]] bool slot_cheat_shown(SlotCheat cheat) noexcept;
bool set_slot_cheat(SlotCheat cheat, bool value);
[[nodiscard]] SlotStatus slot_status() noexcept;

// Any model through the cheats' spawn placement. Script thread only, one at a time. start returns
// false with the reason in `status`. poll reports Finished or Lost once, then None; the vehicle is
// invalid when the game ended the spawn without creating one (it found no place).
enum class PlacedSpawn { None, Running, Finished, Lost };
bool start_placed_spawn(std::uint64_t model, i18n::Text& status);
PlacedSpawn poll_placed_spawn(native_invoker::scrGuid& vehicle);

void tick();      // Game script thread only.
void shutdown();  // Game script thread only: undoes every effect.

} // namespace builtin_cheats
