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
#include "vehicle_paint.hpp"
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
constexpr std::uint64_t kClearPedTasksImmediately = 0x8A0947B3918CD635;
constexpr std::uint64_t kSetEntityInvincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t kGetEntityProofs = 0x05EF7715930F2528;
constexpr std::uint64_t kSetEntityProofs = 0x9076F4470511F663;
constexpr std::uint64_t kGetEntityCanBeDamaged = 0x0D0FFA028A20618C;
constexpr std::uint64_t kSetEntityCanBeDamaged = 0x46F179E0F2F92ADD;
constexpr std::uint64_t kRestorePedStamina = 0x76405DE098A97F2F;
constexpr std::uint64_t kSetPlayerWantedLevel = 0x88C97E5E37D82C5F;
constexpr std::uint64_t kSetMaxWantedLevel = 0x11DC91E6D75B42D3;
constexpr std::uint64_t kDisablePlayerWantedLevel = 0xC6E004E4798B2EC7;
constexpr std::uint64_t kSetEveryoneIgnorePlayer = 0x76DA47ADCB9CF589;
constexpr std::uint64_t kSetPoliceIgnorePlayer = 0x3CDC5451252F7504;
constexpr std::uint64_t kGetMaxWantedLevel = 0x1D4867B52FB3052E;
constexpr std::uint64_t kGetPlayerWantedLevel = 0xF6740262543ACD06;
constexpr std::uint64_t kIsWaypointActive = 0x3954A11BDFD4E440;
constexpr std::uint64_t kGetWaypointCoords = 0x3C0878C4D64CF2F8;
constexpr std::uint64_t kSetWaypointOff = 0xFDF2CBC60573BE17;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kSetEntityVelocity = 0x91692E90E3664484;
constexpr std::uint64_t kGetEntityForwardVector = 0xA44F6468DBED263F;
constexpr std::uint64_t kAddExplosion = 0x6256DACF8290A709;
constexpr std::uint64_t kSetVehicleForwardSpeed = 0x60ED09180606D50B;
constexpr std::uint64_t kSetVehicleOnGroundProperly = 0xFE1F80AD8D9CCCDA;
constexpr std::uint64_t kIsEntityUpsideDown = 0xBE5526B5EF621C25;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kSetEntityCoords = 0x53E25C7ADC65CCAE;
constexpr std::uint64_t kSetEntityHeading = 0xBA3B9AE430D463F9;
constexpr std::uint64_t kIsPedShooting = 0x32F80E5ECB9E97D7;
constexpr std::uint64_t kIsPedReloading = 0x739BA6AEDB4EFF39;
constexpr std::uint64_t kGetFinalRenderedCamCoord = 0x13D4BE90ACAD1FDA;
constexpr std::uint64_t kStartExpensiveShapeTest = 0x5CE1AA79C886F927;
constexpr std::uint64_t kGetShapeTestResult = 0xAEF704E212175383;
constexpr std::uint64_t kGetEntityHealth = 0x158C3F087DC97878;
constexpr std::uint64_t kGetEntityMaxHealth = 0x92E8F3C3EA28A89F;
constexpr std::uint64_t kSetPedMaxHealth = 0xB0CBE62C0A09C873;
constexpr std::uint64_t kGetPlayerIndex = 0x26A8372BB81C7A4F;
constexpr std::uint64_t kSimulatePlayerInputGait = 0xBDD3BCAA05F3F9C3;
constexpr std::uint64_t kSpecialAbilityActivate = 0xD4EA5753445EBFF9;
constexpr std::uint64_t kSpecialAbilitySetDisabled = 0x10FE878A519C8447;
constexpr std::uint64_t kSetPlayerHealthRechargeMultiplier = 0x14308F2177663DBB;
constexpr std::uint64_t kSetEntityAlpha = 0xE2618458F20896D4;
constexpr std::uint64_t kClearArea = 0x15882A4EC477D569;
constexpr std::uint64_t kStopFireInRange = 0x42BDE8F724C70DB8;
constexpr std::uint64_t kSetGameplayCamShakeAmplitude = 0x3B5BB7C7A8F1CA0A;
constexpr std::uint64_t kStopGameplayCamShaking = 0x6F049A061F21BC2D;
constexpr std::uint64_t kAnimpostfxStopAll = 0xB39B02DE99A9F5F2;
constexpr std::uint64_t kClearTimecycleModifier = 0x29CB6E04F1C0B50D;
constexpr std::uint64_t kSetTimecycleModifierStrength = 0x3AB3C0C80248B363;
constexpr std::uint64_t kSkipRadioForward = 0x71D163DA92244226;
constexpr std::uint64_t kSetAllRandomPedsFleeThisFrame = 0xD0E214F52A3E6759;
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
constexpr std::uint64_t kClearPedBloodDamage = 0x5A5BA7E8701DD98A;
constexpr std::uint64_t kClearPedWetness = 0x255BC181638DF889;
constexpr std::uint64_t kSetPedMoveRateOverride = 0x5AF5C62EF7A407F0;
constexpr std::uint64_t kSetPedGravity = 0x495269F5600BB849;
constexpr std::uint64_t kSetVehicleFixed = 0x562E51A9867EED7D;
constexpr std::uint64_t kSetVehicleUndriveable = 0x8EC5D56B9177B454;
constexpr std::uint64_t kIsVehicleTyreBurst = 0x0522993D57192214;
constexpr std::uint64_t kSetVehicleTyreFixed = 0xE96DF8FD94B93678;
constexpr std::uint64_t kRefillAmmoInCurrentPedWeapon = 0x543FAA0BF5D54848;
constexpr std::uint64_t kGetBestPedWeapon = 0x7477751D7B7C1671;
constexpr std::uint64_t kGetMaxAmmoInClip = 0x15769D055C723003;
constexpr std::uint64_t kSetAmmoInClip = 0x29A34B68232D56CB;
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
constexpr std::uint64_t kMakePedDropWeapon = 0x1AFD2C98310B39A2;
constexpr std::uint64_t kRemoveAllPedAmmo = 0x14344DEBE47C3F21;
constexpr std::uint64_t kHidePedWeapons = 0x21C39C1303337791;
constexpr std::uint64_t kSetPedDropsWeaponsWhenDead = 0xE2E62E57B89518D3;
constexpr std::uint64_t kSetPedAmmoByType = 0xEE189281A02E1E0F;
constexpr std::uint64_t kGiveWeaponCollection = 0x338DA2FB7665FB50;
constexpr std::uint64_t kIsWeaponValid = 0xA30CCB4C6C838EE9;
constexpr std::uint64_t kHasPedGotWeapon = 0x770BD74372134FD0;
constexpr std::uint64_t kGetCurrentPedWeapon = 0x465FE2ABC5781BB4;
constexpr std::uint64_t kSetCurrentPedWeapon = 0xAB6883F352096D4D;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kSetVehicleEngineOn = 0x3465D18749B305EB;
constexpr std::uint64_t kReferenceVehicleFuelValue = 0x27AF2B2CB362AC7B;
constexpr std::uint64_t kSetVehicleEngineHealth = 0x74B9AB107423A466;
constexpr std::uint64_t kSetVehicleBodyHealth = 0x0D73985FAA33551B;
constexpr std::uint64_t kSetVehiclePetrolTankHealth = 0x1C4136B3954D6E71;
constexpr std::uint64_t kTaskJump = 0xFB1F984EF51BF79E;
constexpr std::uint64_t kSetPedAccuracy = 0xE2B62149851047A3;
constexpr std::uint64_t kSetPedSweat = 0xA69C82E0D84FBFA0;
constexpr std::uint64_t kStopEntityFire = 0x3BF3E1677C6F8AE2;
constexpr std::uint64_t kSetVehicleDoorsLocked = 0xF8A2AA2669087595;
constexpr std::uint64_t kSetVehicleFullbeam = 0x9408EC238C9C66B2;
constexpr std::uint64_t kSetVehicleTyreBurst = 0x7EBEF0D1E7E88C8D;
constexpr std::uint64_t kExplodeVehicle = 0x13A896288A231261;
constexpr std::uint64_t kSetVehiclePowerIncrease = 0xAD41E5E73182066B;
constexpr std::uint64_t kSetVehicleMaxSpeed = 0xD264EE6C33562751;
constexpr std::uint64_t kSetVehicleSteerBias = 0x1611B03C7B2551EE;
constexpr std::uint64_t kSetVehicleOwned = 0x12C6863A44A5C057;
constexpr std::uint64_t kSetVehicleStolen = 0x200DA36593CD037E;
constexpr std::uint64_t kSetPedCanBeKnockedOffVehicle = 0xE4B883B7859ACA96;
constexpr std::uint64_t kSetVehicleAlarm = 0xAF1B44ADE11A2AB3;
constexpr std::uint64_t kSetVehicleBurnout = 0x59D3075D3CDA5945;
constexpr std::uint64_t kSetVehicleHandbrake = 0x3B1668EF6E41AE51;
constexpr std::uint64_t kSetVehicleDoorOpen = 0x5B98DBEDAAF31C6D;
constexpr std::uint64_t kSetVehicleDoorsShut = 0xA4EE0DA55B00329B;
constexpr std::uint64_t kSetVehicleDoorBroken = 0x5E39287F699930DF;
constexpr std::uint64_t kSetVehicleLights = 0x6AD351829D60F5F1;
constexpr std::uint64_t kSetVehicleIndicatorLights = 0x1561A233A564614A;
constexpr std::uint64_t kSetVehicleInteriorLight = 0x0A0EB658A09199B2;
constexpr std::uint64_t kSetVehicleExtra = 0xADABD80B915ED8C2;
constexpr std::uint64_t kIsVehicleExtraTurnedOn = 0xDAE82BAE3137EEBD;
constexpr std::uint64_t kSetVehicleGravity = 0x588ADBCC60B33179;
constexpr std::uint64_t kSetVehicleDirtLevel = 0x116EA2F58A73CB9F;
constexpr std::uint64_t kGetEntityRotation = 0x3CD34B701F635079;
constexpr std::uint64_t kSetEntityRotation = 0x0121BBE16337CEB2;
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

