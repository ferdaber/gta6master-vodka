#include "game_features.hpp"

#include "carried.hpp"
#include "fault_guard.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "process_memory.hpp"
#include "world_features.hpp"
#include "trainer_features.hpp"
#include "player_progress.hpp"
#include "vehicle_spawn.hpp"
#include "watercraft.hpp"
#include "fitness_features.hpp"
#include "cheat_features.hpp"
#include "builtin_cheats.hpp"
#include "mission_save.hpp"
#include "ride_skip.hpp"
#include "scooter_bros.hpp"
#include "scooter_delivery.hpp"
#include "bret_pickup.hpp"
#include "bret_lucia.hpp"
#include "tool_unlocks.hpp"
#include "pns_unlocks.hpp"
#include "loadout_anywhere_runtime.hpp"
#include "group_members.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace game_features {
namespace {

using i18n::Text;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetSecondaryPlayerPed = 0xDA47D31E9BE29968;
constexpr std::uint64_t kSetEntityInvincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t kGetEntityProofs = 0x05EF7715930F2528;
constexpr std::uint64_t kSetEntityProofs = 0x9076F4470511F663;
constexpr std::uint64_t kGetEntityCanBeDamaged = 0x0D0FFA028A20618C;
constexpr std::uint64_t kSetEntityCanBeDamaged = 0x46F179E0F2F92ADD;
constexpr std::uint64_t kRestorePedStamina = 0x76405DE098A97F2F;
constexpr std::uint64_t kSetPlayerWantedLevel = 0x88C97E5E37D82C5F;
constexpr std::uint64_t kSetMaxWantedLevel = 0x11DC91E6D75B42D3;
constexpr std::uint64_t kSetEveryoneIgnorePlayer = 0x76DA47ADCB9CF589;
constexpr std::uint64_t kSetPoliceIgnorePlayer = 0x3CDC5451252F7504;
constexpr std::uint64_t kGetMaxWantedLevel = 0x1D4867B52FB3052E;
constexpr std::uint64_t kGetPlayerWantedLevel = 0xF6740262543ACD06;
constexpr std::uint64_t kIsWaypointActive = 0x3954A11BDFD4E440;
constexpr std::uint64_t kGetWaypointCoords = 0x3C0878C4D64CF2F8;
constexpr std::uint64_t kSetWaypointOff = 0xFDF2CBC60573BE17;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kGetEntityForwardVector = 0xA44F6468DBED263F;
constexpr std::uint64_t kSetVehicleOnGroundProperly = 0xFE1F80AD8D9CCCDA;
constexpr std::uint64_t kIsEntityUpsideDown = 0xBE5526B5EF621C25;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kSetEntityCoords = 0x53E25C7ADC65CCAE;
constexpr std::uint64_t kSetEntityHeading = 0xBA3B9AE430D463F9;
constexpr std::uint64_t kGetEntityHealth = 0x158C3F087DC97878;
constexpr std::uint64_t kGetEntityMaxHealth = 0x92E8F3C3EA28A89F;
constexpr std::uint64_t kSetPedMaxHealth = 0xB0CBE62C0A09C873;
constexpr std::uint64_t kGetPlayerIndex = 0x26A8372BB81C7A4F;
constexpr std::uint64_t kSetPlayerHealthRechargeMultiplier = 0x14308F2177663DBB;
constexpr std::uint64_t kSetEntityAlpha = 0xE2618458F20896D4;
// Drunk, as the game's built-in Drunk cheat does it (script c3607fd5, f_072f6b / f_069327).
constexpr std::uint64_t kDrunkPrepare = 0xD7FEAF17C2AFD118;
constexpr std::uint64_t kGetGroupMembers = 0xABF64623D443A26C;
constexpr std::uint64_t kClearDrunk = 0x11F9F41C1A1C8E20;
constexpr int kMaxGroupMembers = 64;  // upper bound on companions copied out
constexpr std::uint64_t kSetPedDrunkness = 0xA4FB052CBF9330AA;
constexpr std::uint64_t kFirstPersonCameraMode = 0xF800DCFF50A3EC2B;
constexpr std::uint64_t kIsFirstPersonCameraMode = 0x6BA55EF6A2A154F5;
constexpr std::uint64_t kIsGameplayCamRendering = 0xB7CB1BED799F158E;
constexpr std::uint64_t kGetPedVital = 0x8A0D044446E8FB87;
constexpr std::uint64_t kGetPedVitalMax = 0x9B2B5774602469A3;
constexpr std::uint64_t kSetPedVital = 0xC3357AF4A6E5DEC9;
constexpr std::uint64_t kSetEntityHealth = 0x742054EA53D89812;
constexpr std::uint64_t kSetVehicleFixed = 0x562E51A9867EED7D;
constexpr std::uint64_t kSetVehicleUndriveable = 0x8EC5D56B9177B454;
constexpr std::uint64_t kIsVehicleTyreBurst = 0x0522993D57192214;
constexpr std::uint64_t kSetVehicleTyreFixed = 0xE96DF8FD94B93678;
constexpr std::uint64_t kGetMaxAmmoInClip = 0x15769D055C723003;
// The clip top-up the built-in Infinite Ammo / No Reload cheats run first (script c3607fd5).
constexpr std::uint64_t kGetWeaponAmmoItem = 0xCD94608B80152C74;
constexpr std::uint64_t kGetPedAmmoByType = 0xAA86B93EC62DDFCE;
constexpr std::uint32_t kCheatAmmoTag = 0x4EB1D11A;
// Unlimited Focus, as the game's built-in cheat does it (script c3607fd5, f_040f99): the Native
// (ped, slot, bool) for slots 0 and 1. Not yet tried in the running game.
constexpr std::uint64_t kSetFocusSlot = 0x4FA3C27CD75EC409;
// Focus multipliers, slots 0 and 1: set (ped, slot, float[3]{charge, drain, capacity}), where a
// negative value is left unchanged, and reset (ped, slot, index), where index 1 is the drain.
constexpr std::uint64_t kSetFocusMultipliers = 0xF6D6BFE6D03EA251;
constexpr std::uint64_t kResetFocusMultiplier = 0xFBAEC2554BC03245;
constexpr std::uint64_t kSetPedAmmoByType = 0xEE189281A02E1E0F;
constexpr std::uint64_t kIsWeaponValid = 0xA30CCB4C6C838EE9;
constexpr std::uint64_t kHasPedGotWeapon = 0x770BD74372134FD0;
constexpr std::uint64_t kGetCurrentPedWeapon = 0x465FE2ABC5781BB4;
constexpr std::uint64_t kSetCurrentPedWeapon = 0xAB6883F352096D4D;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kReferenceVehicleFuelValue = 0x27AF2B2CB362AC7B;
constexpr std::uint64_t kSetVehicleEngineHealth = 0x74B9AB107423A466;
constexpr std::uint64_t kSetVehicleBodyHealth = 0x0D73985FAA33551B;
constexpr std::uint64_t kSetVehiclePetrolTankHealth = 0x1C4136B3954D6E71;
constexpr std::uint64_t kSetPedSweat = 0xA69C82E0D84FBFA0;
constexpr std::uint64_t kStopEntityFire = 0x3BF3E1677C6F8AE2;
constexpr std::uint64_t kSetVehicleTyreBurst = 0x7EBEF0D1E7E88C8D;
constexpr std::uint64_t kExplodeVehicle = 0x13A896288A231261;
constexpr std::uint64_t kSetVehicleOwned = 0x12C6863A44A5C057;
constexpr std::uint64_t kSetVehicleStolen = 0x200DA36593CD037E;
constexpr std::uint64_t kSetVehicleDoorBroken = 0x5E39287F699930DF;
constexpr std::uint64_t kSetVehicleDirtLevel = 0x116EA2F58A73CB9F;
constexpr std::uint64_t kGetEntityHeading = 0x91D0AAF83DCF226A;
constexpr std::uint64_t kSetCoordsAndHeading = 0xA3DF0FC3F6E71CA9;
constexpr std::uint64_t kGetStamina = 0x76C5574A88A5E358;
constexpr std::uint64_t kGetMaxStamina = 0x49EC11AA34BD501D;
constexpr std::uint64_t kGetStaminaDepletion = 0xA65F76A47DA0922A;
constexpr std::uint64_t kGetStaminaRecharge = 0x09CB540F1897814D;
constexpr std::uint64_t kSetStaminaDepletion = 0x7A276DB410A5C2DD;
constexpr std::uint64_t kSetStaminaRecharge = 0xC5754B5BCBA36066;
constexpr std::uint64_t kSetInfiniteAmmo = 0x494358BE0455E1F9;
constexpr std::uint64_t kReferenceInfiniteAmmo = 0xB97496400434A90C;

struct alignas(16) NativeVector3 {
    float x{};
    float y{};
    float z{};
    float reserved{};
};
static_assert(sizeof(NativeVector3) == 16 && alignof(NativeVector3) == 16);

std::atomic<bool> g_invincibility_enabled{};
std::atomic<bool> g_invincibility_request_pending{};
native_invoker::Ped g_invincibility_ped{};
ULONGLONG g_invincibility_last_apply{};
struct InvincibilityBaseline {
    std::uint32_t proofs{};
    bool can_be_damaged{};
    bool valid{};
};
InvincibilityBaseline g_invincibility_baseline;
std::atomic<bool> g_player_action_pending{};
std::atomic<Text> g_status{Text::RuntimeStarting};
std::atomic<bool> g_health_refresh_pending{};
std::mutex g_health_mutex;
std::optional<PlayerHealth> g_health;
ULONGLONG g_health_updated_at{};
std::atomic<bool> g_position_refresh_pending{};
std::mutex g_position_mutex;
std::optional<Position> g_current_target_position;
ULONGLONG g_position_updated_at{};
std::atomic<bool> g_auto_waypoint_enabled{};
std::atomic<bool> g_auto_waypoint_reset_requested{};
ULONGLONG g_auto_waypoint_last_check{};
std::optional<Position> g_auto_waypoint_last_target;
// The marker an automatic teleport is working on. It becomes the last target only once the
// teleport arrives or is cancelled; a teleport that times out (the first one after loading a
// save can) or never starts is retried a few times instead of being forgotten.
struct AutoWaypointAttempt {
    Position target{};
    std::uint32_t finish_count{};
    unsigned attempts{};
    bool waiting{};
    ULONGLONG retry_at{};
};
std::optional<AutoWaypointAttempt> g_auto_waypoint_attempt;
constexpr unsigned kAutoWaypointAttempts = 3;
constexpr ULONGLONG kAutoWaypointRetryDelay = 2000;
// Covers the landing spot: street level up to 48 m, dry ground up to 96 m, and 80 m short of an
// activity plus the street search there.
constexpr float kAutoWaypointArrivedRadius = 150.0f;
// Missions are cancelled by the game when the player appears on top of them, so teleports to one
// land this far away and let the player walk or drive in. Other map icons (shops and so on) land
// at the icon.
constexpr float kActivityApproachDistance = 80.0f;
// The waypoint state singleton (pointer at this RVA; IS_WAYPOINT_ACTIVE and the waypoint coordinate
// handler read it) holds at +0x08 the blip the waypoint is drawn on. A waypoint placed on a map icon
// (mission, shop) reuses that icon's blip and stores a non-zero hash at +0x30; one clicked on the
// empty map uses its own blip and leaves +0x30 zero (live reads, 2026-12-16).
constexpr std::uintptr_t kWaypointStateRva = 0x074FC268;
// Blips are 0x150-byte records in one pool, with a self pointer at +0x50, the icon sprite hash at
// +0x88 and a category hash at +0x110. The game overwrites +0x110 on the blip the waypoint is on,
// so the category comes from the other blips that show the same sprite (live reads, 2026-12-17).
constexpr std::size_t kBlipSize = 0x150;
constexpr std::size_t kBlipSelfOffset = 0x50;
constexpr std::size_t kBlipSpriteOffset = 0x88;
constexpr std::size_t kBlipCategoryOffset = 0x110;
// About 970 blips were live; the pool spanned under 0x150 * 1000 bytes on either side of any blip.
constexpr std::size_t kBlipScanSpan = kBlipSize * 4000;
// Categories whose blips are missions: generic mission markers and story missions with a character
// icon (both confirmed in game), plus a third mission-like group of character icons.
constexpr std::uint32_t kMissionBlipCategories[] = {0x59F93835, 0xD747071F, 0xA7BCE98F};
// Sprites seen only on blips in those categories (logs, 2026-12-18). A waypoint on the only blip
// that shows a sprite cannot borrow a category from another blip; it is a mission only when its
// sprite is one of these. Bars, shops and other one-off places land at their icon.
constexpr std::uint32_t kMissionBlipSprites[] = {0x567F3AC3, 0xFA79D23F, 0x50A12A3A};
struct WaypointIcon {
    bool known{};            // The state could be read.
    std::uint32_t hash{};    // Non-zero when the waypoint is on a map icon.
    std::uint32_t sprite{};
    std::uintptr_t blip{};
};
WaypointIcon read_waypoint_icon() noexcept {
    const auto base = native_invoker::game_image_base();
    std::uintptr_t state{};
    WaypointIcon icon{};
    if (!base || process_memory::read(base + kWaypointStateRva, {reinterpret_cast<char*>(&state), sizeof(state)}) ||
        !state || process_memory::read(state + 0x08, {reinterpret_cast<char*>(&icon.blip), sizeof(icon.blip)}) ||
        !icon.blip ||
        process_memory::read(state + 0x30, {reinterpret_cast<char*>(&icon.hash), sizeof(icon.hash)}) ||
        process_memory::read(icon.blip + kBlipSpriteOffset, {reinterpret_cast<char*>(&icon.sprite), sizeof(icon.sprite)}))
        return {};
    icon.known = true;
    return icon;
}
struct SpriteCategories {
    unsigned blips{};    // Other blips with the sprite and a category.
    unsigned missions{}; // Of those, blips in a mission category.
    std::uint32_t first{};
};
// Reads the categories of the other blips that show `sprite`, scanning the pool around `blip`.
SpriteCategories sprite_categories(std::uintptr_t blip, std::uint32_t sprite) {
    SpriteCategories result{};
    const auto start = blip > kBlipScanSpan ? blip - kBlipScanSpan : 0;
    const auto end = blip + kBlipScanSpan;
    std::vector<char> chunk(process_memory::max_transfer_size);
    const auto u32 = [&](std::size_t at) {
        std::uint32_t value{};
        std::memcpy(&value, chunk.data() + at, sizeof(value));
        return value;
    };
    // Chunks overlap by one record so a record on a chunk boundary is seen whole.
    const auto step = chunk.size() - kBlipSize;
    for (auto address = start & ~std::uintptr_t{7}; address < end; address += step) {
        if (process_memory::read(address, chunk)) continue;
        for (std::size_t offset = 0; offset + kBlipSize <= chunk.size() && offset < step; offset += 8) {
            std::uintptr_t self{};
            std::memcpy(&self, chunk.data() + offset + kBlipSelfOffset, sizeof(self));
            if (self != address + offset || self == blip || u32(offset + kBlipSpriteOffset) != sprite) continue;
            const auto category = u32(offset + kBlipCategoryOffset);
            if (!category) continue;
            if (!result.blips++) result.first = category;
            if (std::find(std::begin(kMissionBlipCategories), std::end(kMissionBlipCategories), category) !=
                std::end(kMissionBlipCategories)) ++result.missions;
        }
    }
    return result;
}
// Fallback when the state cannot be read: a waypoint on an icon often snaps to the icon's
// whole-number height (3.00, 25.00), but not always (7.10 on a mission), so this misses some.
bool waypoint_height_looks_like_icon(float z) noexcept {
    return std::isfinite(z) && z != 0.0f && std::abs(z - std::round(z)) < 0.005f;
}
// How far short of the waypoint to land: missions need the player to arrive, so they and any icon
// that cannot be identified land kActivityApproachDistance away; other icons land at the icon.
float waypoint_approach_distance(float z) {
    const auto icon = read_waypoint_icon();
    char details[256];
    if (!icon.known) {
        const bool on_icon = waypoint_height_looks_like_icon(z);
        std::snprintf(details, sizeof(details),
            "Waypoint state unreadable; height %.2f %s like a map icon.", z, on_icon ? "looks" : "does not look");
        gta6master_log::write(details);
        return on_icon ? kActivityApproachDistance : 0.0f;
    }
    if (!icon.hash) return 0.0f;
    const auto categories = sprite_categories(icon.blip, icon.sprite);
    const bool known_mission_sprite = std::find(std::begin(kMissionBlipSprites), std::end(kMissionBlipSprites),
        icon.sprite) != std::end(kMissionBlipSprites);
    const bool mission = categories.missions || (!categories.blips && known_mission_sprite);
    std::snprintf(details, sizeof(details),
        "Waypoint is on a map icon (hash 0x%08X, sprite 0x%08X; %u other blips, category 0x%08X, %u in a "
        "mission category); %s.", icon.hash, icon.sprite, categories.blips, categories.first,
        categories.missions, mission ? "treating it as a mission and landing short so the game keeps it"
                                     : "not a mission, landing at the icon");
    gta6master_log::write(details);
    return mission ? kActivityApproachDistance : 0.0f;
}
std::atomic<bool> g_wanted_refresh_pending{};
std::mutex g_wanted_level_mutex;
std::optional<int> g_wanted_level;
std::optional<int> g_max_wanted_level;
ULONGLONG g_wanted_level_updated_at{};
// The game's maximum wanted level before Never wanted set it to 0; put back when Never wanted goes off.
std::atomic<int> g_never_wanted_saved_max{-1};
constexpr int kGameMaxWantedLevel = 6; // SET_MAX_WANTED_LEVEL caps at 6 (0x03E960C0).

std::atomic<bool> g_infinite_ammo_enabled{};
native_invoker::Ped g_infinite_ammo_ped{};
ULONGLONG g_infinite_ammo_last_apply{};
std::atomic<bool> g_infinite_focus_enabled{};
native_invoker::Ped g_infinite_focus_ped{};
ULONGLONG g_infinite_focus_last_apply{};
std::atomic<bool> g_reference_infinite_ammo_enabled{};
native_invoker::Ped g_reference_infinite_ammo_ped{};
ULONGLONG g_reference_infinite_ammo_last_apply{};
std::atomic<bool> g_keep_vitals_enabled{};
ULONGLONG g_keep_vitals_last_apply{};
std::atomic<bool> g_drunk_effect_enabled{};
native_invoker::Ped g_drunk_effect_ped{};
std::atomic<bool> g_first_person_enabled{};
constexpr auto kPlayerPolicyCount = 2;
std::array<std::atomic<bool>, kPlayerPolicyCount> g_player_policy_enabled{};
std::array<native_invoker::Ped, kPlayerPolicyCount> g_player_policy_peds{};
std::array<ULONGLONG, kPlayerPolicyCount> g_player_policy_last_apply{};
std::atomic<bool> g_infinite_stamina_enabled{};
native_invoker::Ped g_infinite_stamina_ped{};
ULONGLONG g_infinite_stamina_last_apply{};
std::atomic<bool> g_infinite_fuel_enabled{};
std::uint64_t g_vehicle_fuel_frame{};
std::atomic<bool> g_auto_upright_enabled{};
std::uint64_t g_vehicle_auto_upright_frame{};
std::atomic<bool> g_never_wanted_enabled{};
std::atomic<bool> g_never_wanted_pending{};
ULONGLONG g_never_wanted_last_apply{};
std::atomic<bool> g_cleanup_complete{};
bool g_stopping{};

struct PlayerModifiers {
    native_invoker::Ped ped{};
    std::optional<float> depletion;
    std::optional<float> recharge;
    std::optional<float> original_depletion;
    std::optional<float> original_recharge;
};

PlayerModifiers g_modifiers;

// Script thread only.
struct FocusDepletion {
    std::optional<float> multiplier;
    native_invoker::Ped ped{};
    ULONGLONG last_apply{};
};

FocusDepletion g_focus_depletion;

struct WeaponAcquisition {
    native_invoker::Ped ped;
    std::uint32_t weapon;
    std::uint32_t ammo_quantity;
    bool already_owned;
    ULONGLONG deadline;
};

std::optional<WeaponAcquisition> g_weapon_acquisition;
std::atomic<bool> g_weapon_acquisition_pending{};

bool handlers_available(std::initializer_list<std::uint64_t> hashes) noexcept {
    return native_invoker::ready() && std::all_of(hashes.begin(), hashes.end(), [](auto hash) {
        return native_invoker::find_handler(hash) != nullptr;
    });
}

std::uint64_t player_policy_hash(PlayerPolicy policy) noexcept {
    switch (policy) {
    case PlayerPolicy::EveryoneIgnore: return kSetEveryoneIgnorePlayer;
    case PlayerPolicy::PoliceIgnore: return kSetPoliceIgnorePlayer;
    }
    return 0;
}

void apply_player_policies() noexcept {
    if (g_stopping) return;
    const bool any_enabled = std::any_of(g_player_policy_enabled.begin(), g_player_policy_enabled.end(),
        [](const auto& enabled) { return enabled.load(std::memory_order_acquire); });
    const bool any_tracked = std::any_of(g_player_policy_peds.begin(), g_player_policy_peds.end(),
        [](const auto& ped) { return ped.IsValid(); });
    if (!any_enabled && !any_tracked) return;
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    const auto now = GetTickCount64();
    for (std::size_t i = 0; i < kPlayerPolicyCount; ++i) {
        const auto policy = static_cast<PlayerPolicy>(i);
        const auto hash = player_policy_hash(policy);
        auto& tracked = g_player_policy_peds[i];
        const bool enabled = g_player_policy_enabled[i].load(std::memory_order_acquire);
        if (tracked.IsValid() && (!(tracked == ped) || !enabled)) {
            if (native_invoker::invoke<bool>(kDoesEntityExist, tracked))
                native_invoker::invoke<void>(hash, tracked, false);
            tracked = {};
            g_player_policy_last_apply[i] = 0;
        }
        if (!enabled || !ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) continue;
        if (!(tracked == ped) || !g_player_policy_last_apply[i] || now - g_player_policy_last_apply[i] >= 750) {
            native_invoker::invoke<void>(hash, ped, true);
            tracked = ped;
            g_player_policy_last_apply[i] = now;
        }
    }
}

// 0xABF64623D443A26C(ped, &array) does not fill a buffer: `array` is one reference to a game-managed
// script array. The Native (worker 0x02145B10) allocates the array into it when it is null and
// returns the count; the members are 16-byte handles (layout and copying: group_members.hpp).
// The allocation goes through the script heap of the current domain (RVA 0x0068F130 with the heap
// from TLS+0x1470, read at 0x051A4311..0x051A434D), which is null in our UpdateAll hook where no
// domain is selected: the first version faulted there, unwound out of the Native's own recursive
// mutex (acquired at the start of the Native, released after the worker returns) and froze the
// game. So it runs only inside script_call::invoke_scope (story domain + VM lock, no script
// thread), the handles are copied out before the lock is released, a fault disables it for the
// session, and the companion list is cached and refreshed at most every 500 ms.
static_assert(sizeof(native_invoker::Entity) == 16);
using GroupRoster = group_members::Roster<native_invoker::Entity, native_invoker::Ped, kMaxGroupMembers>;
GroupRoster g_group_roster;
bool g_group_unavailable_logged = false;

bool read_game_memory(std::uintptr_t address, void* out, std::size_t size) noexcept {
    return game_memory::read(address, out, size);
}

// One scope: the Native and the copy of the handles, nothing else. Runs under the VM lock.
group_members::Fetch fetch_group_members(native_invoker::Ped ped, native_invoker::Entity (&members)[kMaxGroupMembers],
                                         std::int32_t& count) noexcept {
    struct Probe {
        native_invoker::Ped ped;
        native_invoker::Entity* members;
        std::int32_t count;
        bool ran;
        bool faulted;
    } probe{ped, members, 0, false, false};
    auto body = [&probe]() noexcept -> bool {
        if (!native_invoker::find_handler(kGetGroupMembers)) return true;
        probe.ran = true;
        std::uintptr_t array = 0;
        const auto reported = native_invoker::invoke<std::int32_t>(kGetGroupMembers, probe.ped, &array);
        // The invoker guards the call itself and reports a fault only through this.
        if (native_invoker::last_call_fault() != 0) { probe.faulted = true; return false; }
        probe.count = group_members::copy_members<native_invoker::Entity>(read_game_memory, array, reported,
                                                                          probe.members, kMaxGroupMembers);
        return true;
    };
    const auto result = script_call::invoke_scope("Drunk", body);
    if (result == script_call::Result::BodyFaulted || (result == script_call::Result::Ok && probe.faulted))
        return group_members::Fetch::Faulted;
    if (result != script_call::Result::Ok || !probe.ran) return group_members::Fetch::Failed;
    count = probe.count;
    return group_members::Fetch::Ok;
}

// The companions of `ped`, from the cache (refreshed at most every 500 ms, at once for another ped or
// when `force`). 0 when the list is unavailable: the effect then applies to the player only.
std::int32_t read_group_members(native_invoker::Ped ped, native_invoker::Entity (&members)[kMaxGroupMembers],
                                bool force) noexcept {
    group_members::Event event{};
    if (carried::get(Carried::GroupListFaulted)) g_group_roster.kill();
    const auto count = g_group_roster.get(ped, GetTickCount64(), force,
        [ped](auto& list, std::int32_t& n) noexcept { return fetch_group_members(ped, list, n); }, members, event);
    if (event == group_members::Event::BecameDead) {
        carried::set(Carried::GroupListFaulted);
        gta6master_log::write("Drunk: the companion list Native faulted inside the script scope. It will not be called "
                              "again this session; Drunk now applies to the player only.");
    } else if (event == group_members::Event::Failed && !g_group_unavailable_logged) {
        g_group_unavailable_logged = true;
        gta6master_log::write("Drunk: the companion list is unavailable (the script scope was refused, see the "
                              "script_call line before this). Drunk applies to the player only; retrying every 10 s.");
    }
    return count;
}

// The ped and its companions. `prepare` is the game's one-time enable call. Returns the number of
// companions it was applied to.
std::int32_t drunk_apply(native_invoker::Ped ped, bool prepare, bool force_roster = false) noexcept {
    native_invoker::Entity members[kMaxGroupMembers]{};
    const auto count = read_group_members(ped, members, force_roster || prepare);
    if (prepare) native_invoker::invoke<void>(kDrunkPrepare, ped, 1.0f, 1.0f);
    native_invoker::invoke<void>(kSetPedDrunkness, ped, true, 1.0f);
    std::int32_t applied = 0;
    for (std::int32_t i = 0; i < count; ++i) {
        if (!members[i].IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, members[i])) continue;
        if (prepare) native_invoker::invoke<void>(kDrunkPrepare, members[i], 1.0f, 1.0f);
        native_invoker::invoke<void>(kSetPedDrunkness, members[i], true, 1.0f);
        ++applied;
    }
    return applied;
}

