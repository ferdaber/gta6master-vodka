#include "bret_payment.hpp"

#include "carried.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace bret_payment {
namespace {

using native_invoker::Entity;
using native_invoker::Ped;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kIsEntityAPed = 0xD225B15A307E896E;
constexpr std::uint64_t kHasTag = 0x2E3C18BC20C353DB;           // (entity, tag) -> bool
constexpr std::uint64_t kGetPedConfigFlag = 0x376D4AEC811ACEE7;  // (ped, flag) -> bool
constexpr std::uint64_t kIsAttached = 0x40A63F48119529C5;
constexpr std::uint64_t kCarcassQuality = 0x0174F4B57710012A;   // the script itself wants 2 or 3
constexpr std::uint64_t kGetEntityHealth = 0x158C3F087DC97878;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kIsGameplayCamRendering = 0xB7CB1BED799F158E;
constexpr std::uint64_t kIsGameStateTagActive = 0x5BCEDE49ECAADB25;  // (tag) -> bool
constexpr std::uint64_t kGetEntityModel = 0x6DEF2C9A2589560C;
constexpr std::uint64_t kGetModelDimensions = 0x2FAB58182347222A;    // (model, &min, &max)
constexpr std::uint64_t kIsPlayingAction = 0x7D0DA88AD501AD08;       // (ped, false): as the story scripts ask it
constexpr std::uint64_t kIsInScenario = 0x72CA8A3B6BECD283;          // (ped)
constexpr std::uint64_t kIsInScriptedTask = 0xC7E07B7D44331FF4;      // (ped): task 0xCF
constexpr std::uint64_t kIsRagdoll = 0x0E3B205C046D5EFD;             // (ped)
constexpr std::uint64_t kIsBeingArrested = 0x9C3A7C8B37E7C516;       // (ped, true)
constexpr std::uint64_t kIsSwitchRunning = 0xAD6886E212DF34E0;       // (): the engine's part of a character switch
// Faded out, fading in one direction, fading in the other.
constexpr std::uint64_t kScreenFades[]{0x20D007B80AB8D37F, 0x184772FFFD0C6410, 0x005D10DBF313339C};
constexpr std::uint64_t kSetAsMissionEntity = 0xF7D1A79123E63D77;    // (entity, 1, 1)
constexpr std::uint64_t kDeletePed = 0x066C9A3A33F10EBF;             // (&ped): zeroes it on success

constexpr std::uint32_t kLargeAnimalTag = 0xC1219BDAu;
constexpr std::int32_t kAcceptedConfigFlag = 766;
// The tags gamemodes sets while a mission or other content runs (17ca1d94 f_2ebef3).
constexpr std::uint32_t kContentTags[]{0x4E0E7B7Bu, 0xB0C1A2F1u};
constexpr std::uint64_t kWalletRescanMs = 2000;

struct alignas(16) Vector3 {
    float x{}, y{}, z{}, reserved{};
};

struct Money {
    std::int64_t cash{-1}, bank{-1};
    [[nodiscard]] bool ok() const noexcept { return cash >= 0 && bank >= 0; }
    [[nodiscard]] std::int64_t sum() const noexcept { return ok() ? cash + bank : -1; }
};

// After the call: watches the balances and the carcass.
struct Confirm {
    bool active{}, pay{}, carcass{};  // what is still to be seen
    Guid guid;
    std::uint64_t started{};
    Money before;
    std::int32_t unpaid{};
    script_heap::Found main;  // the script's main object, while it lasts
    std::uint64_t scanned{};  // when the heap was last searched for a wallet
};

bool g_faulted{};  // a Native faulted in this tick
bool g_stopping{};
bool g_unavailable{};  // this build can't do it
std::uint64_t g_last_poll{};
const char* g_said{};  // the last problem logged, until it changes

scan_backoff::State g_main_scan;
scan_backoff::State g_retry;  // after a payment or removal that could not start
std::uintptr_t g_script_context{};
std::uint32_t g_script_id{};
std::uint64_t g_script_since{};
Guid g_player;
std::uint64_t g_player_since{};

Finished g_finished;
Track g_track;
Reason g_waiting{Reason::None};  // the last reason logged for this animal
const char* g_refusal{};         // the last refused call logged for this animal
bool g_ready_logged{};
bool g_distance_logged{};
Vector3 g_last_position;
bool g_have_position{};
script_statics::Location g_story;  // the shared program in the story script's context
tool_unlocks::PlayerComponent g_wallet;
tool_unlocks::AddressSet<8> g_switches;  // the switch systems on the heap, searched once per run of the script
scan_backoff::State g_switch_scan;
Confirm g_confirm;

constexpr auto kRead = [](std::uintptr_t address, auto& value) noexcept { return game_memory::read(address, value); };

// Until the game is restarted.
bool is_off() noexcept { return carried::get(Carried::BretPaymentOff); }

void note(const std::string& line) { gta6master_log::write("Bret pickup: " + line); }

void say_once(const char* problem) {
    if (problem == g_said) return;
    g_said = problem;
    if (problem) note(problem);
}

void switch_off(const std::string& why) {
    carried::set(Carried::BretPaymentOff);
    note(why + "; early payment is off until the game is restarted. Bret pays when you walk away.");
}

std::string name(const Guid& guid) {
    char text[40]{};
    std::snprintf(text, sizeof(text), "%016llX%016llX", static_cast<unsigned long long>(guid.high),
                  static_cast<unsigned long long>(guid.low));
    return text;
}

std::string hex(std::uint64_t value) {
    char text[24]{};
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string describe(const Money& money) {
    return "on hand " + std::to_string(money.cash) + ", BuckMe " + std::to_string(money.bank);
}

// After a fault no other Native is called: the engine may still hold its lock for it.
template <typename Return, typename... Args>
Return call(std::uint64_t hash, Args... args) noexcept {
    if (g_faulted) return Return{};
    const auto result = native_invoker::invoke<Return>(hash, args...);
    if (native_invoker::last_call_fault() != 0) {
        g_faulted = true;
        return Return{};
    }
    return result;
}

bool handlers_available() noexcept {
    static bool available = false;  // the handlers never change
    if (available) return true;
    for (const auto hash : {kGetPlayerPed, kDoesEntityExist, kIsEntityAPed, kHasTag, kGetPedConfigFlag, kIsAttached,
                            kCarcassQuality, kGetEntityHealth, kGetEntityCoords, kGetVehiclePedIsIn,
                            kIsGameplayCamRendering, kIsGameStateTagActive, kGetEntityModel, kGetModelDimensions,
                            kIsPlayingAction, kIsInScenario, kIsInScriptedTask, kIsRagdoll, kIsBeingArrested,
                            kIsSwitchRunning, kScreenFades[0], kScreenFades[1], kScreenFades[2], kSetAsMissionEntity,
                            kDeletePed, tool_unlocks::kEntityToHandleNative})
        if (!native_invoker::find_handler(hash)) return false;
    return available = true;
}

// The story session that g_story was found in still runs. Safe inside the VM lock.
bool story_running() noexcept { return script_statics::address(game_memory::Reader{}, g_story, 0, 0) != 0; }

// Finds the story script again when its context ended, and drops what belonged to it.
bool locate_story() noexcept {
    if (story_running()) return true;
    g_story = {};
    g_wallet = {};
    g_switches = {};
    g_switch_scan = {};
    const auto context = native_invoker::find_script_context_for_programs(
        {tool_unlocks::kCheatsProgramHash, tool_unlocks::kGamemodesProgramHash}, false).context;
    if (context) g_story = script_statics::locate(game_memory::Reader{}, context, tool_unlocks::kSharedProgramHash);
    return story_running();
}

Entity entity(const Guid& guid) noexcept { return {guid.low, guid.high}; }

float distance(const Vector3& a, const Vector3& b) noexcept { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

void track_player(std::uint64_t now) noexcept {
    const auto ped = call<Ped>(kGetPlayerPed, std::int32_t{0});
    const Guid player{ped.Low, ped.High};
    if (player == g_player) return;
    g_player = player;
    g_player_since = now;
}

Reason busy(Ped ped) noexcept {
    for (const auto fade : kScreenFades)
        if (call<bool>(fade)) return Reason::Fade;
    if (call<bool>(kIsBeingArrested, ped, true)) return Reason::Arrested;
    if (call<bool>(kIsPlayingAction, ped, false)) return Reason::GameAction;
    if (call<bool>(kIsInScenario, ped)) return Reason::Scenario;
    if (call<bool>(kIsInScriptedTask, ped)) return Reason::ScriptedTask;
    return call<bool>(kIsRagdoll, ped) ? Reason::Ragdoll : Reason::None;
}

float reach(Entity animal) noexcept {
    Vector3 low, high;
    call<void*>(kGetModelDimensions, call<std::uint64_t>(kGetEntityModel, animal), &low, &high);
    return model_reach({low.x, low.y, low.z, high.x, high.y, high.z});
}

bool accept_switch(void* user, std::uintptr_t object) noexcept {
    auto& full = *static_cast<bool*>(user);
    if (!g_switches.contains(object) && !g_switches.insert(object)) full = true;
    return false;
}

void find_switch() noexcept {
    g_switches = {};
    const auto program = script_statics::locate(game_memory::Reader{}, g_story.context, kSwitchProgramHash).program;
    if (!program) return;
    bool full = false;
    script_heap::Found none;
    (void)script_heap::find_matching({kSwitchTypeHash, kSwitchProgramHash, program}, accept_switch, &full, none);
    if (full) g_switches = {};
}

// Plain reads, also safe inside the VM lock. An object left over from an earlier story session may still be on
// the heap, so every one found has to be idle.
Switch switch_state() noexcept {
    if (g_switches.count == 0) return Switch::Unknown;
    for (std::size_t i = 0; i < g_switches.count; ++i)
        if (const auto state = read_switch(kRead, g_switches.items[i]); state != Switch::Idle) return state;
    return Switch::Idle;
}

World look(const Guid& guid, std::uint64_t now) noexcept {
    World w;
    const bool story = locate_story();
    w.character = switch_state();
    if (story && w.character != Switch::Idle && scan_backoff::due(g_switch_scan, now)) {
        find_switch();
        w.character = switch_state();
        if (w.character != Switch::Idle) scan_backoff::missed(g_switch_scan, now);
        else g_switch_scan = {};
    }
    if (call<bool>(kIsSwitchRunning)) w.character = Switch::Switching;
    const Ped ped{g_player.low, g_player.high};
    w.player_ms = now - g_player_since;
    w.script_ms = now - g_script_since;
    w.player_exists = ped.IsValid() && call<bool>(kDoesEntityExist, ped);
    if (!w.player_exists) return w;
    w.alive = call<std::int32_t>(kGetEntityHealth, ped) > 0;
    w.on_foot = !call<Entity>(kGetVehiclePedIsIn, ped, false).IsValid();
    w.gameplay_camera = call<bool>(kIsGameplayCamRendering);
    w.mission = false;
    for (const auto tag : kContentTags) w.mission |= call<bool>(kIsGameStateTagActive, tag);
    w.busy = busy(ped);
    const auto animal = entity(guid);
    w.exists = call<bool>(kDoesEntityExist, animal);
    if (!w.exists) return w;
    w.is_ped = call<bool>(kIsEntityAPed, animal);
    w.is_player = g_player == guid;
    if (!w.is_ped || w.is_player) return w;
    w.tagged = call<bool>(kHasTag, animal, kLargeAnimalTag);
    w.accepted = call<bool>(kGetPedConfigFlag, animal, kAcceptedConfigFlag);
    w.attached = call<bool>(kIsAttached, animal);
    w.quality = call<std::int32_t>(kCarcassQuality, animal);
    const auto position = call<Vector3>(kGetEntityCoords, animal, false);
    w.distance = distance(position, call<Vector3>(kGetEntityCoords, ped, false));
    w.reach = reach(animal);
    if (g_have_position) w.movement = distance(position, g_last_position);
    g_last_position = position;
    g_have_position = true;
    return w;
}

std::string describe(const World& w) {
    char text[448]{};
    std::snprintf(text, sizeof(text),
                  "switch %s, player %d alive %d on foot %d for %llu ms, script for %llu ms, camera %d, mission %d, "
                  "busy: %s, animal %d ped %d tag %d accepted %d quality %d attached %d, %.1f m (needs %.1f), moved %.2f",
                  w.character == Switch::Idle ? "idle" : w.character == Switch::Switching ? "running" : "unknown",
                  w.player_exists, w.alive, w.on_foot, static_cast<unsigned long long>(w.player_ms),
                  static_cast<unsigned long long>(w.script_ms), w.gameplay_camera, w.mission,
                  bret_payment::describe(w.busy), w.exists, w.is_ped, w.tagged, w.accepted, w.quality, w.attached,
                  w.distance, w.reach + kClearance, w.movement);
    return text;
}

std::int32_t player_handle() noexcept {
    return call<std::int32_t>(tool_unlocks::kEntityToHandleNative, Ped{g_player.low, g_player.high});
}

bool wallet_ready(std::uintptr_t wallet) noexcept {
    std::uint8_t ready{};
    return game_memory::read(wallet + kWalletReady, ready) && ready == 1;
}

// Null while the wallet can be used. Safe inside the VM lock.
const char* wallet_refusal() noexcept {
    return story_running() ? tool_unlocks::component_refusal(g_wallet) : "the story session ended";
}

bool use_wallet(std::uintptr_t object, std::int32_t handle) noexcept {
    std::uint64_t header{};
    script_heap::Found at{object};
    g_wallet = {};
    if (!game_memory::read(object, header)) return false;
    at.record = static_cast<std::uintptr_t>(header & script_heap::kHeaderMask);
    if (!game_memory::read(at.record + script_heap::kTypeRecordProgram, at.program) || at.program != g_story.program)
        return false;
    g_wallet = {at, tool_unlocks::inspect(game_memory::Reader{}, object).entity, handle, g_story.context};
    return !wallet_refusal();
}

// The player has one player object per running script, each with its own components and wallet. This takes the
// wallet of the object the script pays.
bool find_wallet(std::uintptr_t host, std::int32_t handle, const char*& problem) noexcept {
    g_wallet = {};
    const auto wallet = wallet_of(kRead, host, handle, problem);
    if (!wallet) return false;
    problem = "the wallet can't be used";
    return use_wallet(wallet, handle);
}

// Any ready wallet of the player shows the same balances. Searches the heap.
bool find_ready_wallet(std::int32_t handle) noexcept {
    const auto accept = [](void* user, std::uintptr_t object) noexcept {
        return tool_unlocks::is_player(tool_unlocks::inspect(game_memory::Reader{}, object),
                                       *static_cast<const std::int32_t*>(user)) && wallet_ready(object);
    };
    script_heap::Found found;
    return script_heap::find_matching({cash_deposit::kWalletTypeHash, tool_unlocks::kSharedProgramHash, g_story.program},
                                      accept, &handle, found) && use_wallet(found.object, handle);
}

// A wallet that was not used yet is not ready; the payment prepares it in the same way.
bool prepare_wallet(std::uintptr_t context) {
    const auto& wallet = g_wallet;
    if (wallet_ready(wallet.at.object)) return true;
    std::uint64_t slot = script_call::kNoResult;
    bool ready = false;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        spec.refusal = bret_script::running() ? wallet_refusal() : "the script is ending";
        if (spec.refusal) return false;
        spec.code_offset = kPrepareWalletFunction;
        spec.program = wallet.at.program;
        spec.argc = 1;
        spec.args[0] = wallet.at.object;
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    // The call allocates, so the GC may have moved the wallet; the next attempt then finds it ready.
    auto after = [&](bool) noexcept {
        ready = script_heap::still_there(wallet.at.object, wallet.at.record) && wallet_ready(wallet.at.object);
    };
    const auto result = script_call::invoke(context, "Bret pickup", fill, after);
    ready = ready && result == script_call::Result::Ok && static_cast<std::uint32_t>(slot) == 1;
    note(ready ? "prepared the wallet, which the script had not used yet."
               : std::string("the wallet is not ready after preparing it (") + script_call::describe(result) + ").");
    return ready;
}

std::int64_t read_balance(std::uint32_t function) noexcept {
    const auto& wallet = g_wallet;
    std::uint64_t slot = script_call::kNoResult;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        spec.refusal = wallet_refusal();
        if (spec.refusal) return false;
        spec.code_offset = function;
        spec.program = wallet.at.program;
        spec.argc = 2;
        spec.args[0] = wallet.at.object;
        spec.args[1] = tool_unlocks::script_int(cash_deposit::kCashItem);
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    std::int64_t amount{-1};
    const auto result = script_call::invoke(wallet.context, "Bret pickup", fill);
    return cash_deposit::decode_amount(result == script_call::Result::Ok, slot, script_call::kNoResult, amount) ? amount
                                                                                                                 : -1;
}

Money read_money() noexcept {
    Money money;
    money.cash = read_balance(cash_deposit::kCashFunction);
    if (money.cash >= 0) money.bank = read_balance(cash_deposit::kCheckingFunction);
    return money;
}

// The script's state again, inside the VM lock: refuses when anything changed since it was decided on.
bool unchanged(const script_heap::Found& main, const Choice& choice, Snapshot& s, script_call::CallSpec& spec) noexcept {
    spec.refusal = "the script changed";
    if (!bret_script::running() || !story_running() || !script_heap::still_there(main.object, main.record) ||
        !read_snapshot(kRead, main.object, s))
        return false;
    const auto again = choose(s, g_finished);
    if (again.kind != choice.kind || again.guid != choice.guid || script_reason(s, choice) != Reason::None) return false;
    spec.refusal = "a character switch has begun, or its state can't be read";
    if (switch_state() != Switch::Idle) return false;
    spec.refusal = nullptr;
    return true;
}

// A call that did not run may be tried again. One that failed halfway latches script_call off.
Reason not_called(script_call::Result result, const char* refusal) {
    if (script_call::suspect())
        switch_off(std::string("the call into the game's script failed (") + script_call::describe(result) + ")");
    else {
        const char* why = refusal ? refusal : script_call::describe(result);
        if (why != g_refusal) note(std::string("not called: ") + why + ".");
        g_refusal = why;
    }
    return Reason::CallRefused;
}

Reason pay(std::uintptr_t context, const script_heap::Found& main, const Choice& choice, const Snapshot& seen,
           std::uint64_t now) {
    const auto handle = player_handle();
    const auto pays_player = [handle](std::uintptr_t player) noexcept {
        std::int32_t paid{};
        return player && tool_unlocks::valid_handle(handle) &&
            game_memory::read(player + tool_unlocks::kEntityHandle, paid) && paid == handle;
    };
    if (!pays_player(seen.player)) return Reason::OtherPlayer;
    const char* problem{};
    if (!seen.host || !find_wallet(seen.host, handle, problem)) {
        note("no wallet: " + (seen.host ? std::string(problem)
                                        : "the script's player object has the unexpected type " + hex(seen.player_type)) + ".");
        return Reason::Wallet;
    }
    if (!prepare_wallet(context)) {
        if (script_call::suspect()) switch_off("preparing the wallet failed");
        return Reason::Wallet;
    }
    const auto before = read_money();
    if (script_call::suspect()) {
        switch_off("reading the balances failed");
        return Reason::Balance;
    }
    if (!before.ok()) return Reason::Balance;

    Snapshot s;
    std::int32_t unpaid{};
    bool unpaid_read = false;
    const char* refusal{};
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        bool go = unchanged(main, choice, s, spec);
        if (go && (wallet_refusal() || !has_host(kRead, g_wallet.entity, s.host) || !pays_player(s.player) ||
                   !wallet_ready(g_wallet.at.object))) {
            spec.refusal = "the wallet changed";
            go = false;
        }
        refusal = spec.refusal;
        if (!go) return false;
        spec.code_offset = kLeaveFunction;
        spec.program = main.program;
        const auto args = leave_args(main.object, choice.guid);
        for (const auto arg : args) spec.args[spec.argc++] = arg;
        return true;
    };
    // The call may have let the GC move the object.
    auto after = [&](bool) noexcept {
        unpaid_read = script_heap::still_there(main.object, main.record) &&
            game_memory::read(main.object + kMainUnpaid, unpaid);
    };
    const auto result = script_call::invoke(context, "Bret pickup", fill, after);
    if (result != script_call::Result::Ok) {
        if (script_call::suspect()) g_finished.add(choice.guid);
        return not_called(result, refusal);
    }
    g_finished.add(choice.guid);
    note("asked the game to pay for " + name(choice.guid) + "; before: " + describe(before) +
         "; unpaid amount (+632) " + std::to_string(s.unpaid) + " before, " +
         (unpaid_read ? std::to_string(unpaid) : std::string("unreadable")) + " after.");
    g_confirm = {true, true, true, choice.guid, now, before, unpaid_read ? unpaid : 0, main};
    return Reason::None;
}

// After a conversation the game has paid but left the carcass: takes the animal off the script's list, then
// deletes it, both as the script's own code for a paid animal does (f_004aac).
Reason remove(std::uintptr_t context, const script_heap::Found& main, const Choice& choice, std::uint64_t now) {
    Snapshot s;
    std::uint64_t removed = script_call::kNoResult;
    const char* refusal{};
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        const bool go = unchanged(main, choice, s, spec);
        refusal = spec.refusal;
        if (!go) return false;
        spec.code_offset = kRemoveFunction;
        spec.program = main.program;
        spec.argc = 3;
        spec.args[0] = s.animals;
        spec.args[1] = choice.guid.low;
        spec.args[2] = choice.guid.high;
        spec.result_out = &removed;
        spec.result_count = 1;
        return true;
    };
    const auto result = script_call::invoke(context, "Bret pickup", fill);
    if (result != script_call::Result::Ok) {
        if (script_call::suspect()) g_finished.add(choice.guid);
        return not_called(result, refusal);
    }
    g_finished.add(choice.guid);
    if (static_cast<std::uint32_t>(removed) != 1) {
        note("the script did not release " + name(choice.guid) + "; its carcass stays.");
        return Reason::None;
    }
    if (!bret_script::running()) {
        note("the script ended; the carcass of " + name(choice.guid) + " stays.");
        return Reason::None;
    }
    auto handle = entity(choice.guid);
    auto body = [&]() noexcept {
        call<void*>(kSetAsMissionEntity, handle, std::int32_t{1}, std::int32_t{1});
        call<void*>(kDeletePed, &handle);
        return !g_faulted;
    };
    const auto deleted = script_call::invoke_scope(context, "Bret pickup", body);
    if (deleted != script_call::Result::Ok || g_faulted) {
        const auto why = std::string("deleting the carcass failed (") + script_call::describe(deleted) + ")";
        if (g_faulted || script_call::suspect() || deleted == script_call::Result::BodyFaulted) switch_off(why);
        else note(why + "; the carcass of " + name(choice.guid) + " stays.");
        return Reason::None;
    }
    if (handle.IsValid()) {
        note("the game refused to delete the carcass of " + name(choice.guid) + "; it stays.");
        return Reason::None;
    }
    note("the game had paid after the conversation; deleted the carcass of " + name(choice.guid) + ".");
    g_confirm = {true, false, true, choice.guid, now};
    return Reason::None;
}

// The GC may have moved the wallet since the payment. While the script runs its own objects lead to it again;
// the script usually stops after paying, and then the heap is searched.
bool find_wallet_again(std::uint64_t now) noexcept {
    auto& c = g_confirm;
    const auto handle = player_handle();
    if (g_faulted) return false;
    Snapshot s;
    const char* problem{};
    if (bret_script::running() && script_heap::still_there(c.main.object, c.main.record) &&
        read_snapshot(kRead, c.main.object, s) && find_wallet(s.host, handle, problem))
        return true;
    if (c.scanned && now - c.scanned < kWalletRescanMs) return false;
    c.scanned = now;
    return find_ready_wallet(handle);
}

void confirm(std::uint64_t now) {
    auto& c = g_confirm;
    if (!story_running()) {
        note("the story session ended before the result could be seen.");
        c = {};
        return;
    }
    const auto waited = now - c.started;
    if (c.carcass) {
        const bool exists = call<bool>(kDoesEntityExist, entity(c.guid));
        if (g_faulted) return;
        if (!exists) note("the carcass is gone.");
        else if (waited >= kCarcassConfirmMs) note("the carcass is still there after 2 s; not trying again.");
        c.carcass = exists && waited < kCarcassConfirmMs;
    }
    if (c.pay && waited >= kFirstBalanceMs) {
        const auto money = !wallet_refusal() || find_wallet_again(now) ? read_money() : Money{};
        if (g_faulted) return;
        switch (judge_payment(c.before.sum(), money.sum(), c.unpaid, waited)) {
        case Payment::Waiting: return;
        case Payment::Paid:
            note("Bret paid " + std::to_string(money.sum() - c.before.sum()) + "; after: " + describe(money) + ".");
            break;
        case Payment::NoWallet:
            note("no payment: the script found no wallet for " + std::to_string(c.unpaid) + "; not trying again.");
            break;
        case Payment::Missing:
            note(money.ok() ? "no more money after 5 s; not trying again. After: " + describe(money) + "."
                            : std::string("the payment could not be confirmed: the balances can't be read."));
            break;
        }
        c.pay = false;
    }
    if (!c.pay && !c.carcass) c.active = false;
}

void forget_animal() noexcept {
    g_track = {};
    g_waiting = Reason::None;
    g_refusal = nullptr;
    g_ready_logged = false;
    g_distance_logged = false;
    g_have_position = false;
    g_retry = {};
}

void forget_script() noexcept {
    forget_animal();
    g_player = {};
    g_script_context = 0;
    g_script_since = 0;
    g_main_scan = {};
    g_wallet = {};
    g_switches = {};
    g_switch_scan = {};
}

void follow(std::uintptr_t context, const script_heap::Found& main, const Snapshot& s, std::uint64_t now) {
    const auto choice = choose(s, g_finished);
    say_once(choice.kind == Choice::Kind::Several
                 ? "more than one photographed animal waits for payment; leaving them to the game." : nullptr);
    if (choice.kind == Choice::Kind::None || choice.kind == Choice::Kind::Several) {
        forget_animal();
        return;
    }
    const bool pays = choice.kind == Choice::Kind::Pay;
    if (g_track.guid != choice.guid) {
        forget_animal();
        g_track = {.guid = choice.guid, .first_seen = now};
        std::uint32_t flags = 0;
        for (std::size_t i = 0; i < s.count; ++i)
            if (s.list[i].guid == choice.guid) flags = s.list[i].flags;
        note("photo seen of " + name(choice.guid) + ": animal flags " + hex(flags) + ", script flags " + hex(s.flags) +
             (pays ? "." : ", already paid."));
    }
    auto reason = script_reason(s, choice);
    World world;
    const bool looked = reason == Reason::None;
    if (looked) {
        if (!g_ready_logged) note("the script is ready.");
        g_ready_logged = true;
        world = look(choice.guid, now);
        if (g_faulted) return;
        reason = world_reason(world);
        if (!g_distance_logged && world.distance > 0.0f) {
            g_distance_logged = true;
            char text[96]{};
            std::snprintf(text, sizeof(text), "the animal is %.1f m away; its size asks for %.1f m.", world.distance,
                          world.reach + kClearance);
            note(text);
        }
    } else {
        g_ready_logged = false;
        g_have_position = false;
    }
    auto action = g_track.step(choice.kind, reason, now);
    if (action == Action::Act && !scan_backoff::due(g_retry, now)) return;
    if (action == Action::Act) {
        reason = pays ? pay(context, main, choice, s, now) : remove(context, main, choice, now);
        if (is_off() || g_faulted) return;
        if (reason == Reason::None) {
            forget_animal();
            return;
        }
        scan_backoff::missed(g_retry, now);
        action = g_track.failed();
    }
    if (action == Action::GiveUp) {
        note("leaving " + name(choice.guid) + " to the game: " +
             (permanent(reason) ? std::string()
              : g_track.attempts >= kMaxAttempts ? std::string("too many failed attempts, the last because: ")
                                                 : std::string("waited 120 s, last for: ")) +
             bret_payment::describe(reason) +
             (looked ? " [" + describe(world) + "]." : "."));
        g_finished.add(choice.guid);
        forget_animal();
    } else if (reason != Reason::None && reason != Reason::FirstLook && reason != g_waiting) {
        g_waiting = reason;
        note(std::string("waiting: ") + bret_payment::describe(reason) + (looked ? " [" + describe(world) + "]." : "."));
    }
}

void poll(std::uint64_t now) {
    if (g_confirm.active) {
        confirm(now);
        return;
    }
    const auto* script = bret_script::locate(now);
    if (!script) {
        forget_script();
        return;
    }
    if (script->context != g_script_context || script->context_id != g_script_id) {
        forget_script();
        g_script_context = script->context;
        g_script_id = script->context_id;
        g_script_since = now;
    }
    track_player(now);
    if (g_faulted) return;
    const auto* found = bret_script::find_main(now, g_main_scan);
    if (!found) {
        g_track.ready_polls = 0;
        return;
    }
    const auto main = *found;
    Snapshot s;
    if (!read_snapshot(kRead, main.object, s)) {
        if (s.problem && s.problem != g_said) {
            g_said = s.problem;
            note(std::string("can't read ") + s.problem +
                 (s.found_type ? ": found type " + hex(s.found_type) : std::string()) + ".");
        }
        bret_script::forget_main();
        g_track.ready_polls = 0;
        return;
    }
    follow(script->context, main, s, now);
}

}  // namespace

void tick(bool on) {
    if (g_stopping || g_unavailable || is_off()) return;
    if (!on) {
        if (g_last_poll) {
            forget_script();
            g_confirm = {};
            g_last_poll = 0;
            g_said = nullptr;
        }
        return;
    }
    const std::uint64_t now = GetTickCount64();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    if (!script_call::usable() || !script_heap::available() || !handlers_available()) {
        g_unavailable = true;
        note("early payment is off: a game function that is needed for it is missing or failed earlier. Bret pays when you walk away.");
        return;
    }
    poll(now);
    if (g_faulted && !is_off()) switch_off("a game function failed");
    else if (script_call::suspect() && !is_off()) switch_off("a call into the game's script failed");
}

void shutdown() noexcept { g_stopping = true; }

}  // namespace bret_payment
