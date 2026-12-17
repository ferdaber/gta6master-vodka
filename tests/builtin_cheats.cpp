#include "builtin_cheats.hpp"
#include "cheat_features.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

// Expected values are copied from the native-call spec, not derived from the code under test.
int main() {
    using namespace builtin_cheats;

    // Heat: hash -> index (spec f_040b92), unknown is 0.
    CHECK(heat_index_from_hash(0) == 0);
    CHECK(heat_index_from_hash(0xDCE6E966u) == 1);
    CHECK(heat_index_from_hash(0xB846A9F9u) == 2);
    CHECK(heat_index_from_hash(0x79899614u) == 3);
    CHECK(heat_index_from_hash(0x622EEB4Eu) == 4);
    CHECK(heat_index_from_hash(0x5D81EFFBu) == 5);
    CHECK(heat_index_from_hash(0x9326A70Cu) == 6);
    CHECK(heat_index_from_hash(0x12345678u) == 0);
    // Index -> hash table, including the out-of-range behaviour of the game's switch.
    CHECK(heat_hash_for_index(1) == 0xDCE6E966u);
    CHECK(heat_hash_for_index(5) == 0x5D81EFFBu);
    CHECK(heat_hash_for_index(6) == 0x9326A70Cu);
    CHECK(heat_hash_for_index(7) == 0x9326A70Cu);
    CHECK(heat_hash_for_index(-1) == 0u);

    // One press: 0..4 go up by one, 5 and above change nothing.
    for (int level = 0; level <= 4; ++level) {
        const auto step = raise_step(level);
        CHECK(step.kind == StepKind::Set);
        CHECK(step.target == level + 1);
    }
    CHECK(raise_step(5).kind == StepKind::AtCap);
    CHECK(raise_step(6).kind == StepKind::AtCap);
    CHECK(raise_step(4).target == 5);  // 4 -> 5 is allowed, 5 is the highest a press creates

    // Time: +6 and -6 hours wrap (spec: (h+6)%24; h<6 -> h+24 before subtracting 6).
    CHECK(shifted_hour(20, 6) == 2);
    CHECK(shifted_hour(23, 6) == 5);
    CHECK(shifted_hour(3, -6) == 21);
    CHECK(shifted_hour(6, -6) == 0);
    CHECK(shifted_hour(0, -6) == 18);
    CHECK(shifted_hour(0, 6) == 6);
    CHECK(shifted_hour(12, 6) == 18);

    // Screen filters: all 16 effect hashes by postfx index, as in the spec table.
    const std::uint32_t expected_hashes[16]{
        0xDF663C05u, 0xA53CC7B3u, 0xB6F9EB2Du, 0x88C70EC8u, 0x1AAC3290u, 0xEBE65505u, 0xFDB1789Bu, 0xCF829C3Eu,
        0x2314C321u, 0x5546A784u, 0xC6AF96D0u, 0x1FEC494Cu, 0x115AAC29u, 0x8B90A093u, 0x88E59B3Du, 0xFB36FFDEu};
    for (int i = 0; i < 16; ++i) CHECK(filter_hash(i) == expected_hashes[i]);
    CHECK(filter_hash(-1) == 0 && filter_hash(16) == 0);
    CHECK(std::string(kFilterNames[0]) == "Golden Hour");
    CHECK(std::string(kFilterNames[9]) == "Dollhouse");
    CHECK(std::string(kFilterNames[15]) == "Hellscape");
    CHECK(filter_toggle(0) == Toggle::Filter00);
    CHECK(filter_toggle(15) == Toggle::Filter15);
    CHECK(kToggleCount == 19);

    // Filter bookkeeping: each filter is started once and stopped once.
    {
        std::uint16_t applied = 0;
        auto ops = plan_filter_ops(0b101, applied, false);
        CHECK(ops.start == 0b101 && ops.stop == 0);
        applied = apply_filter_ops(applied, ops);
        // Nothing changes: no periodic restart.
        ops = plan_filter_ops(0b101, applied, false);
        CHECK(ops.start == 0 && ops.stop == 0);
        // Add one, drop one.
        ops = plan_filter_ops(0b110, applied, false);
        CHECK(ops.start == 0b010 && ops.stop == 0b001);
        applied = apply_filter_ops(applied, ops);
        CHECK(applied == 0b110);
        // A ped change stops and starts the active ones exactly once.
        ops = plan_filter_ops(0b110, applied, true);
        CHECK(ops.stop == 0b110 && ops.start == 0b110);
        applied = apply_filter_ops(applied, ops);
        CHECK(applied == 0b110);
        // All off.
        ops = plan_filter_ops(0, applied, false);
        CHECK(ops.stop == 0b110 && ops.start == 0);
        CHECK(apply_filter_ops(applied, ops) == 0);
        // Restart with nothing wanted only stops.
        ops = plan_filter_ops(0, 0b11, true);
        CHECK(ops.stop == 0b11 && ops.start == 0);
    }

    // No Fall Damage constants: disable values are exactly 15.0 then 1.0.
    CHECK(kNoFallPedDisableValue == 15.0f);
    CHECK(kNoFallSlotDisableValue == 1.0f);
    CHECK(kNoFallPedEnableValue == -1.0f);
    CHECK(kNoFallSlotEnableValue == 0.0f);
    CHECK(kNoFallPlayerSlot == 10);
    CHECK(kShortstrawWeapon == 0xDD26FA33u);

    // The cheat system flag and the spawn request state.
    CHECK(kManagerActiveBit == cheat_features::kFlagActive);
    CHECK(cheat_system_active(0x2));
    CHECK(cheat_system_active(0x1FF));
    CHECK(!cheat_system_active(0));
    CHECK(!cheat_system_active(0x1 | 0x4 | 0x40 | 0x100));
    CHECK(!spawn_running(0));
    CHECK(spawn_running(1));
    CHECK(spawn_running(9));
    CHECK(spawn_running(-1));
    // VM field +N sits at object + 8 + N.
    CHECK(kManagerFlagsOffset == 608);
    CHECK(kManagerSpawnRequestOffset == 32);
    CHECK(kManagerVariantOffset == 136);
    CHECK(kSpawnRequestStateOffset == 112);
    CHECK(kSpawnRequestModelOffset == 24);
    CHECK(kSpawnRequestVariantOffset == 32);
    CHECK(kSpawnRequestVehicleOffset == 36);
    CHECK(kSpawnRequestEnteredOffset == 116);

    // Placing any model: the Bulldozer's handler is the template, and the model may only be
    // replaced while the request is exactly as that handler leaves it.
    CHECK(kPlacementHandler == 0x09A936u);
    CHECK(std::any_of(kVehicleCheats.begin(), kVehicleCheats.end(), [](const VehicleCheat& cheat) {
        return cheat.handler == kPlacementHandler && cheat.model == kPlacementHandlerModel;
    }));
    const SpawnRequestView fresh{0xDB4399E43A1C19DEull, 0, 1, 0};
    CHECK(placement_request_fresh(fresh));
    for (std::int32_t state : {0, 2, 6, 9, -1}) {
        auto other = fresh;
        other.state = state;
        CHECK(!placement_request_fresh(other));
    }
    auto changed = fresh;
    changed.entered = 1;  // the state machine has already run
    CHECK(!placement_request_fresh(changed));
    changed = fresh;
    changed.variant = 0xC1E908D2u;  // another cheat's request
    CHECK(!placement_request_fresh(changed));
    changed = fresh;
    changed.model = 0x4892BE1F9E76DE37ull;
    CHECK(!placement_request_fresh(changed));

    // Stuck spawns: only the states that depend on the model, and never before the limit.
    CHECK(unstick_spawn_state(6, 29999) == 0 && unstick_spawn_state(6, 30000) == 9);
    CHECK(unstick_spawn_state(7, 9999) == 0 && unstick_spawn_state(7, 10000) == 8);
    CHECK(unstick_spawn_state(8, 14999) == 0 && unstick_spawn_state(8, 15000) == 9);
    for (std::int32_t state : {-1, 0, 1, 2, 3, 4, 5, 9, 10}) CHECK(unstick_spawn_state(state, 600000) == 0);

    // Handler offsets from the spec.
    CHECK(kCheatsProgramHash == 0xC3607FD5u);
    CHECK(kActivateCheatSystem == 0x0975A2u);
    CHECK(kHandlerCash == 0x040FF1u);
    CHECK(kHandlerMaxAmmo == 0x040EA8u);
    CHECK(kHandlerBodyArmor == 0x0417B3u);
    CHECK(kHandlerRocketLauncher == 0x0412D2u);
    CHECK(kHandlerAllExplosives == 0x041314u);
    CHECK(kHandlerCycleWeather == 0x0694BFu);
    CHECK(kHandlerExplosiveShotgun == 0x041694u);

    // 21 vehicle spawns: names, model keys and handlers from spec table 4.2, all unique.
    struct Expected { const char* name; std::uint64_t model; std::uint32_t handler; };
    const Expected vehicles[21]{
        {"Airboat 09", 0x10880FEC5B245C35ull, 0x09A2FE}, {"Interstate Ambulance", 0x4987C27AFC041E6Dull, 0x09A86F},
        {"Bravado Banshee", 0x4892BE1F9E76DE37ull, 0x09A6E1}, {"Tuff BMX", 0x70D54E4D43616BCBull, 0x09AD15},
        {"HVY Bulldozer", 0xDB4399E43A1C19DEull, 0x09A936}, {"Nagasaki Carbon RS", 0x736D06980A834213ull, 0x09AB87},
        {"'65 Vapid Dominator", 0x5C47104599AA0B25ull, 0x09AC4E}, {"Progen Emerus", 0x9132B1FA6B156C7Cull, 0x09A553},
        {"MTL Pumper", 0x9F174535F0776A5Bull, 0x09A7A8}, {"Inflatable Flamingo", 0x3B2B126772B99471ull, 0x09A3C5},
        {"Brimstone Golfer", 0xB59FFDA014CF5C1Aull, 0x09A61A}, {"Lapwing Mallard", 0xF9C61F0E90752BEDull, 0x099FE2},
        {"Maibatsu Boomazoom", 0x3CBD42C50F146E14ull, 0x09ADDC}, {"Hauners P-996 Lazer", 0x6C0088BE0B1440A1ull, 0x09A170},
        {"Hauners Rhino Tank", 0x833F7939ECB6A4E3ull, 0x09AAC0}, {"Maibatsu Sanchez", 0x10D323D555AC74DBull, 0x09AF6A},
        {"Nagasaki Sea Sparrow", 0xA71A14DE62ABC578ull, 0x09A0A9}, {"Speeder 700 GT", 0xEED924E131E0F119ull, 0x09A237},
        {"Vapid Stanier G2 Taxi", 0x72373068D9E0599Eull, 0x09A9F9}, {"Truffade Thrax", 0x98616824B640027Aull, 0x09A48C},
        {"Western Zombie Bobber", 0xABC6A0AF403D7B74ull, 0x09AEA3},
    };
    CHECK(kVehicleCheats.size() == 21);
    std::set<std::uint32_t> handlers;
    std::set<std::uint64_t> models;
    for (std::size_t i = 0; i < 21; ++i) {
        CHECK(std::string(kVehicleCheats[i].name) == vehicles[i].name);
        CHECK(kVehicleCheats[i].model == vehicles[i].model);
        CHECK(kVehicleCheats[i].handler == vehicles[i].handler);
        CHECK(kVehicleCheats[i].handler >= 0x099FE2 && kVehicleCheats[i].handler <= 0x09AF6A + 0x100);
        handlers.insert(kVehicleCheats[i].handler);
        models.insert(kVehicleCheats[i].model);
    }
    CHECK(handlers.size() == 21);
    CHECK(models.size() == 21);
    // None of the vehicle handlers is one of the other handlers.
    for (const auto other : {kActivateCheatSystem, kHandlerCash, kHandlerMaxAmmo, kHandlerBodyArmor, kHandlerRocketLauncher,
             kHandlerAllExplosives, kHandlerCycleWeather, kHandlerExplosiveShotgun})
        CHECK(handlers.count(other) == 0);
    return 0;
}