// Clears the effect on the ped and on the companions it was applied to (the cached list: no Native
// that allocates runs here, also not at shutdown).
void drunk_clear(native_invoker::Ped ped) noexcept {
    native_invoker::Entity members[kMaxGroupMembers]{};
    const auto count = g_group_roster.peek(ped, members);
    native_invoker::invoke<void>(kClearDrunk, ped);
    for (std::int32_t i = 0; i < count; ++i)
        if (members[i].IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, members[i]))
            native_invoker::invoke<void>(kClearDrunk, members[i]);
}

struct CatalogWeapon {
    std::uint32_t key;
    const char* name;
    int category;
};
constexpr CatalogWeapon kCatalogWeapons[]{
#include "weapon_catalog.inc"
};
constexpr int kExplosiveCategory = 9;

std::uint32_t acquired_ammo(std::uint32_t weapon) noexcept {
    const bool explosive = std::any_of(std::begin(kCatalogWeapons), std::end(kCatalogWeapons),
        [weapon](const auto& entry) { return entry.key == weapon && entry.category == kExplosiveCategory; });
    return explosive ? 99u : 999u;
}

bool owns_weapon(native_invoker::Ped ped, std::uint32_t weapon) noexcept {
    return native_invoker::invoke<bool>(kHasPedGotWeapon, ped, weapon, std::int32_t{0}, false);
}