struct NamedHash { std::uint32_t hash; const char* name; };
constexpr NamedHash kAmmoTypes[]{
    {0x743D4F54u, "AMMO_PISTOL"}, {0x0D05319Fu, "AMMO_RIFLE"}, {0x6C7D23B8u, "AMMO_SMG"},
    {0x90083D3Bu, "AMMO_SHOTGUN"}, {0x4C98087Bu, "AMMO_SNIPER"}, {0xF84B15C2u, "0xF84B15C2"},
    {0x64356159u, "AMMO_REVOLVER"}, {0x8328416Bu, "0x8328416B"}, {0x57BD498Fu, "0x57BD498F"},
    {0x6AA1343Fu, "AMMO_MG"}, {0x6D3194F3u, "0x6D3194F3"}, {0x2144350Eu, "0x2144350E"},
    {0x5633F9D5u, "AMMO_MOLOTOV"}, {0x785B097Bu, "0x785B097B"}, {0x7BCB8955u, "0x7BCB8955"},
    {0x7EE6CAA1u, "0x7EE6CAA1"}, {0x9AAA64ACu, "0x9AAA64AC"},
};
constexpr NamedHash kWeaponCollections[]{
    {0x066532DDu, "LoadOut"}, {0xAFEF2A99u, "loadout_default"}, {0x8DB35C42u, "0x8DB35C42"},
    {0xADBC0C67u, "0xADBC0C67"}, {0x9D5558E1u, "fists_or_knife"}, {0x34C4B39Fu, "0x34C4B39F"},
    {0x8085641Cu, "0x8085641C"}, {0xF2B974F6u, "0xF2B974F6"}, {0x3B8F078Au, "MELEE"},
    {0x9311DED4u, "0x9311DED4"}, {0x836BDE17u, "0x836BDE17"}, {0x6741638Eu, "0x6741638E"},
    {0xA44FE437u, "0xA44FE437"}, {0x514C6E15u, "0x514C6E15"}, {0xAD8484F0u, "0xAD8484F0"},
    {0xF522A594u, "0xF522A594"}, {0x1C4D8EFBu, "0x1C4D8EFB"}, {0x70485B49u, "0x70485B49"},
    {0x73AE481Au, "0x73AE481A"}, {0x42602354u, "0x42602354"}, {0xA0C88F2Du, "0xA0C88F2D"},
    {0xB7180766u, "0xB7180766"}, {0xD7708FADu, "0xD7708FAD"}, {0xEDB7C986u, "0xEDB7C986"},
    {0x0CA721B8u, "0x0CA721B8"}, {0xC2BB4AFAu, "Equip"}, {0xA56B09F2u, "0xA56B09F2"},
    {0xF739D07Eu, "0xF739D07E"}, {0x8C646009u, "0x8C646009"}, {0x931119C0u, "0x931119C0"},
    {0xE4DF46D5u, "DEFAULT"},
};
constexpr std::uint32_t kReferenceWeaponHashes[]{
    0x5595784Fu, 0x5875B5DCu, 0x9C7767FEu, 0x9F8BDBF9u, 0x9B877501u, 0x298D4E30u,
    0xEBA4BBDEu, 0xD17E2826u, 0x74FBF8D2u, 0x0555971Du, 0xF238661Cu, 0x5AAE9333u,
    0x13A8DC79u, 0x25EAE03Cu, 0x59AF43D5u, 0xF591E1D5u, 0x0208AC5Fu, 0x1D1EABBBu,
    0x2B14D923u, 0x6D3C24F6u, 0xD39BACD9u, 0xE9578D10u, 0x241C85A2u, 0x517AB3F0u,
    0x25DCBACCu, 0x5DD5E66Du, 0xA0F6D6A7u, 0x362C337Eu, 0x6EE185ACu, 0xA120AF7Bu,
    0xA6023444u, 0xF6F083A9u, 0x163B0DF6u, 0x29E48687u, 0x2F824957u, 0x4E585B87u,
    0x6B992EEEu, 0x85E41350u, 0xCECD88ABu, 0x1F1A340Cu, 0x817F229Bu, 0x42A2194Au,
    0x6AF53031u, 0x82ACE2D4u, 0xC24E18BFu, 0xF2FB85F4u,
};
struct WeaponCollectionScan {
    native_invoker::Ped ped{};
    std::int32_t index{-1};
    std::int32_t best{-1};
    std::int32_t best_count{-1};
    ULONGLONG next{};
    bool active{};
};
WeaponCollectionScan g_weapon_collection_scan;
std::atomic<bool> g_weapon_collection_scan_pending{};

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
std::atomic<bool> g_one_shot_kill_enabled{};
std::atomic<bool> g_teleport_gun_enabled{};
struct ShotProbe {
    std::int32_t handle{};
    std::uint32_t result_frames{};
    native_invoker::Ped ped{};
};
ShotProbe g_shot_probe;
std::uint64_t g_shot_frame{};
std::uint64_t g_last_shot_frame{};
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

std::atomic<float> g_move_rate_multiplier{1.5f};
std::atomic<bool> g_fast_run_enabled{};
std::atomic<bool> g_fast_run_pending{};
native_invoker::Ped g_fast_run_ped{};
std::atomic<bool> g_no_gravity_enabled{};
std::atomic<bool> g_no_gravity_pending{};
native_invoker::Ped g_no_gravity_ped{};
std::atomic<bool> g_vehicle_no_gravity_enabled{};
std::atomic<bool> g_vehicle_no_gravity_pending{};
native_invoker::Entity g_no_gravity_vehicle{};
bool g_vehicle_burnout_enabled{};
native_invoker::Entity g_vehicle_burnout_target{};
ULONGLONG g_vehicle_burnout_last_apply{};
std::atomic<bool> g_infinite_ammo_enabled{};
native_invoker::Ped g_infinite_ammo_ped{};
ULONGLONG g_infinite_ammo_last_apply{};
std::atomic<bool> g_infinite_focus_enabled{};
native_invoker::Ped g_infinite_focus_ped{};
ULONGLONG g_infinite_focus_last_apply{};
std::atomic<bool> g_reference_infinite_ammo_enabled{};
native_invoker::Ped g_reference_infinite_ammo_ped{};
ULONGLONG g_reference_infinite_ammo_last_apply{};
std::atomic<bool> g_auto_refill_enabled{};
ULONGLONG g_auto_refill_last_apply{};
std::atomic<bool> g_all_ammo_enabled{};
ULONGLONG g_all_ammo_last_refill{};
ULONGLONG g_all_ammo_last_reserve{};
std::atomic<bool> g_keep_weapons_on_death_enabled{};
native_invoker::Ped g_keep_weapons_on_death_ped{};
ULONGLONG g_keep_weapons_on_death_last_apply{};
std::atomic<bool> g_keep_vitals_enabled{};
ULONGLONG g_keep_vitals_last_apply{};
std::atomic<bool> g_random_peds_flee_enabled{};
std::atomic<bool> g_drunk_effect_enabled{};
std::atomic<bool> g_auto_walk_enabled{};
std::atomic<ULONGLONG> g_auto_walk_next_apply{};
std::atomic<bool> g_special_ability_disabled{};
native_invoker::Ped g_special_ability_disabled_ped{};
ULONGLONG g_special_ability_next_apply{};
native_invoker::Ped g_drunk_effect_ped{};
std::atomic<bool> g_first_person_enabled{};
constexpr auto kPlayerPolicyCount = 3;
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
std::atomic<float> g_vehicle_boost_speed{40.0f};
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

// Script thread. Refilling the magazine while the ped shoots or reloads restarts the reload: a pump
// shotgun loads shell by shell, so holding the trigger with a 250 ms refill only ever reloaded.
bool magazine_refill_safe(native_invoker::Ped ped) {
    if (native_invoker::find_handler(kIsPedReloading) &&
        native_invoker::invoke<bool>(kIsPedReloading, ped)) return false;
    return !(native_invoker::find_handler(kIsPedShooting) && native_invoker::invoke<bool>(kIsPedShooting, ped));
}

std::uint64_t player_policy_hash(PlayerPolicy policy) noexcept {
    switch (policy) {
    case PlayerPolicy::DisableWanted: return kDisablePlayerWantedLevel;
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
        ", status=" + i18n::utf8(i18n::Language::English, result));
    report_status(result);
    g_weapon_acquisition.reset();
    g_weapon_acquisition_pending.store(false, std::memory_order_release);
}

void tick_weapon_collection_scan() {
    auto& scan = g_weapon_collection_scan;
    if (!scan.active) return;
    const auto now = GetTickCount64();
    if (now < scan.next) return;
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid() || !(ped == scan.ped) || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        gta6master_log::write("Weapon collection scan stopped because the player entity changed or became invalid.");
        scan = {};
        g_weapon_collection_scan_pending.store(false, std::memory_order_release);
        return;
    }

    if (scan.index >= 0 && scan.index < static_cast<std::int32_t>(std::size(kWeaponCollections))) {
        std::int32_t count{};
        for (const auto weapon : kReferenceWeaponHashes)
            if (native_invoker::invoke<bool>(kHasPedGotWeapon, ped, weapon, std::int32_t{0}, false)) ++count;
        gta6master_log::write("Weapon collection scan observed " +
            std::string(kWeaponCollections[scan.index].name) + " with " + std::to_string(count) + " listed weapons.");
        if (count > scan.best_count) {
            scan.best_count = count;
            scan.best = scan.index;
        }
    }

    ++scan.index;
    while (scan.index < static_cast<std::int32_t>(std::size(kWeaponCollections)) &&
        kWeaponCollections[scan.index].hash == 0x066532DDu) ++scan.index;
    if (scan.index < static_cast<std::int32_t>(std::size(kWeaponCollections))) {
        native_invoker::invoke<void>(kGiveWeaponCollection, ped,
            kWeaponCollections[scan.index].hash, std::uint32_t{0x066532DD});
        scan.next = now + 5000;
        return;
    }

    if (scan.best >= 0) {
        native_invoker::invoke<void>(kGiveWeaponCollection, ped,
            kWeaponCollections[scan.best].hash, std::uint32_t{0x066532DD});
        gta6master_log::write("Largest weapon collection applied: " +
            std::string(kWeaponCollections[scan.best].name) + " with " + std::to_string(scan.best_count) +
            " listed weapons.");
    }
    scan = {};
    g_weapon_collection_scan_pending.store(false, std::memory_order_release);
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

bool shooting_modifiers_native_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kIsPedShooting,
        kGetEntityCoords, kGetFinalRenderedCamCoord, kStartExpensiveShapeTest,
        kGetShapeTestResult, kSetEntityHealth, kSetEntityCoords});
}

void tick_shooting_modifiers() noexcept {
    ++g_shot_frame;
    const bool one_shot = g_one_shot_kill_enabled.load(std::memory_order_acquire);
    const bool teleport = g_teleport_gun_enabled.load(std::memory_order_acquire);
    if (!one_shot && !teleport) {
        g_shot_probe = {};
        return;
    }
    if (!shooting_modifiers_native_available()) return;

    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
        g_shot_probe = {};
        return;
    }
    if (g_shot_probe.handle && !(ped == g_shot_probe.ped)) g_shot_probe = {};
    if (g_shot_probe.handle) {
        std::int32_t hit{};
        NativeVector3 end_position{}, surface_normal{};
        native_invoker::Entity hit_entity{};
        const auto state = native_invoker::invoke<std::int32_t>(kGetShapeTestResult,
            g_shot_probe.handle, reinterpret_cast<std::uint64_t>(&hit),
            reinterpret_cast<std::uint64_t>(&end_position),
            reinterpret_cast<std::uint64_t>(&surface_normal),
            reinterpret_cast<std::uint64_t>(&hit_entity), false);
        if (state != 2 && ++g_shot_probe.result_frames < 8) return;
        g_shot_probe = {};
        if (state != 2 || !hit || !std::isfinite(end_position.x) ||
            !std::isfinite(end_position.y) || !std::isfinite(end_position.z)) return;
        if (one_shot && hit_entity.IsValid() && !(hit_entity == ped) &&
            native_invoker::invoke<bool>(kDoesEntityExist, hit_entity)) {
            native_invoker::invoke<void>(kSetEntityHealth, hit_entity, std::int32_t{0}, ped, false, false);
        }
        if (teleport && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            native_invoker::invoke<void>(kSetEntityCoords, ped,
                NativeVector3{end_position.x, end_position.y, end_position.z + 1.0f, 0.0f},
                false, false, false, false, -1.0f);
        }
        return;
    }
    if (!native_invoker::invoke<bool>(kIsPedShooting, ped) ||
        (g_last_shot_frame && g_shot_frame - g_last_shot_frame < 6)) return;

    const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
    const auto camera = native_invoker::invoke<NativeVector3>(kGetFinalRenderedCamCoord);
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
        !std::isfinite(camera.x) || !std::isfinite(camera.y) || !std::isfinite(camera.z)) return;
    NativeVector3 from{position.x, position.y, position.z + 0.6f, 0.0f};
    const float camera_length = std::sqrt(camera.x * camera.x + camera.y * camera.y + camera.z * camera.z);
    NativeVector3 direction{};
    if (camera_length > 0.5f && camera_length < 1.5f) {
        direction = {camera.x / camera_length, camera.y / camera_length, camera.z / camera_length, 0.0f};
    } else {
        const NativeVector3 delta{from.x - camera.x, from.y - camera.y, from.z - camera.z, 0.0f};
        const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (!std::isfinite(length) || length < 0.01f) return;
        direction = {delta.x / length, delta.y / length, delta.z / length, 0.0f};
    }
    const NativeVector3 start{from.x + direction.x, from.y + direction.y, from.z + direction.z, 0.0f};
    const NativeVector3 end{from.x + direction.x * 150.0f,
        from.y + direction.y * 150.0f, from.z + direction.z * 150.0f, 0.0f};
    g_last_shot_frame = g_shot_frame;
    const auto handle = native_invoker::invoke<std::int32_t>(kStartExpensiveShapeTest,
        start, end, std::int32_t{31}, ped, std::int32_t{0});
    if (handle) g_shot_probe = {handle, 0, ped};
}

void stop_vehicle_burnout() noexcept {
    if (g_vehicle_burnout_target.IsValid() &&
        native_invoker::find_handler(kSetVehicleBurnout) &&
        native_invoker::invoke<bool>(kDoesEntityExist, g_vehicle_burnout_target)) {
        native_invoker::invoke<void>(kSetVehicleBurnout, g_vehicle_burnout_target, false);
    }
    g_vehicle_burnout_enabled = false;
    g_vehicle_burnout_target = {};
    g_vehicle_burnout_last_apply = 0;
}

void tick_vehicle_burnout() noexcept {
    if (!g_vehicle_burnout_enabled || g_stopping) return;

    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    const auto vehicle = ped.IsValid() ?
        native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false) :
        native_invoker::Entity{};
    if (!vehicle.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, vehicle)) {
        stop_vehicle_burnout();
        return;
    }

    const auto now = GetTickCount64();
    const bool target_changed = !(vehicle == g_vehicle_burnout_target);
    if (target_changed && g_vehicle_burnout_target.IsValid() &&
        native_invoker::invoke<bool>(kDoesEntityExist, g_vehicle_burnout_target)) {
        native_invoker::invoke<void>(kSetVehicleBurnout, g_vehicle_burnout_target, false);
    }
    if (target_changed || now - g_vehicle_burnout_last_apply >= 750) {
        native_invoker::invoke<void>(kSetVehicleBurnout, vehicle, true);
        g_vehicle_burnout_target = vehicle;
        g_vehicle_burnout_last_apply = now;
    }
}

} // namespace

bool queue_busy() noexcept {
    return vehicle_spawn::unlock_pending() || vehicle_spawn::busy() || player_progress::cash_busy() ||
        trainer_features::teleport_busy() || g_player_action_pending.load(std::memory_order_acquire);
}