bool read_current_weapon(native_invoker::Ped ped, std::uint32_t& weapon) noexcept;

// Enable: slot 0 then slot 1. Disable: slot 1 then slot 0.
void focus_apply(native_invoker::Ped ped, bool on) noexcept {
    if (on) {
        native_invoker::invoke<void>(kSetFocusSlot, ped, std::int32_t{0}, true);
        native_invoker::invoke<void>(kSetFocusSlot, ped, std::int32_t{1}, true);
    } else {
        native_invoker::invoke<void>(kSetFocusSlot, ped, std::int32_t{1}, false);
        native_invoker::invoke<void>(kSetFocusSlot, ped, std::int32_t{0}, false);
    }
}

// If the held weapon's ammo is below its clip size, raises it to the clip size (the game's own
// step before it sets the infinite-ammo flag).
void ammo_clip_top_up(native_invoker::Ped ped) noexcept {
    std::uint32_t weapon = 0;
    if (!read_current_weapon(ped, weapon) || weapon == 0) return;
    const auto ammo_item = native_invoker::invoke<std::uint32_t>(kGetWeaponAmmoItem, ped, weapon);
    if (ammo_item == 0) return;
    const auto clip = native_invoker::invoke<std::int32_t>(kGetMaxAmmoInClip, ped, weapon);
    const auto have = native_invoker::invoke<std::int32_t>(kGetPedAmmoByType, ped, ammo_item);
    if (have < clip) native_invoker::invoke<void>(kSetPedAmmoByType, ped, ammo_item, clip, kCheatAmmoTag);
}

bool read_current_weapon(native_invoker::Ped ped, std::uint32_t& weapon) noexcept {
    weapon = 0;
    return native_invoker::invoke<bool>(kGetCurrentPedWeapon, ped, &weapon, std::int32_t{0}, false);
}

void select_weapon(native_invoker::Ped ped, std::uint32_t weapon) noexcept {
    native_invoker::invoke<void>(kSetCurrentPedWeapon, ped, weapon, true,
        std::int32_t{0}, false, false, std::int32_t{4});
}

// Matches the raw weapon request passed by the Scarlett caller at RVA 0x0333C65C8.
struct alignas(16) WeaponInventoryRequest {
    std::uint8_t reserved[0x28]{};
    std::uint64_t inventory_slot_override{0x100000001ULL};
    std::uint8_t context[0x34]{};
    std::uint32_t weapon{};
    std::uint32_t source_context{};
    std::uint32_t source_inventory{};
    std::uint32_t reason{0xE5191663};
    std::uint32_t ammo_quantity{};
    std::uint32_t slot_key{0xA1212100};
    std::uint32_t reserved_after_slot{};
    std::uint8_t flags[8]{};
};
static_assert(offsetof(WeaponInventoryRequest, weapon) == 0x64);
static_assert(offsetof(WeaponInventoryRequest, reason) == 0x70);
static_assert(offsetof(WeaponInventoryRequest, flags) == 0x80);
static_assert(sizeof(WeaponInventoryRequest) == 0x90);

bool submit_weapon_acquisition(native_invoker::Ped ped, std::uint32_t weapon,
    std::uint32_t ammo_quantity) noexcept {
    const auto base = native_invoker::game_image_base();
    std::uint32_t invalid{};
    if (!base || process_memory::read(base + 0x0AB3CD80,
            {reinterpret_cast<char*>(&invalid), sizeof(invalid)})) return false;

    WeaponInventoryRequest request;
    request.weapon = weapon;
    request.ammo_quantity = ammo_quantity;
    // Empty callback storage. The game owns the transaction and can finish it after unload.
    alignas(16) std::uint64_t callback[13]{};
    auto transaction = invalid;
    bool submitted = false;
    fault_guard::guarded([&] { submitted = [&]() -> bool {
        if (!ped.Low) return false;
        const auto resolve_ped = reinterpret_cast<void* (*)(const native_invoker::Ped*)>(base + 0x0526E340);
        const auto get_inventory = reinterpret_cast<void* (*)(std::uint32_t)>(base + 0x004DD470);
        const auto entity = reinterpret_cast<std::uintptr_t>(resolve_ped(&ped));
        std::uint32_t entity_id{};
        if (!entity || process_memory::read(entity + 0x9C,
                {reinterpret_cast<char*>(&entity_id), sizeof(entity_id)})) return false;
        const auto inventory = reinterpret_cast<std::uintptr_t>(get_inventory(entity_id));
        if (!inventory) return false;
        const auto submit = reinterpret_cast<void (*)(void*, std::uint32_t*, WeaponInventoryRequest*, void*)>(
            base + 0x02EE4C60);
        submit(reinterpret_cast<void*>(inventory + 0x190), &transaction, &request, callback);
        return transaction != invalid;
    }(); });
    return submitted;
}

void tick_weapon_acquisition() {
    if (!g_weapon_acquisition) return;
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    const auto& pending = *g_weapon_acquisition;
    Text result;
    if (ped != pending.ped || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        result = Text::WeaponAcquisitionPlayerChanged;
    } else if (!pending.already_owned && owns_weapon(ped, pending.weapon)) {
        result = Text::WeaponAcquired;
    } else if (GetTickCount64() >= pending.deadline) {
        result = pending.already_owned ? Text::WeaponAmmoQuantityUnconfirmed :
            Text::WeaponAcquisitionUnconfirmed;
    } else {
        return;
    }
    gta6master_log::write("Weapon inventory request finished. weapon=" + std::to_string(pending.weapon) +
        ", ammo requested=" + std::to_string(pending.ammo_quantity) +
        ", already owned=" + (pending.already_owned ? "yes" : "no") +
        ", status=" + i18n::utf8(result));
    report_status(result);
    g_weapon_acquisition.reset();
    g_weapon_acquisition_pending.store(false, std::memory_order_release);
}

void restore_player_modifiers() {
    const auto ped = g_modifiers.ped;
    if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        if (g_modifiers.original_depletion) {
            native_invoker::invoke<void>(kSetStaminaDepletion, ped, *g_modifiers.original_depletion);
        }
        if (g_modifiers.original_recharge) {
            native_invoker::invoke<void>(kSetStaminaRecharge, ped, *g_modifiers.original_recharge);
        }
    }
    g_modifiers.original_depletion.reset();
    g_modifiers.original_recharge.reset();
}

void apply_focus_depletion(native_invoker::Ped ped) {
    // The game reads a drain multiplier of 0 as normal drain, so send a tiny one instead.
    float values[3]{-1.0f, (std::max)(*g_focus_depletion.multiplier, 0.001f), -1.0f};
    for (const std::int32_t slot : {0, 1})
        native_invoker::invoke<void>(kSetFocusMultipliers, ped, slot, &values[0]);
    g_focus_depletion.ped = ped;
    g_focus_depletion.last_apply = GetTickCount64();
}

void restore_focus_depletion() {
    const auto ped = g_focus_depletion.ped;
    if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        for (const std::int32_t slot : {0, 1})
            native_invoker::invoke<void>(kResetFocusMultiplier, ped, slot, std::int32_t{1});
    }
    g_focus_depletion.ped = {};
    g_focus_depletion.last_apply = 0;
}

void update_health(std::optional<PlayerHealth> health) {
    std::lock_guard lock(g_health_mutex);
    g_health = health;
    g_health_updated_at = GetTickCount64();
}

void update_wanted_level(std::optional<int> level, std::optional<int> maximum = std::nullopt) {
    std::lock_guard lock(g_wanted_level_mutex);
    g_wanted_level = level;
    g_max_wanted_level = maximum;
    g_wanted_level_updated_at = GetTickCount64();
}

// The maximum to put back when Never wanted goes off: the one saved when it went on, else the game's cap.
std::int32_t never_wanted_restore_max() noexcept {
    const int saved = g_never_wanted_saved_max.exchange(-1, std::memory_order_acq_rel);
    return static_cast<std::int32_t>(saved >= 1 && saved <= kGameMaxWantedLevel ? saved : kGameMaxWantedLevel);
}

bool invincibility_handlers_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kDoesEntityExist) &&
        native_invoker::find_handler(kGetEntityProofs) &&
        native_invoker::find_handler(kSetEntityProofs) &&
        native_invoker::find_handler(kGetEntityCanBeDamaged) &&
        native_invoker::find_handler(kSetEntityCanBeDamaged) &&
        native_invoker::find_handler(kSetEntityInvincible);
}

void restore_invincibility(native_invoker::Ped ped) noexcept {
    if (!g_invincibility_baseline.valid || !(ped == g_invincibility_ped)) return;
    if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        native_invoker::invoke<void>(kSetEntityProofs, ped,
            static_cast<std::int32_t>(g_invincibility_baseline.proofs), false);
        native_invoker::invoke<void>(kSetEntityCanBeDamaged, ped, g_invincibility_baseline.can_be_damaged);
        native_invoker::invoke<void>(kSetEntityInvincible, ped, false);
    }
    g_invincibility_baseline = {};
    g_invincibility_ped = {};
    g_invincibility_last_apply = 0;
}

bool apply_invincibility(native_invoker::Ped ped) noexcept {
    if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return false;
    if (g_invincibility_baseline.valid && !(ped == g_invincibility_ped))
        restore_invincibility(g_invincibility_ped);
    if (!g_invincibility_baseline.valid || !(ped == g_invincibility_ped)) {
        g_invincibility_baseline.proofs = native_invoker::invoke<std::uint32_t>(kGetEntityProofs, ped);
        g_invincibility_baseline.can_be_damaged =
            native_invoker::invoke<bool>(kGetEntityCanBeDamaged, ped);
        g_invincibility_baseline.valid = true;
        g_invincibility_ped = ped;
        native_invoker::invoke<void>(kSetEntityProofs, ped, std::int32_t{0xFF}, false);
        native_invoker::invoke<void>(kSetEntityCanBeDamaged, ped, false);
    }
    native_invoker::invoke<void>(kSetEntityInvincible, ped, true);
    g_invincibility_last_apply = GetTickCount64();
    return true;
}

bool queue_player_action(const char* name, Text queued_status,
                         std::function<Text(native_invoker::Ped)> action) {
    if (!native_invoker::ready() || !native_invoker::find_handler(kGetPlayerPed)) {
        g_status.store(Text::PlayerHandlersUnavailable, std::memory_order_release);
        return false;
    }
    return queue_action(queued_status, [name, action = std::move(action)]() mutable {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(
            kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid()) {
            gta6master_log::write(std::string(name) + " failed: GET_PLAYER_PED(0) returned an invalid GUID.");
            return Text::LocalPlayerNotReady;
        }

        const auto result = action(ped);
        char message[192]{};
        sprintf_s(message, "%s finished on the game script thread for player 0, Ped GUID.high=0x%016llX GUID.low=0x%016llX",
            name, static_cast<unsigned long long>(ped.High),
            static_cast<unsigned long long>(ped.Low));
        gta6master_log::write(message);
        return result;
    });
}

bool queue_vehicle_action(Text queued_status, std::function<Text(native_invoker::Entity)> action) {
    return queue_player_action("Vehicle action", queued_status, [action = std::move(action)](auto ped) {
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
        if (!vehicle.IsValid()) return Text::VehicleRequired;
        return action(vehicle);
    });
}

native_invoker::Entity current_target(native_invoker::Ped ped) {
    const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
    return vehicle.IsValid() ? vehicle : native_invoker::Entity{ped};
}

} // namespace

bool queue_busy() noexcept {
    return vehicle_spawn::busy() || player_progress::cash_busy() ||
        trainer_features::teleport_busy() || g_player_action_pending.load(std::memory_order_acquire);
}