bool queue_action(Text queued_status, std::function<Text()> action) {
    if (vehicle_spawn::unlock_pending()) {
        g_status.store(Text::VehicleUnlockPending, std::memory_order_release);
        return false;
    }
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
            gta6master_log::write(i18n::utf8(i18n::Language::English, result));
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
                started ? i18n::utf8(i18n::Language::English, result) : "teleport did not start");
            gta6master_log::write(details);
            g_auto_waypoint_last_target = attempt.target;
            g_auto_waypoint_attempt.reset();
        } else {
            attempt.retry_at = now + kAutoWaypointRetryDelay;
            std::snprintf(details, sizeof(details),
                "Auto waypoint: teleport to (%.2f, %.2f) did not arrive (%s); retrying (attempt %u of %u).",
                attempt.target.x, attempt.target.y,
                started ? i18n::utf8(i18n::Language::English, result) : "teleport did not start",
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
    vehicle_paint::tick();
    player_progress::tick();
    fitness_features::tick();
    cheat_features::tick();
    builtin_cheats::tick();
    ride_skip::tick();
    scooter_bros::tick();
    scooter_delivery::tick();
    bret_pickup::tick();
    bret_lucia::tick();
    mission_save::tick();
    tool_unlocks::tick();
    pns_unlocks::tick();
    loadout_anywhere::tick();
    trainer_features::tick();
    tick_shooting_modifiers();
    tick_auto_waypoint();
    tick_weapon_acquisition();
    tick_weapon_collection_scan();
    tick_vehicle_burnout();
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
    if (!g_stopping && g_special_ability_disabled.load(std::memory_order_acquire)) {
        const auto now = GetTickCount64();
        if (now >= g_special_ability_next_apply &&
            native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kDoesEntityExist) &&
            native_invoker::find_handler(kSpecialAbilitySetDisabled)) {
            const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
            if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
                if (g_special_ability_disabled_ped.IsValid() && !(ped == g_special_ability_disabled_ped) &&
                    native_invoker::invoke<bool>(kDoesEntityExist, g_special_ability_disabled_ped))
                    native_invoker::invoke<void>(kSpecialAbilitySetDisabled, g_special_ability_disabled_ped,
                        std::int32_t{0}, false);
                native_invoker::invoke<void>(kSpecialAbilitySetDisabled, ped, std::int32_t{0}, true);
                g_special_ability_disabled_ped = ped;
            }
            g_special_ability_next_apply = now + 750;
        }
    } else if (g_special_ability_disabled_ped.IsValid() &&
        native_invoker::find_handler(kDoesEntityExist) && native_invoker::find_handler(kSpecialAbilitySetDisabled)) {
        if (native_invoker::invoke<bool>(kDoesEntityExist, g_special_ability_disabled_ped))
            native_invoker::invoke<void>(kSpecialAbilitySetDisabled, g_special_ability_disabled_ped,
                std::int32_t{0}, false);
        g_special_ability_disabled_ped = {};
        g_special_ability_next_apply = 0;
    }
    if (!g_stopping && g_auto_walk_enabled.load(std::memory_order_acquire)) {
        const auto now = GetTickCount64();
        if (now >= g_auto_walk_next_apply.load(std::memory_order_acquire) &&
            native_invoker::find_handler(kSimulatePlayerInputGait) &&
            native_invoker::find_handler(kGetPlayerIndex)) {
            native_invoker::invoke<void>(kSimulatePlayerInputGait,
                native_invoker::invoke<std::int32_t>(kGetPlayerIndex), 1.0f, std::int32_t{1000}, 0.0f, false, false);
            g_auto_walk_next_apply.store(now + 750, std::memory_order_release);
        }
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
    if (!g_stopping && g_random_peds_flee_enabled.load(std::memory_order_acquire) &&
        native_invoker::find_handler(kSetAllRandomPedsFleeThisFrame)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (ped.IsValid()) native_invoker::invoke<void>(kSetAllRandomPedsFleeThisFrame, ped);
    }
    if (!g_stopping && g_fast_run_enabled.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            if (g_fast_run_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, g_fast_run_ped))
                native_invoker::invoke<void>(kSetPedMoveRateOverride, g_fast_run_ped, 1.0f);
            g_fast_run_ped = {};
        } else {
            if (g_fast_run_ped.IsValid() && !(ped == g_fast_run_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_fast_run_ped))
                native_invoker::invoke<void>(kSetPedMoveRateOverride, g_fast_run_ped, 1.0f);
            native_invoker::invoke<void>(kSetPedMoveRateOverride, ped,
                g_move_rate_multiplier.load(std::memory_order_acquire));
            g_fast_run_ped = ped;
        }
    }
    if (!g_stopping && g_no_gravity_enabled.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            if (g_no_gravity_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_ped))
                native_invoker::invoke<void>(kSetPedGravity, g_no_gravity_ped, true);
            g_no_gravity_ped = {};
        } else {
            if (g_no_gravity_ped.IsValid() && !(ped == g_no_gravity_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_ped))
                native_invoker::invoke<void>(kSetPedGravity, g_no_gravity_ped, true);
            native_invoker::invoke<void>(kSetPedGravity, ped, false);
            g_no_gravity_ped = ped;
        }
    }
    if (!g_stopping && g_vehicle_no_gravity_enabled.load(std::memory_order_acquire)) {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        const auto vehicle = ped.IsValid() ?
            native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false) : native_invoker::Entity{};
        if (!vehicle.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, vehicle)) {
            if (g_no_gravity_vehicle.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_vehicle))
                native_invoker::invoke<void>(kSetVehicleGravity, g_no_gravity_vehicle, true);
            g_no_gravity_vehicle = {};
        } else {
            if (g_no_gravity_vehicle.IsValid() && !(vehicle == g_no_gravity_vehicle) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_vehicle))
                native_invoker::invoke<void>(kSetVehicleGravity, g_no_gravity_vehicle, true);
            native_invoker::invoke<void>(kSetVehicleGravity, vehicle, false);
            g_no_gravity_vehicle = vehicle;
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
    if (!g_stopping && g_auto_refill_enabled.load(std::memory_order_acquire)) {
        const auto now = GetTickCount64();
        if (!g_auto_refill_last_apply || now - g_auto_refill_last_apply >= 750) {
            const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
            if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped) && magazine_refill_safe(ped))
                native_invoker::invoke<bool>(kRefillAmmoInCurrentPedWeapon, ped);
            g_auto_refill_last_apply = now;
        }
    }
    if (!g_stopping && g_all_ammo_enabled.load(std::memory_order_acquire)) {
        const auto now = GetTickCount64();
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            // The held weapon's magazine, often enough that firing never runs dry. With the infinite clip
            // flag on the magazine never empties, so it isn't refilled at all (see magazine_refill_safe).
            if (now - g_all_ammo_last_refill >= 250) {
                if (!g_infinite_ammo_enabled.load(std::memory_order_acquire) && magazine_refill_safe(ped))
                    native_invoker::invoke<bool>(kRefillAmmoInCurrentPedWeapon, ped);
                g_all_ammo_last_refill = now;
            }
            // Every ammo type's reserve, so weapons not in hand are full when drawn.
            if (now - g_all_ammo_last_reserve >= 1000) {
                for (const auto& ammo : kAmmoTypes)
                    native_invoker::invoke<void>(kSetPedAmmoByType, ped, ammo.hash, std::int32_t{9999}, std::uint32_t{0});
                g_all_ammo_last_reserve = now;
            }
        }
    }
    if (g_keep_weapons_on_death_enabled.load(std::memory_order_acquire)) {
        const auto now = GetTickCount64();
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            if (g_keep_weapons_on_death_ped.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_keep_weapons_on_death_ped))
                native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead,
                    g_keep_weapons_on_death_ped, std::int32_t{0}, true);
            g_keep_weapons_on_death_ped = {};
        } else if (!(ped == g_keep_weapons_on_death_ped) ||
            now - g_keep_weapons_on_death_last_apply >= 750) {
            if (g_keep_weapons_on_death_ped.IsValid() && !(ped == g_keep_weapons_on_death_ped) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_keep_weapons_on_death_ped))
                native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead,
                    g_keep_weapons_on_death_ped, std::int32_t{0}, true);
            native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead, ped, std::int32_t{0}, false);
            g_keep_weapons_on_death_ped = ped;
            g_keep_weapons_on_death_last_apply = now;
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
        g_one_shot_kill_enabled.store(false, std::memory_order_release);
        g_teleport_gun_enabled.store(false, std::memory_order_release);
        g_shot_probe = {};
        g_auto_waypoint_enabled.store(false, std::memory_order_release);
        g_auto_waypoint_reset_requested.store(true, std::memory_order_release);
        g_auto_walk_enabled.store(false, std::memory_order_release);
        g_auto_walk_next_apply.store(0, std::memory_order_release);
        g_special_ability_disabled.store(false, std::memory_order_release);
        if (g_special_ability_disabled_ped.IsValid() &&
            native_invoker::find_handler(kDoesEntityExist) &&
            native_invoker::find_handler(kSpecialAbilitySetDisabled) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_special_ability_disabled_ped))
            native_invoker::invoke<void>(kSpecialAbilitySetDisabled, g_special_ability_disabled_ped,
                std::int32_t{0}, false);
        g_special_ability_disabled_ped = {};
        g_special_ability_next_apply = 0;
        stop_vehicle_burnout();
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
        if (g_fast_run_enabled.exchange(false, std::memory_order_acq_rel) &&
            g_fast_run_ped.IsValid() && native_invoker::find_handler(kSetPedMoveRateOverride) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_fast_run_ped))
            native_invoker::invoke<void>(kSetPedMoveRateOverride, g_fast_run_ped, 1.0f);
        g_fast_run_ped = {};
        g_fast_run_pending.store(false, std::memory_order_release);
        if (g_no_gravity_enabled.exchange(false, std::memory_order_acq_rel) &&
            g_no_gravity_ped.IsValid() && native_invoker::find_handler(kSetPedGravity) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_ped))
            native_invoker::invoke<void>(kSetPedGravity, g_no_gravity_ped, true);
        g_no_gravity_pending.store(false, std::memory_order_release);
        g_no_gravity_ped = {};
        if (g_vehicle_no_gravity_enabled.exchange(false, std::memory_order_acq_rel) &&
            g_no_gravity_vehicle.IsValid() && native_invoker::find_handler(kSetVehicleGravity) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_vehicle))
            native_invoker::invoke<void>(kSetVehicleGravity, g_no_gravity_vehicle, true);
        g_vehicle_no_gravity_pending.store(false, std::memory_order_release);
        g_no_gravity_vehicle = {};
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
        g_auto_refill_enabled.store(false, std::memory_order_release);
        g_auto_refill_last_apply = 0;
        g_all_ammo_enabled.store(false, std::memory_order_release);
        g_all_ammo_last_refill = 0;
        g_all_ammo_last_reserve = 0;
        g_keep_weapons_on_death_enabled.store(false, std::memory_order_release);
        if (g_keep_weapons_on_death_ped.IsValid() && native_invoker::find_handler(kDoesEntityExist) &&
            native_invoker::find_handler(kSetPedDropsWeaponsWhenDead) &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_keep_weapons_on_death_ped))
            native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead,
                g_keep_weapons_on_death_ped, std::int32_t{0}, true);
        g_keep_weapons_on_death_ped = {};
        g_keep_weapons_on_death_last_apply = 0;
        g_keep_vitals_enabled.store(false, std::memory_order_release);
        g_keep_vitals_last_apply = 0;
        g_random_peds_flee_enabled.store(false, std::memory_order_release);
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
        vehicle_paint::shutdown();
        trainer_features::restore();
        player_progress::shutdown();
        fitness_features::shutdown();
        // builtin_cheats first: switching a slot cheat off needs the cheat manager that
        // cheat_features::shutdown() forgets.
        builtin_cheats::shutdown();
        cheat_features::shutdown();
        ride_skip::shutdown();
        scooter_bros::shutdown();
        scooter_delivery::shutdown();
        bret_pickup::shutdown();
        bret_lucia::shutdown();
        mission_save::shutdown();
        tool_unlocks::shutdown();
        pns_unlocks::shutdown();
        loadout_anywhere::shutdown();
        g_weapon_acquisition.reset();
        g_weapon_acquisition_pending.store(false, std::memory_order_release);
        g_weapon_collection_scan = {};
        g_weapon_collection_scan_pending.store(false, std::memory_order_release);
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
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleEngineOn, kSetVehicleDirtLevel,
        kGetEntityRotation, kSetEntityRotation});
}

bool set_vehicle_engine(bool enabled) {
    if (!vehicle_controls_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [enabled](auto vehicle) {
        native_invoker::invoke<void>(kSetVehicleEngineOn, vehicle, enabled, true, false);
        return Text::VehicleActionSent;
    });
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

bool vehicle_handbrake_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleHandbrake});
}

bool vehicle_burnout_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleBurnout});
}

bool vehicle_alarm_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleAlarm});
}

bool vehicle_seatbelt_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetPedCanBeKnockedOffVehicle});
}

bool set_vehicle_handbrake(bool enabled) {
    if (!vehicle_handbrake_available()) return false;
    return queue_vehicle_action(Text::VehicleHandbrakeQueued, [enabled](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleHandbrake, vehicle, enabled);
        return enabled ? Text::VehicleHandbrakeEnabled : Text::VehicleHandbrakeDisabled;
    });
}