bool queue_action(Text queued_status, std::function<Text()> action) {
    if (vehicle_spawn::busy()) {
        g_status.store(Text::SpawnBusy);
        return false;
    }
    if (player_progress::cash_busy()) {
        g_status.store(Text::CashTransactionPending);
        return false;
    }
    if (trainer_features::teleport_busy()) {
        g_status.store(Text::TeleportBusy);
        return false;
    }
    if (!native_invoker::ready()) {
        g_status.store(Text::ActionQueueUnavailable, std::memory_order_release);
        return false;
    }
    if (g_player_action_pending.exchange(true, std::memory_order_acq_rel)) {
        g_status.store(Text::PlayerActionAlreadyQueued, std::memory_order_release);
        return false;
    }
    g_status.store(queued_status, std::memory_order_release);
    if (!native_invoker::queue([action = std::move(action)] {
        try {
            const auto result = action();
            g_status.store(result, std::memory_order_release);
            gta6master_log::write(i18n::utf8(result));
        } catch (...) {
            g_status.store(Text::ActionFailed, std::memory_order_release);
        }
        g_player_action_pending.store(false, std::memory_order_release);
    })) {
        g_player_action_pending.store(false, std::memory_order_release);
        g_status.store(Text::ActionQueueUnavailable, std::memory_order_release);
        return false;
    }
    return true;
}

// Game script thread only.
void tick_auto_waypoint() {
    if (g_auto_waypoint_reset_requested.exchange(false, std::memory_order_acq_rel)) {
        g_auto_waypoint_last_check = 0;
        g_auto_waypoint_last_target.reset();
        g_auto_waypoint_attempt.reset();
    }
    if (!g_auto_waypoint_enabled.load(std::memory_order_acquire) || !waypoint_teleport_available() ||
        trainer_features::teleport_busy() || g_player_action_pending.load(std::memory_order_acquire)) return;
    const auto now = GetTickCount64();

    // The queued teleport has finished (or never started): keep the marker, or plan a retry.
    if (g_auto_waypoint_attempt && g_auto_waypoint_attempt->waiting) {
        auto& attempt = *g_auto_waypoint_attempt;
        attempt.waiting = false;
        const bool started = trainer_features::teleport_finish_count() != attempt.finish_count;
        const auto result = trainer_features::last_teleport_result();
        const bool retry = !started || result == Text::TeleportTimedOut;
        char details[256];
        if (!retry) {
            g_auto_waypoint_last_target = attempt.target;
            g_auto_waypoint_attempt.reset();
        } else if (attempt.attempts >= kAutoWaypointAttempts) {
            std::snprintf(details, sizeof(details),
                "Auto waypoint: giving up on the marker at (%.2f, %.2f) after %u attempts (last: %s).",
                attempt.target.x, attempt.target.y, attempt.attempts,
                started ? i18n::utf8(result) : "teleport did not start");
            gta6master_log::write(details);
            g_auto_waypoint_last_target = attempt.target;
            g_auto_waypoint_attempt.reset();
        } else {
            attempt.retry_at = now + kAutoWaypointRetryDelay;
            std::snprintf(details, sizeof(details),
                "Auto waypoint: teleport to (%.2f, %.2f) did not arrive (%s); retrying (attempt %u of %u).",
                attempt.target.x, attempt.target.y,
                started ? i18n::utf8(result) : "teleport did not start",
                attempt.attempts + 1, kAutoWaypointAttempts);
            gta6master_log::write(details);
        }
    }

    if (g_auto_waypoint_last_check && now - g_auto_waypoint_last_check < 100) return;
    g_auto_waypoint_last_check = now;
    if (!native_invoker::invoke<bool>(kIsWaypointActive)) {
        g_auto_waypoint_attempt.reset();
        return;
    }
    const auto waypoint = native_invoker::invoke<NativeVector3>(kGetWaypointCoords);
    if (!std::isfinite(waypoint.x) || !std::isfinite(waypoint.y) || !std::isfinite(waypoint.z) ||
        (waypoint.x == 0.0f && waypoint.y == 0.0f)) return;
    const Position target{waypoint.x, waypoint.y, waypoint.z};
    const auto moved_from = [&target](const Position& other) {
        return std::hypot(target.x - other.x, target.y - other.y) >= 2.0f;
    };
    // A new marker replaces a pending retry.
    if (g_auto_waypoint_attempt && moved_from(g_auto_waypoint_attempt->target)) g_auto_waypoint_attempt.reset();
    const bool retrying = g_auto_waypoint_attempt.has_value();
    if (retrying) {
        if (now < g_auto_waypoint_attempt->retry_at) return;
    } else if (g_auto_waypoint_last_target && !moved_from(*g_auto_waypoint_last_target)) {
        return;
    }

    // The game can report a shifted marker when the player walks into a building at the waypoint.
    // Treat a marker near the player as already reached; teleporting again would throw the player
    // back out (to the street or roof) in a loop.
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    const auto player = ped.IsValid() ?
        native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true) : NativeVector3{};
    const bool player_known = ped.IsValid() && std::isfinite(player.x) && std::isfinite(player.y);
    const float distance = player_known ? std::hypot(target.x - player.x, target.y - player.y) : -1.0f;
    const bool arrived = player_known && distance < kAutoWaypointArrivedRadius;
    if (!retrying) {
        char details[256];
        std::snprintf(details, sizeof(details),
            "Auto waypoint: marker at (%.2f, %.2f, %.2f), previous %s(%.2f, %.2f), player %.1f m away; %s.",
            target.x, target.y, target.z, g_auto_waypoint_last_target ? "" : "none ",
            g_auto_waypoint_last_target ? g_auto_waypoint_last_target->x : 0.0f,
            g_auto_waypoint_last_target ? g_auto_waypoint_last_target->y : 0.0f, distance,
            arrived ? "player is already there, not teleporting" : "teleporting");
        gta6master_log::write(details);
    }
    if (arrived) {
        g_auto_waypoint_last_target = target;
        g_auto_waypoint_attempt.reset();
        return;
    }
    const auto finish_count = trainer_features::teleport_finish_count();
    if (!teleport_to_waypoint()) return; // Not queued; the next check tries again.
    if (!g_auto_waypoint_attempt) g_auto_waypoint_attempt = AutoWaypointAttempt{target};
    g_auto_waypoint_attempt->finish_count = finish_count;
    ++g_auto_waypoint_attempt->attempts;
    g_auto_waypoint_attempt->waiting = true;
}

void tick() {
    world_features::tick();
    vehicle_spawn::tick();
    player_progress::tick();
    fitness_features::tick();
    cheat_features::tick();
    builtin_cheats::tick();
    ride_skip::tick();
    scooter_bros::tick();
    watercraft::tick();
    scooter_delivery::tick();
    bret_pickup::tick();
    bret_lucia::tick();
    mission_save::tick();
    tool_unlocks::tick();
    pns_unlocks::tick();
    loadout_anywhere::tick();
    trainer_features::tick();
    tick_auto_waypoint();
    tick_weapon_acquisition();
    apply_player_policies();
    if (g_infinite_fuel_enabled.load(std::memory_order_acquire) && ++g_vehicle_fuel_frame % 30 == 0 &&
        native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kGetVehiclePedIsIn) &&
        native_invoker::find_handler(kDoesEntityExist) && native_invoker::find_handler(kReferenceVehicleFuelValue)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto vehicle = ped.IsValid() ?
            native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false) : native_invoker::Entity{};
        if (vehicle.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, vehicle))
            native_invoker::invoke<void>(kReferenceVehicleFuelValue, vehicle, 1.0f);
    }
    if (g_auto_upright_enabled.load(std::memory_order_acquire) &&
        ++g_vehicle_auto_upright_frame % 30 == 0 &&
        native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kGetVehiclePedIsIn) &&
        native_invoker::find_handler(kDoesEntityExist) && native_invoker::find_handler(kIsEntityUpsideDown) &&
        native_invoker::find_handler(kSetVehicleOnGroundProperly)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto vehicle = ped.IsValid() ?
            native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false) : native_invoker::Entity{};
        if (vehicle.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, vehicle) &&
            native_invoker::invoke<bool>(kIsEntityUpsideDown, vehicle))
            native_invoker::invoke<bool>(kSetVehicleOnGroundProperly, vehicle, true, std::int32_t{0}, false);
    }
    // Drunk is re-asserted every tick on the current ped and its companions, as the game does.
    if (!g_stopping && g_drunk_effect_enabled.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const bool ped_ok = ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped);
        if (g_drunk_effect_ped.IsValid() && !(ped_ok && ped == g_drunk_effect_ped)) {
            if (native_invoker::invoke<bool>(kDoesEntityExist, g_drunk_effect_ped)) drunk_clear(g_drunk_effect_ped);
            g_drunk_effect_ped = {};
        }
        if (ped_ok) {
            drunk_apply(ped, !(ped == g_drunk_effect_ped));
            g_drunk_effect_ped = ped;
        }
    }
    if (!g_stopping && g_invincibility_enabled.load(std::memory_order_acquire) &&
        !g_invincibility_request_pending.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto now = GetTickCount64();
        if (!ped.IsValid()) {
            if (g_invincibility_baseline.valid) restore_invincibility(g_invincibility_ped);
        } else {
            if (!(ped == g_invincibility_ped) || now - g_invincibility_last_apply >= 1000) {
                const bool new_ped = !(ped == g_invincibility_ped);
                if (apply_invincibility(ped) && new_ped)
                    gta6master_log::write("Invincibility applied to the current player entity.");
            }
            // The invincibility flags do not cover every kind of damage, so health
            // is also refilled each frame while invincibility is on.
            if (health_available()) {
                const auto maximum = native_invoker::invoke<std::int32_t>(kGetEntityMaxHealth, ped, false);
                const auto current = native_invoker::invoke<std::int32_t>(kGetEntityHealth, ped);
                if (maximum > 0 && current < maximum)
                    native_invoker::invoke<void>(kSetEntityHealth, ped, maximum,
                        native_invoker::Entity{}, false, std::int32_t{0});
            }
        }
    }
    if (!g_stopping && g_infinite_stamina_enabled.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto now = GetTickCount64();
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            g_infinite_stamina_ped = {};
        } else if (!(ped == g_infinite_stamina_ped) || now - g_infinite_stamina_last_apply >= 750) {
            const auto maximum = native_invoker::invoke<float>(kGetMaxStamina, ped);
            if (std::isfinite(maximum) && maximum > 0.0f)
                native_invoker::invoke<void>(kRestorePedStamina, ped, maximum);
            g_infinite_stamina_ped = ped;
            g_infinite_stamina_last_apply = now;
        }
    }
    if (!g_stopping && g_never_wanted_enabled.load(std::memory_order_acquire) &&
        (!g_never_wanted_last_apply || GetTickCount64() - g_never_wanted_last_apply >= 750)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            native_invoker::invoke<void>(kSetMaxWantedLevel, std::int32_t{0});
            if (native_invoker::invoke<std::int32_t>(kGetPlayerWantedLevel, ped) > 0)
                native_invoker::invoke<void>(kSetPlayerWantedLevel, ped, std::int32_t{0});
        }
        g_never_wanted_last_apply = GetTickCount64();
    }
    if (!g_stopping && g_infinite_ammo_enabled.load(std::memory_order_acquire)) {
        const auto current_ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto now = GetTickCount64();
        if (!current_ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, current_ped)) {
            if (g_infinite_ammo_ped.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_ammo_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, g_infinite_ammo_ped, false);
            g_infinite_ammo_ped = {};
        } else if (!(current_ped == g_infinite_ammo_ped) || now - g_infinite_ammo_last_apply >= 750) {
            if (g_infinite_ammo_ped.IsValid() && !(current_ped == g_infinite_ammo_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_ammo_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, g_infinite_ammo_ped, false);
            if (!(current_ped == g_infinite_ammo_ped)) ammo_clip_top_up(current_ped);
            native_invoker::invoke<void>(kSetInfiniteAmmo, current_ped, true);
            g_infinite_ammo_ped = current_ped;
            g_infinite_ammo_last_apply = now;
        }
    }
    if (!g_stopping && g_infinite_focus_enabled.load(std::memory_order_acquire)) {
        const auto current_ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto now = GetTickCount64();
        if (!current_ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, current_ped)) {
            if (g_infinite_focus_ped.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_focus_ped))
                focus_apply(g_infinite_focus_ped, false);
            g_infinite_focus_ped = {};
        } else if (!(current_ped == g_infinite_focus_ped) || now - g_infinite_focus_last_apply >= 750) {
            if (g_infinite_focus_ped.IsValid() && !(current_ped == g_infinite_focus_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_focus_ped))
                focus_apply(g_infinite_focus_ped, false);
            focus_apply(current_ped, true);
            g_infinite_focus_ped = current_ped;
            g_infinite_focus_last_apply = now;
        }
    }
    if (!g_stopping && g_focus_depletion.multiplier) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            restore_focus_depletion();
        } else if (!(ped == g_focus_depletion.ped)) {
            restore_focus_depletion();
            apply_focus_depletion(ped);
        } else if (GetTickCount64() - g_focus_depletion.last_apply >= 750) {
            // The game and its scripts reset the multiplier.
            apply_focus_depletion(ped);
        }
    }
    if (!g_stopping && g_reference_infinite_ammo_enabled.load(std::memory_order_acquire)) {
        const auto current_ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto now = GetTickCount64();
        if (!current_ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, current_ped)) {
            if (g_reference_infinite_ammo_ped.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_reference_infinite_ammo_ped))
                native_invoker::invoke<void>(kReferenceInfiniteAmmo, g_reference_infinite_ammo_ped, false);
            g_reference_infinite_ammo_ped = {};
        } else if (!(current_ped == g_reference_infinite_ammo_ped) ||
            now - g_reference_infinite_ammo_last_apply >= 750) {
            if (g_reference_infinite_ammo_ped.IsValid() && !(current_ped == g_reference_infinite_ammo_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_reference_infinite_ammo_ped))
                native_invoker::invoke<void>(kReferenceInfiniteAmmo, g_reference_infinite_ammo_ped, false);
            if (!(current_ped == g_reference_infinite_ammo_ped)) ammo_clip_top_up(current_ped);
            native_invoker::invoke<void>(kReferenceInfiniteAmmo, current_ped, true);
            g_reference_infinite_ammo_ped = current_ped;
            g_reference_infinite_ammo_last_apply = now;
        }
    }
    if (!g_stopping && g_keep_vitals_enabled.load(std::memory_order_acquire) &&
        (!g_keep_vitals_last_apply || GetTickCount64() - g_keep_vitals_last_apply >= 750)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            for (std::int32_t index = 0; index < 6; ++index) {
                const auto maximum = native_invoker::invoke<float>(kGetPedVitalMax, ped, index);
                const auto current = native_invoker::invoke<float>(kGetPedVital, ped, index);
                if (std::isfinite(maximum) && maximum > 0.0f && std::isfinite(current) && current < maximum)
                    native_invoker::invoke<void>(kSetPedVital, ped, maximum, index);
            }
        }
        g_keep_vitals_last_apply = GetTickCount64();
    }
    if (g_stopping || (!g_modifiers.depletion && !g_modifiers.original_depletion)) return;
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    if (!(ped == g_modifiers.ped)) {
        restore_player_modifiers();
        g_modifiers.ped = ped;
    }
    if (!ped.IsValid()) return;
    if (g_modifiers.depletion) {
        if (!g_modifiers.original_depletion) {
            const auto maximum = native_invoker::invoke<float>(kGetMaxStamina, ped);
            if (!std::isfinite(maximum) || maximum <= 0) return;
            const auto depletion = native_invoker::invoke<float>(kGetStaminaDepletion, ped);
            const auto recharge = native_invoker::invoke<float>(kGetStaminaRecharge, ped);
            if (!std::isfinite(depletion) || !std::isfinite(recharge) || depletion < 0 || recharge < 0) return;
            g_modifiers.original_depletion = depletion;
            g_modifiers.original_recharge = recharge;
        }
        native_invoker::invoke<void>(kSetStaminaDepletion, ped, *g_modifiers.depletion);
        native_invoker::invoke<void>(kSetStaminaRecharge, ped, *g_modifiers.recharge);
    }
}

bool shutdown(unsigned long time_limit_ms) {
    if (!native_invoker::ready()) return true;
    if (!native_invoker::queue([] {
        g_stopping = true;
        g_auto_waypoint_enabled.store(false, std::memory_order_release);
        g_auto_waypoint_reset_requested.store(true, std::memory_order_release);
        for (std::size_t i = 0; i < kPlayerPolicyCount; ++i) {
            g_player_policy_enabled[i].store(false, std::memory_order_release);
            const auto ped = g_player_policy_peds[i];
            const auto hash = player_policy_hash(static_cast<PlayerPolicy>(i));
            if (ped.IsValid() && native_invoker::find_handler(kDoesEntityExist) &&
                native_invoker::find_handler(hash) && native_invoker::invoke<bool>(kDoesEntityExist, ped))
                native_invoker::invoke<void>(hash, ped, false);
            g_player_policy_peds[i] = {};
            g_player_policy_last_apply[i] = 0;
        }
        g_infinite_stamina_enabled.store(false, std::memory_order_release);
        g_infinite_stamina_ped = {};
        if (g_infinite_ammo_enabled.exchange(false, std::memory_order_acq_rel)) {
            const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
            if (ped.IsValid() && native_invoker::find_handler(kSetInfiniteAmmo))
                native_invoker::invoke<void>(kSetInfiniteAmmo, ped, false);
            if (g_infinite_ammo_ped.IsValid() && !(ped == g_infinite_ammo_ped) &&
                native_invoker::find_handler(kDoesEntityExist) && native_invoker::find_handler(kSetInfiniteAmmo) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_ammo_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, g_infinite_ammo_ped, false);
        }
        g_infinite_ammo_ped = {};
        if (g_infinite_focus_enabled.exchange(false, std::memory_order_acq_rel)) {
            const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
            if (native_invoker::find_handler(kSetFocusSlot) && native_invoker::find_handler(kDoesEntityExist)) {
                if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) focus_apply(ped, false);
                if (g_infinite_focus_ped.IsValid() && !(ped == g_infinite_focus_ped) &&
                    native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_focus_ped))
                    focus_apply(g_infinite_focus_ped, false);
            }
        }
        g_infinite_focus_ped = {};
        g_infinite_focus_last_apply = 0;
        g_reference_infinite_ammo_enabled.store(false, std::memory_order_release);
        if (g_reference_infinite_ammo_ped.IsValid() && native_invoker::find_handler(kDoesEntityExist) &&
            native_invoker::find_handler(kReferenceInfiniteAmmo) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_reference_infinite_ammo_ped))
            native_invoker::invoke<void>(kReferenceInfiniteAmmo, g_reference_infinite_ammo_ped, false);
        g_reference_infinite_ammo_ped = {};
        g_reference_infinite_ammo_last_apply = 0;
        g_keep_vitals_enabled.store(false, std::memory_order_release);
        g_keep_vitals_last_apply = 0;
        g_drunk_effect_enabled.store(false, std::memory_order_release);
        if (g_drunk_effect_ped.IsValid() && drunk_effect_available() &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_drunk_effect_ped))
            drunk_clear(g_drunk_effect_ped);
        g_drunk_effect_ped = {};
        if (g_first_person_enabled.exchange(false, std::memory_order_acq_rel) &&
            native_invoker::find_handler(kFirstPersonCameraMode))
            native_invoker::invoke<void>(kFirstPersonCameraMode, false);
        if (g_invincibility_enabled.exchange(false, std::memory_order_acq_rel) &&
            g_invincibility_baseline.valid)
            restore_invincibility(g_invincibility_ped);
        if (g_never_wanted_enabled.exchange(false, std::memory_order_acq_rel) &&
            native_invoker::find_handler(kSetMaxWantedLevel)) {
            const auto restored = never_wanted_restore_max();
            native_invoker::invoke<void>(kSetMaxWantedLevel, restored);
            gta6master_log::write("Never-wanted cleanup restored max wanted level to " + std::to_string(restored) + ".");
        }
        vehicle_spawn::shutdown();
        trainer_features::restore();
        player_progress::shutdown();
        fitness_features::shutdown();
        // builtin_cheats first: switching a slot cheat off needs the cheat manager that
        // cheat_features::shutdown() forgets.
        builtin_cheats::shutdown();
        cheat_features::shutdown();
        ride_skip::shutdown();
        scooter_bros::shutdown();
        watercraft::shutdown();
        scooter_delivery::shutdown();
        bret_pickup::shutdown();
        bret_lucia::shutdown();
        mission_save::shutdown();
        tool_unlocks::shutdown();
        pns_unlocks::shutdown();
        loadout_anywhere::shutdown();
        g_weapon_acquisition.reset();
        g_weapon_acquisition_pending.store(false, std::memory_order_release);
        restore_player_modifiers();
        g_focus_depletion.multiplier.reset();
        if (native_invoker::find_handler(kDoesEntityExist) &&
            native_invoker::find_handler(kResetFocusMultiplier))
            restore_focus_depletion();
        world_features::restore_temporary_settings();
        g_cleanup_complete.store(true, std::memory_order_release);
    })) return false;
    const auto deadline = GetTickCount64() + time_limit_ms;
    while (!g_cleanup_complete.load(std::memory_order_acquire) && GetTickCount64() < deadline) Sleep(10);
    return g_cleanup_complete.load(std::memory_order_acquire);
}

bool vehicle_controls_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleDirtLevel});
}

bool kill_vehicle_engine_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleEngineHealth});
}

bool kill_current_vehicle_engine() {
    if (!kill_vehicle_engine_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](auto vehicle) {
        native_invoker::invoke<void>(kSetVehicleEngineHealth, vehicle, 0.0f);
        return Text::ActionSent;
    });
}

bool break_vehicle_doors_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleDoorBroken});
}

bool break_current_vehicle_doors() {
    if (!break_vehicle_doors_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        for (std::int32_t door = 0; door < 6; ++door)
            native_invoker::invoke<void>(kSetVehicleDoorBroken, vehicle, door, false);
        return Text::ActionSent;
    });
}

bool clean_current_vehicle() {
    if (!vehicle_controls_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](auto vehicle) {
        native_invoker::invoke<void>(kSetVehicleDirtLevel, vehicle, 0.0f);
        return Text::VehicleActionSent;
    });
}

bool dirty_current_vehicle() {
    if (!vehicle_controls_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](auto vehicle) {
        native_invoker::invoke<void>(kSetVehicleDirtLevel, vehicle, 1.0f);
        return Text::VehicleActionSent;
    });
}

bool upright_current_vehicle() {
    if (!handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleOnGroundProperly})) return false;
    return queue_vehicle_action(Text::ActionQueued, [](auto vehicle) {
        const bool applied = native_invoker::invoke<bool>(kSetVehicleOnGroundProperly,
            vehicle, true, std::int32_t{0}, false);
        return applied ? Text::VehicleUprightApplied : Text::ActionFailed;
    });
}

bool auto_upright_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kDoesEntityExist,
        kIsEntityUpsideDown, kSetVehicleOnGroundProperly});
}

bool auto_upright_enabled() noexcept {
    return g_auto_upright_enabled.load(std::memory_order_acquire);
}

bool set_auto_upright_enabled(bool enabled) noexcept {
    if (enabled && !auto_upright_available()) return false;
    g_auto_upright_enabled.store(enabled, std::memory_order_release);
    return true;
}

bool location_controls_available() noexcept {
    return trainer_features::teleport_available() &&
        handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kGetEntityCoords, kGetEntityHeading, kSetCoordsAndHeading});
}

bool save_current_location(std::string name) {
    if (!location_controls_available()) return false;
    if (name.empty() || name.find_first_not_of(" \t") == std::string::npos) {
        g_status.store(Text::LocationNameRequired);
        return false;
    }
    return queue_player_action("Save location", Text::ActionQueued, [name = std::move(name)](auto ped) {
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
        const auto entity = vehicle.IsValid() ? vehicle : ped;
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, entity, true);
        const auto heading = native_invoker::invoke<float>(kGetEntityHeading, entity);
        return saved_locations::save({name, position.x, position.y, position.z, heading})
            ? Text::LocationSaved : Text::LocationFileFailed;
    });
}

bool teleport_to_location(saved_locations::Location location) {
    if (!location_controls_available()) return false;
    return queue_player_action("Teleport to saved location", Text::ActionQueued, [location](auto ped) {
        if (!std::isfinite(location.x) || !std::isfinite(location.y) || !std::isfinite(location.z) ||
            !std::isfinite(location.heading)) return Text::ActionFailed;
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
        const auto entity = vehicle.IsValid() ? vehicle : ped;
        return trainer_features::begin_teleport(ped, entity,
            {location.x, location.y, location.z}, location.heading, false);
    });
}

bool remove_saved_location(std::string name) {
    return queue_action(Text::ActionQueued, [name = std::move(name)] {
        return saved_locations::remove(name) ? Text::LocationRemoved : Text::LocationFileFailed;
    });
}

bool stamina_modifiers_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kGetStamina, kGetMaxStamina,
        kGetStaminaDepletion, kGetStaminaRecharge, kSetStaminaDepletion, kSetStaminaRecharge});
}

bool set_stamina_modifiers(float depletion, float recharge) {
    if (!stamina_modifiers_available() || !std::isfinite(depletion) || !std::isfinite(recharge) ||
        depletion < 0 || recharge < 0) return false;
    return queue_player_action("Stamina modifiers", Text::ActionQueued, [depletion, recharge](auto) {
        g_modifiers.depletion = depletion;
        g_modifiers.recharge = recharge;
        tick();
        return g_modifiers.original_depletion ? Text::ModifiersApplied : Text::ActionFailed;
    });
}

bool reset_stamina_modifiers() {
    if (!stamina_modifiers_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        restore_player_modifiers();
        g_modifiers.depletion.reset();
        g_modifiers.recharge.reset();
        tick();
        return Text::ModifiersRestored;
    });
}

bool focus_depletion_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetFocusMultipliers, kResetFocusMultiplier});
}

bool set_focus_depletion(float multiplier) {
    if (!focus_depletion_available() || !std::isfinite(multiplier) || multiplier < 0.0f ||
        multiplier > 5.0f) return false;
    return queue_action(Text::ActionQueued, [multiplier] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (g_stopping || !ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
            return Text::LocalPlayerNotReady;
        if (!(ped == g_focus_depletion.ped)) restore_focus_depletion();
        g_focus_depletion.multiplier = multiplier;
        apply_focus_depletion(ped);
        char message[64]{};
        sprintf_s(message, "Focus depletion multiplier set to %.2fx.", multiplier);
        gta6master_log::write(message);
        return Text::ModifiersApplied;
    });
}

bool reset_focus_depletion() {
    if (!focus_depletion_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        g_focus_depletion.multiplier.reset();
        restore_focus_depletion();
        gta6master_log::write("Focus depletion multiplier restored.");
        return Text::ModifiersRestored;
    });
}