bool set_vehicle_burnout(bool enabled) {
    if (!vehicle_burnout_available()) return false;
    return queue_vehicle_action(Text::VehicleBurnoutQueued, [enabled](native_invoker::Entity vehicle) {
        if (!enabled) {
            if (g_vehicle_burnout_target.IsValid() && !(vehicle == g_vehicle_burnout_target) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_vehicle_burnout_target)) {
                native_invoker::invoke<void>(kSetVehicleBurnout, g_vehicle_burnout_target, false);
            }
            native_invoker::invoke<void>(kSetVehicleBurnout, vehicle, false);
            g_vehicle_burnout_enabled = false;
            g_vehicle_burnout_target = {};
            g_vehicle_burnout_last_apply = 0;
        } else {
            if (g_vehicle_burnout_target.IsValid() && !(vehicle == g_vehicle_burnout_target) &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_vehicle_burnout_target)) {
                native_invoker::invoke<void>(kSetVehicleBurnout, g_vehicle_burnout_target, false);
            }
            native_invoker::invoke<void>(kSetVehicleBurnout, vehicle, true);
            g_vehicle_burnout_enabled = true;
            g_vehicle_burnout_target = vehicle;
            g_vehicle_burnout_last_apply = GetTickCount64();
        }
        return enabled ? Text::VehicleBurnoutEnabled : Text::VehicleBurnoutDisabled;
    });
}

bool set_vehicle_alarm(bool enabled) {
    if (!vehicle_alarm_available()) return false;
    return queue_vehicle_action(Text::VehicleAlarmQueued, [enabled](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleAlarm, vehicle, enabled);
        return enabled ? Text::VehicleAlarmEnabled : Text::VehicleAlarmDisabled;
    });
}

bool set_vehicle_seatbelt(bool enabled) {
    if (!vehicle_seatbelt_available()) return false;
    return queue_player_action("Seatbelt", Text::VehicleSeatbeltQueued, [enabled](native_invoker::Ped ped) {
        const auto vehicle = native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false);
        if (!vehicle.IsValid()) return Text::VehicleRequired;
        native_invoker::invoke<void>(kSetPedCanBeKnockedOffVehicle, ped, enabled ? 1 : 0);
        return enabled ? Text::VehicleSeatbeltEnabled : Text::VehicleSeatbeltDisabled;
    });
}

bool vehicle_lights_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleLights});
}

bool set_vehicle_lights(int mode) {
    if (mode < 0 || mode > 3 || !vehicle_lights_available()) return false;
    return queue_vehicle_action(Text::VehicleLightsQueued, [mode](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleLights, vehicle, mode);
        return Text::VehicleLightsSent;
    });
}

bool vehicle_doors_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn,
        kSetVehicleDoorOpen, kSetVehicleDoorsShut});
}

bool open_vehicle_doors() {
    if (!vehicle_doors_available()) return false;
    return queue_vehicle_action(Text::VehicleDoorsQueued, [](native_invoker::Entity vehicle) {
        for (std::int32_t door = 0; door < 6; ++door)
            native_invoker::invoke<void>(kSetVehicleDoorOpen, vehicle, door, false, true);
        return Text::VehicleDoorsOpened;
    });
}

bool close_vehicle_doors() {
    if (!vehicle_doors_available()) return false;
    return queue_vehicle_action(Text::VehicleDoorsQueued, [](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleDoorsShut, vehicle, true);
        return Text::VehicleDoorsClosed;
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

bool vehicle_hazards_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleIndicatorLights});
}

bool vehicle_interior_light_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleInteriorLight});
}

bool set_vehicle_hazards(bool enabled) {
    if (!vehicle_hazards_available()) return false;
    return queue_vehicle_action(Text::VehicleHazardsQueued, [enabled](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleIndicatorLights, vehicle, false, enabled);
        native_invoker::invoke<void>(kSetVehicleIndicatorLights, vehicle, true, enabled);
        return enabled ? Text::VehicleHazardsEnabled : Text::VehicleHazardsDisabled;
    });
}

bool set_vehicle_interior_light(bool enabled) {
    if (!vehicle_interior_light_available()) return false;
    return queue_vehicle_action(Text::VehicleInteriorLightQueued, [enabled](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleInteriorLight, vehicle, enabled);
        return enabled ? Text::VehicleInteriorLightEnabled : Text::VehicleInteriorLightDisabled;
    });
}

bool vehicle_boost_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleForwardSpeed});
}

void set_vehicle_boost_speed(float speed) noexcept {
    if (std::isfinite(speed)) g_vehicle_boost_speed.store(std::clamp(speed, 5.0f, 150.0f));
}

bool boost_current_vehicle() {
    if (!vehicle_boost_available()) return false;
    return queue_vehicle_action(Text::VehicleBoostQueued, [](auto vehicle) {
        const auto speed = g_vehicle_boost_speed.load(std::memory_order_acquire);
        native_invoker::invoke<void>(kSetVehicleForwardSpeed, vehicle, speed, false);
        return Text::VehicleBoostSent;
    });
}

bool stop_current_vehicle() {
    if (!vehicle_boost_available()) return false;
    return queue_vehicle_action(Text::VehicleStopQueued, [](auto vehicle) {
        native_invoker::invoke<void>(kSetVehicleForwardSpeed, vehicle, 0.0f, false);
        return Text::VehicleStopSent;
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

bool launch_vehicle_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetEntityVelocity});
}

bool launch_current_vehicle() {
    if (!launch_vehicle_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetEntityVelocity, vehicle, NativeVector3{0.0f, 0.0f, 25.0f, 0.0f});
        return Text::ActionSent;
    });
}

bool vehicle_extra_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn,
        kIsVehicleExtraTurnedOn, kSetVehicleExtra});
}

bool toggle_vehicle_extra(int extra_id) {
    constexpr int maximum_extra_id = 14;
    if (extra_id < 0 || extra_id > maximum_extra_id || !vehicle_extra_available()) return false;
    return queue_vehicle_action(Text::VehicleExtraQueued, [extra_id](native_invoker::Entity vehicle) {
        const bool was_enabled = native_invoker::invoke<bool>(kIsVehicleExtraTurnedOn, vehicle, extra_id);
        native_invoker::invoke<void>(kSetVehicleExtra, vehicle, extra_id, was_enabled);
        const bool is_enabled = native_invoker::invoke<bool>(kIsVehicleExtraTurnedOn, vehicle, extra_id);
        if (is_enabled == was_enabled) {
            gta6master_log::write("Vehicle extra toggle was not confirmed. extra_id=" +
                std::to_string(extra_id) + ", before=" + (was_enabled ? "on" : "off") +
                ", after=" + (is_enabled ? "on" : "off"));
            return Text::VehicleExtraUnconfirmed;
        }
        gta6master_log::write("Vehicle extra toggled and read back. extra_id=" +
            std::to_string(extra_id) + ", enabled=" + (is_enabled ? "yes" : "no"));
        return is_enabled ? Text::VehicleExtraEnabled : Text::VehicleExtraDisabled;
    });
}

bool vehicle_no_gravity_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kDoesEntityExist, kSetVehicleGravity});
}

bool vehicle_no_gravity_enabled() noexcept {
    return g_vehicle_no_gravity_enabled.load(std::memory_order_acquire);
}

bool vehicle_no_gravity_pending() noexcept {
    return g_vehicle_no_gravity_pending.load(std::memory_order_acquire);
}

bool set_vehicle_no_gravity_enabled(bool enabled) {
    if (!vehicle_no_gravity_available()) return false;
    bool expected = false;
    if (!g_vehicle_no_gravity_pending.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return false;
    if (enabled == g_vehicle_no_gravity_enabled.load(std::memory_order_acquire)) {
        g_vehicle_no_gravity_pending.store(false, std::memory_order_release);
        return true;
    }
    bool queued = false;
    if (enabled) {
        queued = queue_player_action("Vehicle no gravity", Text::VehicleNoGravityEnabling,
            [](native_invoker::Ped ped) {
                const auto vehicle = native_invoker::invoke<native_invoker::Entity>(
                    kGetVehiclePedIsIn, ped, false);
                if (!vehicle.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, vehicle))
                    return Text::VehicleRequired;
                g_no_gravity_vehicle = vehicle;
                g_vehicle_no_gravity_enabled.store(true, std::memory_order_release);
                g_vehicle_no_gravity_pending.store(false, std::memory_order_release);
                return Text::VehicleNoGravityEnabled;
            });
    } else {
        queued = queue_action(Text::VehicleNoGravityDisabling, [] {
            g_vehicle_no_gravity_enabled.store(false, std::memory_order_release);
            if (g_no_gravity_vehicle.IsValid() &&
                native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_vehicle))
                native_invoker::invoke<void>(kSetVehicleGravity, g_no_gravity_vehicle, true);
            g_no_gravity_vehicle = {};
            g_vehicle_no_gravity_pending.store(false, std::memory_order_release);
            return Text::VehicleNoGravityDisabled;
        });
    }
    if (!queued) g_vehicle_no_gravity_pending.store(false, std::memory_order_release);
    return queued;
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

bool auto_walk_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kGetPlayerIndex) &&
        native_invoker::find_handler(kSimulatePlayerInputGait);
}

bool auto_walk_enabled() noexcept {
    return g_auto_walk_enabled.load(std::memory_order_acquire);
}

bool set_auto_walk_enabled(bool enabled) noexcept {
    if (enabled && !auto_walk_available()) return false;
    g_auto_walk_enabled.store(enabled, std::memory_order_release);
    if (!enabled) g_auto_walk_next_apply.store(0, std::memory_order_release);
    return true;
}

bool special_ability_activate_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSpecialAbilityActivate});
}

bool activate_special_ability() {
    if (!special_ability_activate_available()) return false;
    return queue_player_action("Activate special ability", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSpecialAbilityActivate, ped, std::int32_t{0});
        return Text::ActionSent;
    });
}

bool special_ability_disable_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSpecialAbilitySetDisabled});
}

bool special_ability_disabled() noexcept {
    return g_special_ability_disabled.load(std::memory_order_acquire);
}

bool set_special_ability_disabled(bool disabled) noexcept {
    if (disabled && !special_ability_disable_available()) return false;
    g_special_ability_disabled.store(disabled, std::memory_order_release);
    return true;
}

bool shooting_modifiers_available() noexcept {
    return shooting_modifiers_native_available();
}

bool one_shot_kill_enabled() noexcept {
    return g_one_shot_kill_enabled.load(std::memory_order_acquire);
}

bool set_one_shot_kill_enabled(bool enabled) noexcept {
    if (enabled && !shooting_modifiers_available()) return false;
    g_one_shot_kill_enabled.store(enabled, std::memory_order_release);
    return true;
}

bool teleport_gun_enabled() noexcept {
    return g_teleport_gun_enabled.load(std::memory_order_acquire);
}

bool set_teleport_gun_enabled(bool enabled) noexcept {
    if (enabled && !shooting_modifiers_available()) return false;
    g_teleport_gun_enabled.store(enabled, std::memory_order_release);
    return true;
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

bool restore_health() {
    if (!health_available()) {
        g_status.store(Text::HealthUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Restore health", Text::HealthQueued, [](native_invoker::Ped ped) {
        const auto maximum = native_invoker::invoke<std::int32_t>(kGetEntityMaxHealth, ped, false);
        if (maximum <= 0) {
            update_health(std::nullopt);
            gta6master_log::write("Restore health failed: the player's maximum health is unavailable.");
            return Text::HealthFailed;
        }
        const auto before = native_invoker::invoke<std::int32_t>(kGetEntityHealth, ped);
        native_invoker::invoke<void>(kSetEntityHealth, ped, maximum,
            native_invoker::Entity{}, false, std::int32_t{0});
        const auto after = native_invoker::invoke<std::int32_t>(kGetEntityHealth, ped);
        update_health(PlayerHealth{after, maximum});
        gta6master_log::write("Restore health readback. before=" + std::to_string(before) +
            ", maximum=" + std::to_string(maximum) + ", after=" + std::to_string(after));
        return after >= maximum ? Text::HealthRestored : Text::HealthFailed;
    });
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

bool restore_vitals() {
    if (!vitals_available()) return false;
    return queue_player_action("Restore player vitals", Text::ActionQueued, [](native_invoker::Ped ped) {
        for (std::int32_t index = 0; index < 6; ++index) {
            const auto maximum = native_invoker::invoke<float>(kGetPedVitalMax, ped, index);
            if (std::isfinite(maximum) && maximum > 0.0f)
                native_invoker::invoke<void>(kSetPedVital, ped, maximum, index);
        }
        return Text::ActionSent;
    });
}

bool set_player_vital_available() noexcept { return vitals_available(); }

bool set_player_vital(std::int32_t index, float fraction) {
    if (index < 0 || index >= 6 || !std::isfinite(fraction) || fraction < 0.0f || fraction > 1.0f ||
        !vitals_available()) return false;
    return queue_player_action("Set player vital", Text::ActionQueued, [index, fraction](native_invoker::Ped ped) {
        const auto maximum = native_invoker::invoke<float>(kGetPedVitalMax, ped, index);
        if (!std::isfinite(maximum) || maximum <= 0.0f) return Text::ActionFailed;
        native_invoker::invoke<void>(kSetPedVital, ped, maximum * fraction, index);
        return Text::ActionSent;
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

bool world_clear_area_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetEntityCoords, kClearArea});
}

bool clear_area_around_player(float radius) {
    if (!std::isfinite(radius) || radius < 5.0f || radius > 300.0f || !world_clear_area_available())
        return false;
    return queue_player_action("Clear area around player", Text::ActionQueued, [radius](native_invoker::Ped ped) {
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
            return Text::ActionFailed;
        native_invoker::invoke<void>(kClearArea, position, radius, std::int32_t{0x0B5C0583});
        return Text::ActionSent;
    });
}

bool stop_fires_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetEntityCoords, kStopFireInRange});
}

bool stop_fires_around_player(float radius) {
    if (!std::isfinite(radius) || radius < 5.0f || radius > 300.0f || !stop_fires_available()) return false;
    return queue_player_action("Stop fires around player", Text::ActionQueued, [radius](native_invoker::Ped ped) {
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
            return Text::ActionFailed;
        native_invoker::invoke<void>(kStopFireInRange, position, radius);
        return Text::ActionSent;
    });
}

bool nearby_vehicle_actions_available() noexcept {
    return native_invoker::ready() && vehicle_spawn::nearby_vehicle_enumeration_available() &&
        native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kGetEntityCoords) &&
        native_invoker::find_handler(kDoesEntityExist);
}

bool repair_nearby_vehicles_available() noexcept {
    return nearby_vehicle_actions_available() && native_invoker::find_handler(kSetVehicleFixed);
}

bool launch_nearby_vehicles_available() noexcept {
    return nearby_vehicle_actions_available() && native_invoker::find_handler(kSetEntityVelocity);
}

bool explode_nearby_vehicles_available() noexcept {
    return nearby_vehicle_actions_available() && native_invoker::find_handler(kExplodeVehicle);
}

bool repair_nearby_vehicles(float radius) {
    if (!std::isfinite(radius) || radius < 5.0f || radius > 300.0f || !repair_nearby_vehicles_available())
        return false;
    return queue_action(Text::ActionQueued, [radius] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
        std::vector<native_invoker::Entity> vehicles;
        if (!vehicle_spawn::nearby_vehicles(position.x, position.y, position.z, radius, false, vehicles))
            return Text::ActionFailed;
        std::size_t repaired{};
        for (const auto vehicle : vehicles) {
            if (!native_invoker::invoke<bool>(kDoesEntityExist, vehicle)) continue;
            native_invoker::invoke<void>(kSetVehicleFixed, vehicle);
            ++repaired;
        }
        gta6master_log::write("Reference nearby-vehicle repair requested for " + std::to_string(repaired) +
            " vehicles.");
        return Text::ActionSent;
    });
}

bool launch_nearby_vehicles(float radius) {
    if (!std::isfinite(radius) || radius < 5.0f || radius > 300.0f || !launch_nearby_vehicles_available())
        return false;
    return queue_action(Text::ActionQueued, [radius] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
        std::vector<native_invoker::Entity> vehicles;
        if (!vehicle_spawn::nearby_vehicles(position.x, position.y, position.z, radius, true, vehicles))
            return Text::ActionFailed;
        std::size_t launched{};
        for (const auto vehicle : vehicles) {
            if (!native_invoker::invoke<bool>(kDoesEntityExist, vehicle)) continue;
            native_invoker::invoke<void>(kSetEntityVelocity, vehicle,
                NativeVector3{0.0f, 0.0f, 25.0f, 0.0f});
            ++launched;
        }
        gta6master_log::write("Reference nearby-vehicle launch requested for " + std::to_string(launched) +
            " vehicles.");
        return Text::ActionSent;
    });
}

bool explode_nearby_vehicles(float radius) {
    if (!std::isfinite(radius) || radius < 5.0f || radius > 300.0f || !explode_nearby_vehicles_available())
        return false;
    return queue_action(Text::ActionQueued, [radius] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
        std::vector<native_invoker::Entity> vehicles;
        if (!vehicle_spawn::nearby_vehicles(position.x, position.y, position.z, radius, true, vehicles))
            return Text::ActionFailed;
        std::size_t exploded{};
        for (const auto vehicle : vehicles) {
            if (!native_invoker::invoke<bool>(kDoesEntityExist, vehicle)) continue;
            native_invoker::invoke<void>(kExplodeVehicle, vehicle, true, false, native_invoker::Entity{});
            ++exploded;
        }
        gta6master_log::write("Reference nearby-vehicle explosion requested for " + std::to_string(exploded) +
            " vehicles.");
        return Text::ActionSent;
    });
}

bool set_camera_shake_available() noexcept {
    return handlers_available({kSetGameplayCamShakeAmplitude});
}

bool set_camera_shake(float amplitude) {
    if (!std::isfinite(amplitude) || amplitude < 0.0f || amplitude > 5.0f || !set_camera_shake_available())
        return false;
    return queue_action(Text::ActionQueued, [amplitude] {
        native_invoker::invoke<void>(kSetGameplayCamShakeAmplitude, amplitude);
        return Text::ActionSent;
    });
}

bool stop_camera_shaking() {
    if (!stop_camera_shaking_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        native_invoker::invoke<void>(kStopGameplayCamShaking, true);
        return Text::ActionSent;
    });
}

bool stop_camera_shaking_available() noexcept {
    return handlers_available({kStopGameplayCamShaking});
}

bool clear_screen_effects() {
    if (!clear_screen_effects_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        native_invoker::invoke<void>(kAnimpostfxStopAll);
        native_invoker::invoke<void>(kClearTimecycleModifier);
        return Text::ActionSent;
    });
}

bool clear_screen_effects_available() noexcept {
    return handlers_available({kAnimpostfxStopAll, kClearTimecycleModifier});
}

bool set_timecycle_strength_available() noexcept {
    return handlers_available({kSetTimecycleModifierStrength});
}

bool set_timecycle_strength(float strength) {
    if (!std::isfinite(strength) || strength < 0.0f || strength > 2.0f ||
        !set_timecycle_strength_available()) return false;
    return queue_action(Text::ActionQueued, [strength] {
        native_invoker::invoke<void>(kSetTimecycleModifierStrength, strength);
        return Text::ActionSent;
    });
}

bool skip_radio_station() {
    if (!skip_radio_station_available()) return false;
    return queue_action(Text::ActionQueued, [] {
        native_invoker::invoke<void>(kSkipRadioForward);
        return Text::ActionSent;
    });
}

bool skip_radio_station_available() noexcept {
    return handlers_available({kSkipRadioForward});
}

bool create_explosion_ahead_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetEntityCoords, kGetEntityForwardVector, kAddExplosion});
}

bool create_explosion_ahead(std::int32_t explosion_type) {
    if (explosion_type < 0 || explosion_type > 80 || !create_explosion_ahead_available()) return false;
    return queue_player_action("Create explosion ahead", Text::ActionQueued,
        [explosion_type](native_invoker::Ped ped) {
            const auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, ped, true);
            const auto forward = native_invoker::invoke<NativeVector3>(kGetEntityForwardVector, ped);
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
                !std::isfinite(forward.x) || !std::isfinite(forward.y) || !std::isfinite(forward.z))
                return Text::ActionFailed;
            NativeVector3 target{
                position.x + forward.x * 12.0f,
                position.y + forward.y * 12.0f,
                position.z + forward.z * 12.0f,
                0.0f};
            native_invoker::invoke<void>(kAddExplosion, target, explosion_type, 1.0f, true, false, 1.0f);
            return Text::ActionSent;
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

bool random_peds_flee_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetAllRandomPedsFleeThisFrame});
}