bool infinite_ammo_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetInfiniteAmmo, kGetCurrentPedWeapon,
        kGetWeaponAmmoItem, kGetMaxAmmoInClip, kGetPedAmmoByType, kSetPedAmmoByType});
}

bool infinite_ammo_enabled() noexcept { return g_infinite_ammo_enabled.load(); }

bool set_infinite_ammo(bool enabled) {
    if (!infinite_ammo_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        g_infinite_ammo_enabled.store(enabled);
        const auto current_ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (enabled) {
            if (!current_ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, current_ped)) {
                g_infinite_ammo_enabled.store(false);
                return Text::ActionFailed;
            }
            if (g_infinite_ammo_ped.IsValid() && !(current_ped == g_infinite_ammo_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_ammo_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, g_infinite_ammo_ped, false);
            ammo_clip_top_up(current_ped);
            native_invoker::invoke<void>(kSetInfiniteAmmo, current_ped, true);
            g_infinite_ammo_ped = current_ped;
            g_infinite_ammo_last_apply = GetTickCount64();
        } else {
            if (current_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, current_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, current_ped, false);
            if (g_infinite_ammo_ped.IsValid() && !(current_ped == g_infinite_ammo_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_ammo_ped))
                native_invoker::invoke<void>(kSetInfiniteAmmo, g_infinite_ammo_ped, false);
            g_infinite_ammo_ped = {};
        }
        return Text::ModifiersApplied;
    });
}

bool infinite_focus_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetFocusSlot});
}

bool infinite_focus_enabled() noexcept { return g_infinite_focus_enabled.load(std::memory_order_acquire); }

bool set_infinite_focus_enabled(bool enabled) {
    if (!infinite_focus_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const bool ped_ok = ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped);
        if (enabled) {
            if (!ped_ok) return Text::LocalPlayerNotReady;
            if (g_infinite_focus_ped.IsValid() && !(ped == g_infinite_focus_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_focus_ped))
                focus_apply(g_infinite_focus_ped, false);
            focus_apply(ped, true);
            g_infinite_focus_ped = ped;
            g_infinite_focus_last_apply = GetTickCount64();
            g_infinite_focus_enabled.store(true, std::memory_order_release);
            gta6master_log::write("Unlimited Focus switched on (Native 0x4FA3C27CD75EC409, slots 0 and 1).");
            return Text::ModifiersApplied;
        }
        g_infinite_focus_enabled.store(false, std::memory_order_release);
        if (g_infinite_focus_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, g_infinite_focus_ped))
            focus_apply(g_infinite_focus_ped, false);
        if (ped_ok && !(ped == g_infinite_focus_ped)) focus_apply(ped, false);
        g_infinite_focus_ped = {};
        g_infinite_focus_last_apply = 0;
        gta6master_log::write("Unlimited Focus switched off.");
        return Text::ModifiersRestored;
    });
}

bool reference_infinite_ammo_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kReferenceInfiniteAmmo, kGetCurrentPedWeapon,
        kGetWeaponAmmoItem, kGetMaxAmmoInClip, kGetPedAmmoByType, kSetPedAmmoByType});
}

bool reference_infinite_ammo_enabled() noexcept {
    return g_reference_infinite_ammo_enabled.load(std::memory_order_acquire);
}

bool set_reference_infinite_ammo_enabled(bool enabled) {
    if (!reference_infinite_ammo_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (enabled) {
            if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
                return Text::LocalPlayerNotReady;
            if (g_reference_infinite_ammo_ped.IsValid() && !(ped == g_reference_infinite_ammo_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_reference_infinite_ammo_ped))
                native_invoker::invoke<void>(kReferenceInfiniteAmmo, g_reference_infinite_ammo_ped, false);
            ammo_clip_top_up(ped);
            native_invoker::invoke<void>(kReferenceInfiniteAmmo, ped, true);
            g_reference_infinite_ammo_ped = ped;
            g_reference_infinite_ammo_last_apply = GetTickCount64();
            g_reference_infinite_ammo_enabled.store(true, std::memory_order_release);
            return Text::ModifiersApplied;
        }
        g_reference_infinite_ammo_enabled.store(false, std::memory_order_release);
        if (g_reference_infinite_ammo_ped.IsValid() &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_reference_infinite_ammo_ped))
            native_invoker::invoke<void>(kReferenceInfiniteAmmo, g_reference_infinite_ammo_ped, false);
        if (ped.IsValid() && !(ped == g_reference_infinite_ammo_ped) &&
            native_invoker::invoke<bool>(kDoesEntityExist, ped))
            native_invoker::invoke<void>(kReferenceInfiniteAmmo, ped, false);
        g_reference_infinite_ammo_ped = {};
        g_reference_infinite_ammo_last_apply = 0;
        return Text::ModifiersRestored;
    });
}

bool health_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kGetEntityHealth) &&
        native_invoker::find_handler(kGetEntityMaxHealth) &&
        native_invoker::find_handler(kSetEntityHealth);
}

void refresh_player_health() {
    if (!health_available()) {
        update_health(std::nullopt);
        return;
    }
    if (g_health_refresh_pending.exchange(true, std::memory_order_acq_rel)) return;
    if (!native_invoker::queue([] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (ped.IsValid()) {
            const auto current = native_invoker::invoke<std::int32_t>(kGetEntityHealth, ped);
            const auto maximum = native_invoker::invoke<std::int32_t>(kGetEntityMaxHealth, ped, false);
            if (current >= 0 && maximum > 0) {
                PlayerHealth health{current, maximum};
                if (stamina_modifiers_available()) {
                    const auto stamina = native_invoker::invoke<float>(kGetStamina, ped);
                    const auto maximum_stamina = native_invoker::invoke<float>(kGetMaxStamina, ped);
                    if (std::isfinite(stamina) && std::isfinite(maximum_stamina) && maximum_stamina > 0) {
                        health.stamina = stamina;
                        health.maximum_stamina = maximum_stamina;
                    }
                }
                update_health(health);
            }
            else update_health(std::nullopt);
        } else {
            update_health(std::nullopt);
        }
        g_health_refresh_pending.store(false, std::memory_order_release);
    })) {
        update_health(std::nullopt);
        g_health_refresh_pending.store(false, std::memory_order_release);
    }
}

std::optional<PlayerHealth> player_health() {
    std::lock_guard lock(g_health_mutex);
    if (!native_invoker::ready() || GetTickCount64() - g_health_updated_at > 2000) return std::nullopt;
    return g_health;
}

bool set_player_max_health_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetPedMaxHealth, kSetEntityHealth});
}

bool set_player_max_health(std::int32_t maximum) {
    if (maximum < 100 || maximum > 10000 || !set_player_max_health_available()) return false;
    return queue_player_action("Set player maximum health", Text::ActionQueued,
        [maximum](native_invoker::Ped ped) {
            native_invoker::invoke<void>(kSetPedMaxHealth, ped, maximum);
            native_invoker::invoke<void>(kSetEntityHealth, ped, maximum,
                native_invoker::Entity{}, false, false);
            return Text::ActionSent;
        });
}

bool set_health_recharge_multiplier_available() noexcept {
    return handlers_available({kGetPlayerIndex, kSetPlayerHealthRechargeMultiplier});
}

bool set_health_recharge_multiplier(float multiplier) {
    if (!std::isfinite(multiplier) || multiplier < 0.0f || multiplier > 20.0f ||
        !set_health_recharge_multiplier_available()) return false;
    return queue_action(Text::ActionQueued, [multiplier] {
        const auto player = native_invoker::invoke<std::int32_t>(kGetPlayerIndex);
        if (player < 0 || player > 31) return Text::ActionFailed;
        native_invoker::invoke<void>(kSetPlayerHealthRechargeMultiplier, player, multiplier);
        return Text::ActionSent;
    });
}

bool set_player_opacity_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetEntityAlpha});
}

bool set_player_opacity(int alpha) {
    if (alpha < 0 || alpha > 255 || !set_player_opacity_available()) return false;
    return queue_player_action("Set player opacity", Text::ActionQueued, [alpha](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSetEntityAlpha, ped, alpha, false);
        return Text::ActionSent;
    });
}

bool vitals_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetPedVital, kGetPedVitalMax, kSetPedVital});
}

bool restore_all_available() noexcept {
    return health_available() && stamina_available() && vitals_available();
}

bool restore_all() {
    if (!restore_all_available()) {
        g_status.store(Text::RestoreAllUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Restore all", Text::ActionQueued, [](native_invoker::Ped ped) {
        const auto max_health = native_invoker::invoke<std::int32_t>(kGetEntityMaxHealth, ped, false);
        if (max_health > 0)
            native_invoker::invoke<void>(kSetEntityHealth, ped, max_health,
                native_invoker::Entity{}, false, std::int32_t{0});
        const auto health = native_invoker::invoke<std::int32_t>(kGetEntityHealth, ped);
        const auto max_stamina = native_invoker::invoke<float>(kGetMaxStamina, ped);
        const bool stamina_ok = std::isfinite(max_stamina) && max_stamina > 0.0f;
        if (stamina_ok) native_invoker::invoke<void>(kRestorePedStamina, ped, max_stamina);
        if (max_health > 0) {
            PlayerHealth vitals{health, max_health};
            if (stamina_ok && stamina_modifiers_available()) {
                const auto stamina = native_invoker::invoke<float>(kGetStamina, ped);
                if (std::isfinite(stamina)) {
                    vitals.stamina = stamina;
                    vitals.maximum_stamina = max_stamina;
                }
            }
            update_health(vitals);
        }
        else update_health(std::nullopt);
        int armor_parts{};
        for (std::int32_t part = 0; part < 6; ++part) {
            const auto maximum = native_invoker::invoke<float>(kGetPedVitalMax, ped, part);
            if (!std::isfinite(maximum) || maximum <= 0.0f) continue;
            native_invoker::invoke<void>(kSetPedVital, ped, maximum, part);
            ++armor_parts;
        }
        const bool health_ok = max_health > 0 && health >= max_health;
        gta6master_log::write("Restore all readback. health=" + std::to_string(health) + "/" +
            std::to_string(max_health) + ", stamina " + (stamina_ok ? "restored" : "unavailable") +
            ", armor parts refilled=" + std::to_string(armor_parts));
        if (!health_ok || !stamina_ok) return Text::RestoreAllFailed;
        return armor_parts > 0 ? Text::RestoreAllDone : Text::RestoreAllDoneNoArmor;
    });
}

bool keep_vitals_available() noexcept { return vitals_available(); }

bool keep_vitals_enabled() noexcept { return g_keep_vitals_enabled.load(std::memory_order_acquire); }

bool set_keep_vitals_enabled(bool enabled) {
    if (!keep_vitals_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        g_keep_vitals_enabled.store(enabled, std::memory_order_release);
        g_keep_vitals_last_apply = 0;
        tick();
        return Text::ModifiersApplied;
    });
}

bool secondary_player_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetSecondaryPlayerPed, kDoesEntityExist,
        kGetEntityCoords, kGetEntityForwardVector, kSetEntityCoords});
}

bool bring_secondary_player(float distance) {
    if (!std::isfinite(distance) || distance < 1.0f || distance > 50.0f || !secondary_player_available()) return false;
    return queue_player_action("Bring second character", Text::ActionQueued, [distance](native_invoker::Ped player) {
        const auto other = native_invoker::invoke<native_invoker::Ped>(kGetSecondaryPlayerPed);
        if (!other.IsValid() || other == player || !native_invoker::invoke<bool>(kDoesEntityExist, other))
            return Text::LocalPlayerNotReady;
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, player, true);
        const auto forward = native_invoker::invoke<NativeVector3>(kGetEntityForwardVector, player);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
            !std::isfinite(forward.x) || !std::isfinite(forward.y) || !std::isfinite(forward.z))
            return Text::ActionFailed;
        const NativeVector3 destination{position.x + distance * forward.x,
            position.y + distance * forward.y, position.z + distance * forward.z, 0.0f};
        native_invoker::invoke<void>(kSetEntityCoords, other, destination, false, false, false, false, -1.0f);
        return Text::ActionSent;
    });
}

bool teleport_to_secondary_player() {
    if (!secondary_player_available()) return false;
    return queue_player_action("Teleport to second character", Text::ActionQueued,
        [](native_invoker::Ped player) {
            const auto other = native_invoker::invoke<native_invoker::Ped>(kGetSecondaryPlayerPed);
            if (!other.IsValid() || other == player || !native_invoker::invoke<bool>(kDoesEntityExist, other))
                return Text::LocalPlayerNotReady;
            const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, other, false);
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
                position.z > 2000.0f) return Text::ActionFailed;
            const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, player, false);
            const auto target = vehicle.IsValid() ? vehicle : native_invoker::Entity{player};
            const NativeVector3 destination{position.x + 1.0f, position.y, position.z, 0.0f};
            native_invoker::invoke<void>(kSetEntityCoords, target, destination, false, false, false, false, -1.0f);
            return Text::ActionSent;
        });
}

bool drunk_effect_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kDrunkPrepare, kGetGroupMembers,
        kSetPedDrunkness, kClearDrunk});
}

bool drunk_effect_enabled() noexcept {
    return g_drunk_effect_enabled.load(std::memory_order_acquire);
}