bool random_peds_flee_enabled() noexcept {
    return g_random_peds_flee_enabled.load(std::memory_order_acquire);
}

bool set_random_peds_flee_enabled(bool enabled) {
    if (!random_peds_flee_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        g_random_peds_flee_enabled.store(enabled, std::memory_order_release);
        return Text::ModifiersApplied;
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

bool launch_upward_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetEntityVelocity});
}

bool launch_upward() {
    if (!launch_upward_available()) return false;
    return queue_player_action("Launch upward", Text::LaunchUpwardQueued, [](native_invoker::Ped ped) {
        if (!native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        native_invoker::invoke<void>(kSetEntityVelocity, ped, NativeVector3{0.0f, 0.0f, 18.0f, 0.0f});
        gta6master_log::write("Upward launch requested for the current Ped with vertical velocity=18 m/s.");
        return Text::LaunchUpwardSent;
    });
}

bool player_clean_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist,
        kClearPedBloodDamage, kClearPedWetness});
}

bool clean_player() {
    if (!player_clean_available()) return false;
    return queue_player_action("Clean player", Text::PlayerCleanQueued, [](native_invoker::Ped ped) {
        if (!native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        native_invoker::invoke<void>(kClearPedBloodDamage, ped);
        native_invoker::invoke<void>(kClearPedWetness, ped);
        gta6master_log::write("Requested removal of player blood damage and wetness.");
        return Text::PlayerCleanSent;
    });
}

bool jump_player_available() noexcept {
    return handlers_available({kGetPlayerPed, kTaskJump});
}

bool jump_player() {
    if (!jump_player_available()) return false;
    return queue_player_action("Jump", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kTaskJump, ped, true);
        return Text::ActionSent;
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

bool set_vehicle_door_lock_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleDoorsLocked});
}

bool set_vehicle_door_lock(int status) {
    if (status < 0 || status > 4 || !set_vehicle_door_lock_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [status](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleDoorsLocked, vehicle, status);
        return Text::ActionSent;
    });
}

bool set_vehicle_fullbeam_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleFullbeam});
}

bool set_vehicle_fullbeam(bool enabled) {
    if (!set_vehicle_fullbeam_available()) return false;
    return queue_vehicle_action(Text::ActionQueued, [enabled](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleFullbeam, vehicle, enabled);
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

bool set_vehicle_power_increase_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehiclePowerIncrease});
}

bool set_vehicle_power_increase(float value) {
    if (!std::isfinite(value) || value < 0.5f || value > 10.0f || !set_vehicle_power_increase_available())
        return false;
    return queue_vehicle_action(Text::ActionQueued, [value](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehiclePowerIncrease, vehicle, value);
        return Text::ActionSent;
    });
}

bool set_vehicle_max_speed_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleMaxSpeed});
}

bool set_vehicle_max_speed(float speed) {
    if (!std::isfinite(speed) || speed < 5.0f || speed > 300.0f || !set_vehicle_max_speed_available())
        return false;
    return queue_vehicle_action(Text::ActionQueued, [speed](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleMaxSpeed, vehicle, speed);
        return Text::ActionSent;
    });
}

bool set_vehicle_steer_bias_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kSetVehicleSteerBias});
}

bool set_vehicle_steer_bias(float bias) {
    if (!std::isfinite(bias) || bias < -1.0f || bias > 1.0f || !set_vehicle_steer_bias_available())
        return false;
    return queue_vehicle_action(Text::ActionQueued, [bias](native_invoker::Entity vehicle) {
        native_invoker::invoke<void>(kSetVehicleSteerBias, vehicle, bias);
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

bool player_accuracy_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetPedAccuracy});
}

bool set_player_accuracy(int accuracy) {
    if (!player_accuracy_available()) return false;
    const auto clamped = (std::clamp)(accuracy, 0, 100);
    return queue_player_action("Set player accuracy", Text::ActionQueued, [clamped](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSetPedAccuracy, ped, clamped);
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

bool move_rate_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetPedMoveRateOverride});
}

bool fast_run_enabled() noexcept {
    return g_fast_run_enabled.load(std::memory_order_acquire);
}

bool fast_run_pending() noexcept {
    return g_fast_run_pending.load(std::memory_order_acquire);
}

void set_move_rate_multiplier(float multiplier) noexcept {
    if (std::isfinite(multiplier) && multiplier >= 0.2f && multiplier <= 5.0f)
        g_move_rate_multiplier.store(multiplier, std::memory_order_release);
}

bool set_fast_run_enabled(bool enabled) {
    if (!move_rate_available()) return false;
    bool expected = false;
    if (!g_fast_run_pending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return false;
    if (enabled == g_fast_run_enabled.load(std::memory_order_acquire)) {
        g_fast_run_pending.store(false, std::memory_order_release);
        return true;
    }
    bool queued = false;
    if (enabled) {
        queued = queue_player_action("Fast run", Text::FastRunEnabling, [](native_invoker::Ped ped) {
            g_fast_run_ped = ped;
            g_fast_run_enabled.store(true, std::memory_order_release);
            g_fast_run_pending.store(false, std::memory_order_release);
            return Text::FastRunEnabled;
        });
    } else {
        queued = queue_action(Text::FastRunDisabling, [] {
            g_fast_run_enabled.store(false, std::memory_order_release);
            if (g_fast_run_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, g_fast_run_ped))
                native_invoker::invoke<void>(kSetPedMoveRateOverride, g_fast_run_ped, 1.0f);
            g_fast_run_ped = {};
            g_fast_run_pending.store(false, std::memory_order_release);
            return Text::FastRunDisabled;
        });
    }
    if (!queued) g_fast_run_pending.store(false, std::memory_order_release);
    return queued;
}

bool no_gravity_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetPedGravity});
}

bool no_gravity_enabled() noexcept {
    return g_no_gravity_enabled.load(std::memory_order_acquire);
}

bool no_gravity_pending() noexcept {
    return g_no_gravity_pending.load(std::memory_order_acquire);
}

bool set_no_gravity_enabled(bool enabled) {
    if (!no_gravity_available()) return false;
    bool expected = false;
    if (!g_no_gravity_pending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return false;
    if (enabled == g_no_gravity_enabled.load(std::memory_order_acquire)) {
        g_no_gravity_pending.store(false, std::memory_order_release);
        return true;
    }
    bool queued = false;
    if (enabled) {
        queued = queue_player_action("No gravity", Text::NoGravityEnabling, [](native_invoker::Ped ped) {
            g_no_gravity_ped = ped;
            g_no_gravity_enabled.store(true, std::memory_order_release);
            g_no_gravity_pending.store(false, std::memory_order_release);
            return Text::NoGravityEnabled;
        });
    } else {
        queued = queue_action(Text::NoGravityDisabling, [] {
            g_no_gravity_enabled.store(false, std::memory_order_release);
            if (g_no_gravity_ped.IsValid() && native_invoker::invoke<bool>(kDoesEntityExist, g_no_gravity_ped))
                native_invoker::invoke<void>(kSetPedGravity, g_no_gravity_ped, true);
            g_no_gravity_ped = {};
            g_no_gravity_pending.store(false, std::memory_order_release);
            return Text::NoGravityDisabled;
        });
    }
    if (!queued) g_no_gravity_pending.store(false, std::memory_order_release);
    return queued;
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

bool acquire_weapon(std::uint32_t weapon, std::uint32_t ammo_quantity) {
    if (!weapon || ammo_quantity == 0 || ammo_quantity > 999 ||
        !weapon_acquisition_available() || weapon_acquisition_pending()) return false;
    return queue_player_action("Acquire weapon", Text::ActionQueued, [weapon, ammo_quantity](native_invoker::Ped ped) {
        if (g_weapon_acquisition) return Text::WeaponAcquisitionWaiting;
        if (g_stopping || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) return Text::LocalPlayerNotReady;
        if (!native_invoker::invoke<bool>(kIsWeaponValid, weapon)) return Text::WeaponUnavailable;
        const bool already_owned = owns_weapon(ped, weapon);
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

bool ammo_refill_available() noexcept {
    return native_invoker::ready() &&
        native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kRefillAmmoInCurrentPedWeapon);
}

bool refill_current_weapon() {
    if (!ammo_refill_available()) {
        g_status.store(Text::AmmoRefillUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Refill current weapon", Text::AmmoRefillQueued, [](native_invoker::Ped ped) {
        const bool refilled = native_invoker::invoke<bool>(kRefillAmmoInCurrentPedWeapon, ped);
        gta6master_log::write(refilled ? "Weapon ammo refill returned success."
                                     : "Weapon ammo refill returned false. Check the equipped weapon.");
        return refilled ? Text::AmmoRefilled : Text::AmmoRefillFailed;
    });
}

bool fill_best_weapon_clip_available() noexcept {
    return handlers_available({kGetPlayerPed, kGetBestPedWeapon, kGetMaxAmmoInClip, kSetAmmoInClip});
}

bool fill_best_weapon_clip() {
    if (!fill_best_weapon_clip_available()) return false;
    return queue_player_action("Fill best weapon clip", Text::ActionQueued, [](native_invoker::Ped ped) {
        const auto weapon = native_invoker::invoke<std::uint32_t>(kGetBestPedWeapon, ped, false, true);
        if (!weapon) return Text::WeaponUnavailable;
        const auto maximum = native_invoker::invoke<std::int32_t>(kGetMaxAmmoInClip, ped, weapon);
        if (maximum <= 0) return Text::AmmoRefillFailed;
        const auto filled = native_invoker::invoke<bool>(kSetAmmoInClip, ped, weapon, maximum);
        return filled ? Text::AmmoRefilled : Text::AmmoRefillFailed;
    });
}

bool weapon_drop_available() noexcept {
    return handlers_available({kGetPlayerPed, kMakePedDropWeapon});
}

bool drop_current_weapon() {
    if (!weapon_drop_available()) return false;
    return queue_player_action("Drop current weapon", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<native_invoker::Entity>(kMakePedDropWeapon, ped, true,
            std::int32_t{0}, false, false);
        return Text::ActionSent;
    });
}

bool remove_all_ammo_available() noexcept {
    return handlers_available({kGetPlayerPed, kRemoveAllPedAmmo});
}

bool remove_all_ammo() {
    if (!remove_all_ammo_available()) return false;
    return queue_player_action("Remove all weapon ammo", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kRemoveAllPedAmmo, ped);
        return Text::ActionSent;
    });
}

bool hide_carried_weapons_available() noexcept {
    return handlers_available({kGetPlayerPed, kHidePedWeapons});
}

bool hide_carried_weapons() {
    if (!hide_carried_weapons_available()) return false;
    return queue_player_action("Hide carried weapons", Text::ActionQueued, [](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kHidePedWeapons, ped, std::int32_t{2}, true);
        return Text::ActionSent;
    });
}