bool set_drunk_effect_enabled(bool enabled) {
    if (!drunk_effect_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
            return Text::LocalPlayerNotReady;
        if (!enabled) {
            g_drunk_effect_enabled.store(false, std::memory_order_release);
            if (g_drunk_effect_ped.IsValid() && !(ped == g_drunk_effect_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_drunk_effect_ped))
                drunk_clear(g_drunk_effect_ped);
            drunk_clear(ped);
            g_drunk_effect_ped = {};
            g_group_roster.forget();
            gta6master_log::write("Drunk cleared on the player and the companions it was applied to.");
            return Text::ModifiersRestored;
        }
        if (g_drunk_effect_ped.IsValid() && !(ped == g_drunk_effect_ped) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_drunk_effect_ped))
            drunk_clear(g_drunk_effect_ped);
        const auto companions = drunk_apply(ped, !(ped == g_drunk_effect_ped), true);
        g_drunk_effect_ped = ped;
        g_drunk_effect_enabled.store(true, std::memory_order_release);
        char line[160];
        if (g_group_roster.unavailable())
            std::snprintf(line, sizeof(line), "Drunk applied to the player only (the companion list is %s).",
                          g_group_roster.dead() ? "disabled after a fault" : "unavailable");
        else
            std::snprintf(line, sizeof(line), "Drunk applied to the player and %d companion(s).", companions);
        gta6master_log::write(line);
        return Text::ModifiersApplied;
    });
}

bool first_person_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kFirstPersonCameraMode,
        kIsFirstPersonCameraMode, kIsGameplayCamRendering});
}

bool first_person_enabled() noexcept {
    return g_first_person_enabled.load(std::memory_order_acquire);
}

bool set_first_person_enabled(bool enabled) {
    if (!first_person_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (enabled) {
            if (!ped.IsValid()) return Text::LocalPlayerNotReady;
            const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
            if (vehicle.IsValid()) return Text::ActionFailed;
            (void)native_invoker::invoke<bool>(kIsFirstPersonCameraMode);
            (void)native_invoker::invoke<bool>(kIsGameplayCamRendering);
        }
        native_invoker::invoke<void>(kFirstPersonCameraMode, enabled);
        g_first_person_enabled.store(enabled, std::memory_order_release);
        return enabled ? Text::ModifiersApplied : Text::ModifiersRestored;
    });
}

bool suicide_player_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetEntityHealth});
}

bool suicide_player() {
    if (!suicide_player_available()) return false;
    return queue_player_action("Suicide", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSetEntityHealth, ped, std::int32_t{0},
            native_invoker::Entity{}, false, false);
        return Text::ActionSent;
    });
}

bool extinguish_player_available() noexcept {
    return handlers_available({kGetPlayerPed, kStopEntityFire});
}

bool extinguish_player() {
    if (!extinguish_player_available()) return false;
    return queue_player_action("Extinguish player", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kStopEntityFire, ped, false, true);
        return Text::ActionSent;
    });
}

bool extinguish_vehicle_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kStopEntityFire});
}

bool extinguish_current_vehicle() {
    if (!extinguish_vehicle_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kStopEntityFire, vehicle, false, true);
        return Text::ActionSent;
    });
}

bool burst_vehicle_tyres_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleTyreBurst});
}

bool burst_current_vehicle_tyres() {
    if (!burst_vehicle_tyres_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        for (std::int32_t tyre = 0; tyre < 8; ++tyre)
            native_invoker::invoke<void>(kSetVehicleTyreBurst, vehicle, tyre, true, 1000.0f);
        return Text::ActionSent;
    });
}

bool explode_vehicle_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kExplodeVehicle});
}

bool explode_current_vehicle() {
    if (!explode_vehicle_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kExplodeVehicle, vehicle, true, false, native_invoker::Entity{});
        return Text::ActionSent;
    });
}

bool mark_vehicle_owned_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleOwned, kSetVehicleStolen});
}

bool mark_current_vehicle_owned() {
    if (!mark_vehicle_owned_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleOwned, vehicle, true);
        native_invoker::invoke<void>(kSetVehicleStolen, vehicle, false);
        return Text::ActionSent;
    });
}

bool player_sweat_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetPedSweat});
}

bool set_player_sweat(float sweat) {
    if (!std::isfinite(sweat) || !player_sweat_available()) return false;
    const auto clamped = std::clamp(sweat, 0.0f, 100.0f);
    return queue_player_action("Set player sweat", Text::ActionQueued, [clamped](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSetPedSweat, ped, clamped);
        return Text::ActionSent;
    });
}

bool vehicle_repair_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kGetVehiclePedIsIn) &&
        native_invoker::find_handler(kSetVehicleFixed) &&
        native_invoker::find_handler(kSetVehicleEngineHealth) &&
        native_invoker::find_handler(kSetVehicleBodyHealth) &&
        native_invoker::find_handler(kSetVehiclePetrolTankHealth) &&
        native_invoker::find_handler(kSetVehicleUndriveable) &&
        native_invoker::find_handler(kIsVehicleTyreBurst) &&
        native_invoker::find_handler(kSetVehicleTyreFixed);
}

bool vehicle_fuel_value_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kDoesEntityExist,
        kReferenceVehicleFuelValue});
}

bool set_current_vehicle_fuel_value(float value) {
    if (!std::isfinite(value) || (value != 0.0f && value != 1.0f) || !vehicle_fuel_value_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [value](auto vehicle) {
        native_invoker::invoke<void>(kReferenceVehicleFuelValue, vehicle, value);
        return Text::ActionSent;
    });
}

bool infinite_fuel_available() noexcept {
    return vehicle_fuel_value_available();
}

bool infinite_fuel_enabled() noexcept {
    return g_infinite_fuel_enabled.load(std::memory_order_acquire);
}

bool set_infinite_fuel_enabled(bool enabled) noexcept {
    if (enabled && !infinite_fuel_available()) return false;
    g_infinite_fuel_enabled.store(enabled, std::memory_order_release);
    return true;
}

bool repair_current_vehicle() {
    if (!vehicle_repair_available()) {
        g_status.store(Text::VehicleRepairUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Repair vehicle", Text::VehicleRepairQueued, [](native_invoker::Ped ped) {
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(
            kGetVehiclePedIsIn, ped, /*includeLast=*/false);
        if (!vehicle.IsValid()) {
            gta6master_log::write("Repair vehicle skipped: the player has no current vehicle.");
            return Text::VehicleRequired;
        }
        native_invoker::invoke<void>(kSetVehicleFixed, vehicle);
        native_invoker::invoke<void>(kSetVehicleEngineHealth, vehicle, 1.0f);
        native_invoker::invoke<void>(kSetVehicleBodyHealth, vehicle, 1.0f);
        native_invoker::invoke<void>(kSetVehiclePetrolTankHealth, vehicle, 1.0f);
        native_invoker::invoke<void>(kSetVehicleUndriveable, vehicle, false);
        std::uint32_t burst{}, repaired{}, remaining{};
        for (std::int32_t tyre = 0; tyre < 8; ++tyre) {
            if (!native_invoker::invoke<bool>(kIsVehicleTyreBurst, vehicle, tyre, false)) continue;
            ++burst;
            native_invoker::invoke<void>(kSetVehicleTyreFixed, vehicle, tyre);
            if (native_invoker::invoke<bool>(kIsVehicleTyreBurst, vehicle, tyre, false)) ++remaining;
            else ++repaired;
        }
        gta6master_log::write("Vehicle repair submitted. burst tyres=" + std::to_string(burst) +
            ", repaired=" + std::to_string(repaired) + ", still burst=" + std::to_string(remaining) +
            ", tyre repair result checked.");
        return remaining ? Text::VehicleRepairTyresUnconfirmed : Text::VehicleRepairSent;
    });
}

bool weapon_acquisition_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kIsWeaponValid, kHasPedGotWeapon});
}

bool weapon_acquisition_pending() noexcept {
    return g_weapon_acquisition_pending.load(std::memory_order_acquire);
}

bool acquire_weapon(std::uint32_t weapon) {
    if (!weapon || !weapon_acquisition_available() || weapon_acquisition_pending()) return false;
    return queue_player_action("Acquire weapon", Text::ActionQueued, [weapon](native_invoker::Ped ped) {
        if (g_weapon_acquisition) return Text::WeaponAcquisitionWaiting;
        if (g_stopping || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        if (!native_invoker::invoke<bool>(kIsWeaponValid, weapon)) return Text::WeaponUnavailable;
        const bool already_owned = owns_weapon(ped, weapon);
        const auto ammo_quantity = acquired_ammo(weapon);
        if (!submit_weapon_acquisition(ped, weapon, ammo_quantity)) return Text::WeaponAcquisitionRejected;
        g_weapon_acquisition = WeaponAcquisition{
            ped, weapon, ammo_quantity, already_owned, GetTickCount64() + 5000};
        g_weapon_acquisition_pending.store(true, std::memory_order_release);
        return Text::WeaponAcquisitionWaiting;
    });
}

bool weapon_equip_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kIsWeaponValid,
        kHasPedGotWeapon, kGetCurrentPedWeapon, kSetCurrentPedWeapon});
}

bool equip_weapon(std::uint32_t weapon) {
    if (!weapon || !weapon_equip_available() || weapon_acquisition_pending()) return false;
    return queue_player_action("Equip weapon", Text::ActionQueued, [weapon](native_invoker::Ped ped) {
        if (g_stopping || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
            return Text::LocalPlayerNotReady;
        if (!native_invoker::invoke<bool>(kIsWeaponValid, weapon) || !owns_weapon(ped, weapon))
            return Text::WeaponNotOwned;

        std::uint32_t previous_weapon{};
        if (!read_current_weapon(ped, previous_weapon)) return Text::WeaponEquipReadFailed;
        if (previous_weapon == weapon) return Text::WeaponAlreadyEquipped;

        select_weapon(ped, weapon);
        std::uint32_t current_weapon{};
        if (read_current_weapon(ped, current_weapon) && current_weapon == weapon)
            return Text::WeaponEquipped;

        if (previous_weapon && owns_weapon(ped, previous_weapon)) {
            select_weapon(ped, previous_weapon);
            std::uint32_t restored_weapon{};
            if (!read_current_weapon(ped, restored_weapon) || restored_weapon != previous_weapon)
                gta6master_log::write("Weapon equip failed and the previous weapon could not be restored.");
        }
        gta6master_log::write("Weapon equip was not confirmed by current-weapon readback.");
        return Text::WeaponEquipUnconfirmed;
    });
}

bool player_policy_available(PlayerPolicy policy) noexcept {
    const auto hash = player_policy_hash(policy);
    return hash && handlers_available({kGetPlayerPed, kDoesEntityExist, hash});
}

bool player_policy_enabled(PlayerPolicy policy) noexcept {
    const auto index = static_cast<std::size_t>(policy);
    return index < kPlayerPolicyCount && g_player_policy_enabled[index].load(std::memory_order_acquire);
}

bool set_player_policy_enabled(PlayerPolicy policy, bool enabled) {
    const auto index = static_cast<std::size_t>(policy);
    if (index >= kPlayerPolicyCount || !player_policy_available(policy)) return false;
    return queue_action(Text::ActionQueued, [index, enabled] {
        g_player_policy_enabled[index].store(enabled, std::memory_order_release);
        apply_player_policies();
        return Text::ModifiersApplied;
    });
}

bool invincibility_available() noexcept {
    return invincibility_handlers_available();
}

bool invincibility_enabled() noexcept {
    return g_invincibility_enabled.load(std::memory_order_acquire);
}

bool toggle_invincibility() {
    if (!invincibility_handlers_available()) {
        g_status.store(Text::InvincibilityHandlersUnavailable, std::memory_order_release);
        gta6master_log::write("Invincibility rejected: one or more Native handlers are unavailable.");
        return false;
    }

    bool expected = false;
    if (!g_invincibility_request_pending.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        g_status.store(Text::InvincibilityAlreadyQueued, std::memory_order_release);
        return false;
    }

    const bool enabled = !g_invincibility_enabled.load(std::memory_order_acquire);
    if (!native_invoker::queue([enabled] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(
            kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            if (!enabled) {
                if (g_invincibility_baseline.valid) restore_invincibility(g_invincibility_ped);
                g_invincibility_enabled.store(false, std::memory_order_release);
                g_invincibility_request_pending.store(false, std::memory_order_release);
                g_status.store(Text::InvincibilityDisabled, std::memory_order_release);
                return;
            }
            gta6master_log::write("Invincibility failed: GET_PLAYER_PED(0) returned an invalid GUID.");
            g_status.store(Text::InvincibilityPlayerNotReady, std::memory_order_release);
            g_invincibility_request_pending.store(false, std::memory_order_release);
            return;
        }

        if (enabled) {
            if (!apply_invincibility(ped)) {
                g_status.store(Text::ActionFailed, std::memory_order_release);
                g_invincibility_request_pending.store(false, std::memory_order_release);
                return;
            }
            g_invincibility_enabled.store(true, std::memory_order_release);
        } else {
            if (g_invincibility_baseline.valid) restore_invincibility(g_invincibility_ped);
            else native_invoker::invoke<void>(kSetEntityInvincible, ped, false);
            g_invincibility_enabled.store(false, std::memory_order_release);
        }
        g_invincibility_request_pending.store(false, std::memory_order_release);
        g_status.store(enabled ? Text::InvincibilityEnabled : Text::InvincibilityDisabled,
            std::memory_order_release);

        char message[176]{};
        sprintf_s(message,
            "Invincibility %s: player index=0 GUID.high=0x%016llX GUID.low=0x%016llX EntityNative=0x%016llX",
            enabled ? "ON" : "OFF",
            static_cast<unsigned long long>(ped.High),
            static_cast<unsigned long long>(ped.Low),
            static_cast<unsigned long long>(kSetEntityInvincible));
        gta6master_log::write(message);
    })) {
        g_invincibility_request_pending.store(false, std::memory_order_release);
        g_status.store(Text::InvincibilityQueueFailed, std::memory_order_release);
        gta6master_log::write("Invincibility request rejected: the script-thread queue is unavailable.");
        return false;
    }

    g_status.store(enabled ? Text::InvincibilityEnabling : Text::InvincibilityDisabling,
        std::memory_order_release);
    return true;
}