bool keep_weapons_on_death_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kSetPedDropsWeaponsWhenDead});
}

bool keep_weapons_on_death_enabled() noexcept {
    return g_keep_weapons_on_death_enabled.load(std::memory_order_acquire);
}

bool set_keep_weapons_on_death_enabled(bool enabled) {
    if (!keep_weapons_on_death_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        if (enabled) {
            g_keep_weapons_on_death_enabled.store(true, std::memory_order_release);
            g_keep_weapons_on_death_last_apply = 0;
            tick();
            return Text::ModifiersApplied;
        }
        g_keep_weapons_on_death_enabled.store(false, std::memory_order_release);
        const auto current_ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (g_keep_weapons_on_death_ped.IsValid() &&
            native_invoker::invoke<bool>(kDoesEntityExist, g_keep_weapons_on_death_ped))
            native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead,
                g_keep_weapons_on_death_ped, std::int32_t{0}, true);
        if (current_ped.IsValid() && !(current_ped == g_keep_weapons_on_death_ped) &&
            native_invoker::invoke<bool>(kDoesEntityExist, current_ped))
            native_invoker::invoke<void>(kSetPedDropsWeaponsWhenDead, current_ped, std::int32_t{0}, true);
        g_keep_weapons_on_death_ped = {};
        g_keep_weapons_on_death_last_apply = 0;
        return Text::ModifiersRestored;
    });
}

std::size_t ammo_type_count() noexcept { return std::size(kAmmoTypes); }

std::string_view ammo_type_name(std::size_t index) noexcept {
    return index < std::size(kAmmoTypes) ? kAmmoTypes[index].name : std::string_view{};
}

bool set_ammo_by_type_available() noexcept {
    return handlers_available({kGetPlayerPed, kSetPedAmmoByType});
}

bool set_ammo_by_type(std::size_t index, std::int32_t amount) {
    if (index >= std::size(kAmmoTypes) || amount < 0 || amount > 9999 || !set_ammo_by_type_available())
        return false;
    const auto ammo_type = kAmmoTypes[index].hash;
    return queue_player_action("Set ammo by type", Text::ActionQueued, [ammo_type, amount](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kSetPedAmmoByType, ped, ammo_type, amount, std::uint32_t{0});
        return Text::ActionSent;
    });
}

std::size_t weapon_collection_count() noexcept { return std::size(kWeaponCollections); }

std::string_view weapon_collection_name(std::size_t index) noexcept {
    return index < std::size(kWeaponCollections) ? kWeaponCollections[index].name : std::string_view{};
}

bool give_weapon_collection_available() noexcept {
    return handlers_available({kGetPlayerPed, kGiveWeaponCollection});
}

bool give_weapon_collection(std::size_t index) {
    if (index >= std::size(kWeaponCollections) || !give_weapon_collection_available()) return false;
    const auto collection = kWeaponCollections[index].hash;
    return queue_player_action("Give weapon collection", Text::ActionQueued, [collection](native_invoker::Ped ped) {
        native_invoker::invoke<void>(kGiveWeaponCollection, ped, collection, std::uint32_t{0x066532DD});
        return Text::ActionSent;
    });
}

bool weapon_collection_scan_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kHasPedGotWeapon, kGiveWeaponCollection});
}

bool weapon_collection_scan_pending() noexcept {
    return g_weapon_collection_scan_pending.load(std::memory_order_acquire);
}

bool give_largest_weapon_collection() {
    if (!weapon_collection_scan_available() || weapon_collection_scan_pending()) return false;
    bool expected = false;
    if (!g_weapon_collection_scan_pending.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return false;
    if (!native_invoker::queue([] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped)) {
            g_weapon_collection_scan_pending.store(false, std::memory_order_release);
            report_status(Text::LocalPlayerNotReady);
            return;
        }
        g_weapon_collection_scan = {ped, -1, -1, -1, GetTickCount64(), true};
        gta6master_log::write("Started scanning reference weapon collections at five-second intervals.");
        report_status(Text::WeaponCollectionScanning);
    })) {
        g_weapon_collection_scan_pending.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

bool auto_refill_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kRefillAmmoInCurrentPedWeapon});
}

bool auto_refill_enabled() noexcept {
    return g_auto_refill_enabled.load(std::memory_order_acquire);
}

bool set_auto_refill_enabled(bool enabled) {
    if (!auto_refill_available()) return false;
    return queue_action(Text::ActionQueued, [enabled] {
        g_auto_refill_enabled.store(enabled, std::memory_order_release);
        g_auto_refill_last_apply = 0;
        tick();
        return Text::ModifiersApplied;
    });
}

bool all_weapons_ammo_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kRefillAmmoInCurrentPedWeapon, kSetPedAmmoByType});
}

bool all_weapons_ammo_enabled() noexcept {
    return g_all_ammo_enabled.load(std::memory_order_acquire);
}

bool set_all_weapons_ammo_enabled(bool enabled) {
    if (!all_weapons_ammo_available()) return false;
    // The game's own infinite-ammo flags come along when their handlers exist.
    if (infinite_ammo_available() && infinite_ammo_enabled() != enabled) set_infinite_ammo(enabled);
    if (reference_infinite_ammo_available() && reference_infinite_ammo_enabled() != enabled)
        set_reference_infinite_ammo_enabled(enabled);
    return queue_action(Text::ActionQueued, [enabled] {
        g_all_ammo_enabled.store(enabled, std::memory_order_release);
        g_all_ammo_last_refill = 0;
        g_all_ammo_last_reserve = 0;
        if (enabled) tick();
        gta6master_log::write(enabled ? "Infinite ammo for all weapons enabled." :
            "Infinite ammo for all weapons disabled.");
        return Text::ModifiersApplied;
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

bool restore_stamina() {
    if (!stamina_available()) {
        g_status.store(Text::StaminaHandlersUnavailable, std::memory_order_release);
        return false;
    }
    return queue_player_action("Restore stamina", Text::StaminaQueued,
        [](native_invoker::Ped ped) {
            const auto maximum = native_invoker::invoke<float>(kGetMaxStamina, ped);
            if (!std::isfinite(maximum) || maximum <= 0.0f) return Text::ActionFailed;
            native_invoker::invoke<void>(kRestorePedStamina, ped, maximum);
            return Text::StaminaSent;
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

bool get_unstuck_available() noexcept {
    return handlers_available({kGetPlayerPed, kDoesEntityExist, kGetVehiclePedIsIn,
        kClearPedTasksImmediately});
}

bool get_unstuck() {
    if (!get_unstuck_available()) {
        g_status.store(Text::GetUnstuckHandlersUnavailable, std::memory_order_release);
        return false;
    }
    return queue_action(Text::GetUnstuckQueued, [] {
        const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
        if (!ped.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, ped))
            return Text::LocalPlayerNotReady;
        if (native_invoker::invoke<native_invoker::Entity>(kGetVehiclePedIsIn, ped, false).IsValid())
            return Text::GetUnstuckOnFootOnly;

        native_invoker::invoke<void>(kClearPedTasksImmediately, ped);
        gta6master_log::write("Get unstuck clear-tasks request sent for the on-foot player. No completion readback is available.");
        return Text::GetUnstuckSent;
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

bool position_step_available(PositionStep step) noexcept {
    if (!handlers_available({kGetPlayerPed, kGetVehiclePedIsIn, kGetEntityCoords,
            kSetEntityCoords, kDoesEntityExist})) return false;
    if (step == PositionStep::Forward) return native_invoker::find_handler(kGetEntityForwardVector) != nullptr;
    return step == PositionStep::Up || step == PositionStep::Down;
}

bool step_current_target(PositionStep step, float distance) {
    if (!std::isfinite(distance) || distance < 1.0f || distance > 500.0f ||
        !position_step_available(step)) return false;
    return queue_player_action("Position step", Text::ActionQueued, [step, distance](auto ped) {
        const auto target = current_target(ped);
        if (!target.IsValid() || !native_invoker::invoke<bool>(kDoesEntityExist, target))
            return Text::LocalPlayerNotReady;
        auto position = native_invoker::invoke<NativeVector3>(kGetEntityCoords, target, true);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
            return Text::ActionFailed;
        switch (step) {
        case PositionStep::Forward: {
            const auto forward = native_invoker::invoke<NativeVector3>(kGetEntityForwardVector, target);
            if (!std::isfinite(forward.x) || !std::isfinite(forward.y) || !std::isfinite(forward.z))
                return Text::ActionFailed;
            position.x += forward.x * distance;
            position.y += forward.y * distance;
            position.z += forward.z * distance;
            break;
        }
        case PositionStep::Up: position.z += distance; break;
        case PositionStep::Down: position.z -= distance; break;
        }
        native_invoker::invoke<void>(kSetEntityCoords, target, position,
            false, false, false, false, -1.0f);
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
    gta6master_log::write(i18n::utf8(i18n::Language::English, value));
}
void report_status(Text value, const std::string& logged) {
    g_status.store(value, std::memory_order_release);
    gta6master_log::write(logged);
}

} // namespace game_features