bool stamina_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kDoesEntityExist) &&
        native_invoker::find_handler(kGetMaxStamina) &&
        native_invoker::find_handler(kRestorePedStamina);
}

bool infinite_stamina_enabled() noexcept {
    return g_infinite_stamina_enabled.load(std::memory_order_acquire);
}

bool set_infinite_stamina(bool enabled) {
    if (!stamina_available()) {
        g_status.store(Text::StaminaHandlersUnavailable, std::memory_order_release);
        return false;
    }
    return queue_action(enabled ? Text::InfiniteStaminaEnabling : Text::InfiniteStaminaDisabling,
        [enabled] {
            if (enabled) {
                const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
                if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
                    return Text::LocalPlayerNotReady;
            }
            g_infinite_stamina_enabled.store(enabled, std::memory_order_release);
            g_infinite_stamina_ped = {};
            g_infinite_stamina_last_apply = 0;
            gta6master_log::write(enabled ?
                "Unlimited stamina enabled. Maximum stamina will be restored every 750 ms." :
                "Unlimited stamina disabled. Periodic stamina refills stopped.");
            return enabled ? Text::InfiniteStaminaEnabled : Text::InfiniteStaminaDisabled;
        });
}

bool wanted_level_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kSetPlayerWantedLevel) &&
        native_invoker::find_handler(kSetMaxWantedLevel);
}

void refresh_player_wanted_level() {
    if (!handlers_available({kGetPlayerPed, kGetPlayerWantedLevel})) {
        update_wanted_level(std::nullopt);
        return;
    }
    if (g_wanted_refresh_pending.exchange(true, std::memory_order_acq_rel)) return;
    if (!native_invoker::queue([] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid()) {
            update_wanted_level(std::nullopt);
        } else {
            const auto level = native_invoker::invoke<std::int32_t>(kGetPlayerWantedLevel, ped);
            std::optional<int> maximum;
            if (native_invoker::find_handler(kGetMaxWantedLevel)) {
                const auto value = native_invoker::invoke<std::int32_t>(kGetMaxWantedLevel);
                if (value >= 0 && value <= kGameMaxWantedLevel) maximum = value;
            }
            update_wanted_level(level >= 0 && level <= kGameMaxWantedLevel ? std::optional<int>(level) : std::nullopt,
                maximum);
        }
        g_wanted_refresh_pending.store(false, std::memory_order_release);
    })) {
        update_wanted_level(std::nullopt);
        g_wanted_refresh_pending.store(false, std::memory_order_release);
    }
}

std::optional<int> player_wanted_level() {
    std::lock_guard lock(g_wanted_level_mutex);
    if (!native_invoker::ready() || GetTickCount64() - g_wanted_level_updated_at > 2000)
        return std::nullopt;
    return g_wanted_level;
}

std::optional<int> player_max_wanted_level() {
    std::lock_guard lock(g_wanted_level_mutex);
    if (!native_invoker::ready() || GetTickCount64() - g_wanted_level_updated_at > 2000)
        return std::nullopt;
    return g_max_wanted_level;
}

bool clear_wanted_level() {
    if (!wanted_level_available()) {
        g_status.store(Text::WantedHandlersUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Clear wanted level", Text::WantedClearQueued,
        [](native_invoker::Ped ped) {
            native_invoker::invoke<void>(kSetPlayerWantedLevel, ped, std::int32_t{0});
            return Text::WantedClearSent;
        });
}

bool set_wanted_level(int level) {
    if (!native_invoker::ready() || !native_invoker::find_handler(kGetPlayerPed) ||
        !native_invoker::find_handler(kSetPlayerWantedLevel)) {
        g_status.store(Text::WantedHandlersUnavailable, std::memory_order_release);
        return false;
    }
    const auto clamped = static_cast<std::int32_t>((std::clamp)(level, 0, 6));
    return queue_player_action("Set wanted level", Text::WantedSetQueued,
        [clamped](native_invoker::Ped ped) {
            native_invoker::invoke<void>(kSetPlayerWantedLevel, ped, clamped);
            gta6master_log::write("Player wanted level requested: " + std::to_string(clamped) + ".");
            return Text::WantedSetSent;
        });
}

bool set_max_wanted_level(int level) {
    if (!native_invoker::ready() || !native_invoker::find_handler(kSetMaxWantedLevel)) {
        g_status.store(Text::MaxWantedHandlerUnavailable, std::memory_order_release);
        return false;
    }
    const int clamped = (std::clamp)(level, 0, 6);
    if (!native_invoker::queue([clamped] {
        native_invoker::invoke<void>(kSetMaxWantedLevel, static_cast<std::int32_t>(clamped));
        gta6master_log::write("Maximum wanted level set to " + std::to_string(clamped) + ".");
        g_status.store(Text::MaxWantedUpdated, std::memory_order_release);
    })) {
        g_status.store(Text::ActionQueueUnavailable, std::memory_order_release);
        return false;
    }
    g_status.store(Text::MaxWantedQueued, std::memory_order_release);
    return true;
}

bool never_wanted_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetPlayerWantedLevel,
        kGetMaxWantedLevel, kSetMaxWantedLevel, kGetPlayerWantedLevel});
}

bool never_wanted_enabled() noexcept {
    return g_never_wanted_enabled.load(std::memory_order_acquire);
}

bool never_wanted_pending() noexcept {
    return g_never_wanted_pending.load(std::memory_order_acquire);
}

bool toggle_never_wanted() {
    if (!never_wanted_available()) {
        g_status.store(Text::WantedHandlersUnavailable, std::memory_order_release);
        return false;
    }
    bool expected = false;
    if (!g_never_wanted_pending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        g_status.store(Text::NeverWantedPending, std::memory_order_release);
        return false;
    }

    const bool enable = !g_never_wanted_enabled.load(std::memory_order_acquire);
    if (!native_invoker::queue([enable] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            g_status.store(Text::LocalPlayerNotReady, std::memory_order_release);
            g_never_wanted_pending.store(false, std::memory_order_release);
            return;
        }

        if (enable) {
            const auto previous = native_invoker::invoke<std::int32_t>(kGetMaxWantedLevel);
            int expected = -1;
            if (previous >= 1 && previous <= kGameMaxWantedLevel)
                g_never_wanted_saved_max.compare_exchange_strong(expected, previous, std::memory_order_acq_rel);
            native_invoker::invoke<void>(kSetMaxWantedLevel, std::int32_t{0});
            if (native_invoker::invoke<std::int32_t>(kGetPlayerWantedLevel, ped) > 0)
                native_invoker::invoke<void>(kSetPlayerWantedLevel, ped, std::int32_t{0});
            g_never_wanted_enabled.store(true, std::memory_order_release);
            g_never_wanted_last_apply = GetTickCount64();
            g_status.store(Text::NeverWantedEnabled, std::memory_order_release);
        } else {
            const auto restored = never_wanted_restore_max();
            native_invoker::invoke<void>(kSetMaxWantedLevel, restored);
            gta6master_log::write("Never wanted off: maximum wanted level restored to " + std::to_string(restored) + ".");
            g_never_wanted_enabled.store(false, std::memory_order_release);
            g_never_wanted_last_apply = 0;
            g_status.store(Text::NeverWantedDisabled, std::memory_order_release);
        }
        g_never_wanted_pending.store(false, std::memory_order_release);
    })) {
        g_never_wanted_pending.store(false, std::memory_order_release);
        g_status.store(Text::ActionQueueUnavailable, std::memory_order_release);
        return false;
    }
    g_status.store(enable ? Text::NeverWantedEnabling : Text::NeverWantedDisabling,
        std::memory_order_release);
    return true;
}

bool waypoint_teleport_available() noexcept {
    return trainer_features::teleport_available() &&
        handlers_available({kIsWaypointActive, kGetWaypointCoords, kGetEntityHeading});
}

bool teleport_to_waypoint() {
    if (!waypoint_teleport_available()) return false;
    return queue_player_action("Waypoint teleport", Text::WaypointQueued, [](auto ped) {
        if (!native_invoker::invoke<bool>(kIsWaypointActive)) return Text::WaypointRequired;
        const auto waypoint = native_invoker::invoke<NativeVector3>(kGetWaypointCoords);
        if (!std::isfinite(waypoint.x) || !std::isfinite(waypoint.y) || !std::isfinite(waypoint.z) ||
            (waypoint.x == 0 && waypoint.y == 0)) return Text::WaypointInvalid;
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
        const auto entity = vehicle.IsValid() ? vehicle : ped;
        return trainer_features::begin_teleport(ped, entity, {waypoint.x, waypoint.y, waypoint.z},
            native_invoker::invoke<float>(kGetEntityHeading, entity), true,
            waypoint_approach_distance(waypoint.z));
    });
}

bool auto_waypoint_enabled() noexcept {
    return g_auto_waypoint_enabled.load(std::memory_order_acquire);
}

bool set_auto_waypoint_enabled(bool enabled) noexcept {
    if (enabled && !waypoint_teleport_available()) return false;
    g_auto_waypoint_enabled.store(enabled, std::memory_order_release);
    g_auto_waypoint_reset_requested.store(true, std::memory_order_release);
    return true;
}

bool clear_waypoint_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetWaypointOff);
}

bool clear_waypoint() {
    if (!clear_waypoint_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        native_invoker::invoke<void>(kSetWaypointOff);
        return Text::ActionSent;
    });
}

bool coordinate_teleport_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetEntityCoords, kDoesEntityExist});
}

bool teleport_current_target(float x, float y, float z) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        x < -20000.0f || x > 20000.0f || y < -20000.0f || y > 20000.0f ||
        z < -500.0f || z > 5000.0f || !coordinate_teleport_available()) return false;
    return queue_player_action("Coordinate teleport", Text::WaypointQueued, [x, y, z](auto ped) {
        const auto target = current_target(ped);
        if (!target.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, target))
            return Text::LocalPlayerNotReady;
        native_invoker::invoke<void>(kSetEntityCoords, target, NativeVector3{x, y, z, 0.0f},
            false, false, false, false, -1.0f);
        return Text::ActionSent;
    });
}

bool set_target_heading_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetEntityHeading, kDoesEntityExist});
}

bool set_current_target_heading(float degrees) {
    if (!std::isfinite(degrees) || degrees < 0.0f || degrees > 359.0f ||
        !set_target_heading_available()) return false;
    constexpr float radians_per_degree = 0.01745329251994329577f;
    return queue_player_action("Set heading", Text::ActionQueued, [degrees](auto ped) {
        const auto target = current_target(ped);
        if (!target.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, target))
            return Text::LocalPlayerNotReady;
        native_invoker::invoke<void>(kSetEntityHeading, target, degrees * radians_per_degree);
        return Text::ActionSent;
    });
}

void refresh_current_target_position() {
    if (!native_invoker::ready() || g_position_refresh_pending.exchange(true, std::memory_order_acq_rel)) return;
    {
        std::lock_guard lock(g_position_mutex);
        g_current_target_position.reset();
        g_position_updated_at = 0;
    }
    if (!handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kGetEntityCoords, kDoesEntityExist}) ||
        !native_invoker::queue([] {
            std::optional<Position> result;
            const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
            if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
                const auto target = current_target(ped);
                if (target.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, target)) {
                    const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, target, true);
                    if (std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z))
                        result = Position{position.x, position.y, position.z};
                }
            }
            {
                std::lock_guard lock(g_position_mutex);
                g_current_target_position = result;
                g_position_updated_at = GetTickCount64();
            }
            g_position_refresh_pending.store(false, std::memory_order_release);
        })) {
        g_position_refresh_pending.store(false, std::memory_order_release);
    }
}

std::optional<Position> current_target_position() {
    std::lock_guard lock(g_position_mutex);
    if (!native_invoker::ready() || GetTickCount64() - g_position_updated_at > 2000) return std::nullopt;
    return g_current_target_position;
}

bool teleport_undo_available() noexcept {
    return trainer_features::teleport_undo_available();
}

bool undo_last_teleport() {
    if (!teleport_undo_available() || !trainer_features::teleport_available() ||
        !handlers_available({kGetPlayerPed, kGetVehiclePedIsIn})) return false;
    return queue_player_action("Undo teleport", Text::WaypointQueued, [](native_invoker::Ped ped) {
        const auto entity = native_invoker::invoke<native_invoker::Entity>(
            kGetVehiclePedIsIn, ped, /*includeLast=*/false);
        const auto target = entity.IsValid() ? entity : ped;
        return trainer_features::undo_teleport(ped, target) ? Text::TeleportLoading : Text::ActionFailed;
    });
}

i18n::Text status() noexcept {
    return g_status.load(std::memory_order_acquire);
}

void report_status(Text value) {
    g_status.store(value, std::memory_order_release);
    gta6master_log::write(i18n::utf8(value));
}
void report_status(Text value, const std::string& logged) {
    g_status.store(value, std::memory_order_release);
    gta6master_log::write(logged);
}

} // namespace game_features
