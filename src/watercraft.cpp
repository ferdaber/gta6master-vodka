#include "watercraft.hpp"

#include "game_features.hpp"
#include "game_memory.hpp"
#include "loadout_anywhere_runtime.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "scan_backoff.hpp"
#include "scooter_boats.hpp"
#include "script_call.hpp"
#include "script_heap.hpp"
#include "script_statics.hpp"
#include "trainer_features.hpp"

#include <Windows.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace watercraft {
namespace {

using builtin_cheats::PlacedSpawn;
using builtin_cheats::SpawnSpot;
using i18n::Text;
using native_invoker::Entity;
using native_invoker::invoke;
using native_invoker::Ped;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kGetEntityModel = 0x6DEF2C9A2589560C;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kGetEntityHeading = 0x91D0AAF83DCF226A;
constexpr std::uint64_t kSetEntityCoords = 0x53E25C7ADC65CCAE;
constexpr std::uint64_t kDecoratorExists = 0xCB9B2320262E3240;
constexpr std::uint64_t kDecoratorGetBool = 0x8E544E68210C0E4F;
constexpr std::uint64_t kDecoratorGetInt = 0x889D0264BB249D8D;
// The test that hides boats in Scooter Bros. The Sell row uses it too, so only these may be registered.
constexpr std::uint64_t kIsBoatModel = 0xA48BC4EA86630383;

constexpr ULONGLONG kPollMs = 100;
constexpr ULONGLONG kConfirmMs = 5000;
constexpr ULONGLONG kServiceCheckMs = 2000;
constexpr ULONGLONG kOfferMs = 250;

struct Position {
    float x{}, y{}, z{}, pad{};
};

// Game-script-thread-only state.
enum class Job { None, ConfirmRegister, Search, Arrive, Seat, Return, ConfirmUnregister };
struct Work {
    Job job{Job::None};
    std::uint32_t id{};
    Entity vehicle{};
    std::uint64_t model{};
    SpawnSpot spot{};
    Position origin{};
    float origin_heading{};
    bool player_moved{};
    bool was_loaded{};
    std::int32_t used{};
    std::uintptr_t program{};  // with `ped`, tells whether a save was loaded since the request
    Ped ped{};
    std::uint32_t teleports{};  // finished before the one that takes the player back
    ULONGLONG since{};
    ULONGLONG next{};
} g_work;
script_heap::Found g_manager;
struct AppWatch {
    script_heap::Found service;
    std::uintptr_t program{};  // of the last service found; its order and press stay valid when the GC moves it
    scan_backoff::State scan;
    ULONGLONG next_check{};
    AppOrder order;
    bool press_ready{};  // a number left by an earlier session was cleared
    ULONGLONG next_offer{};
    Entity asked{};      // the boat that `owned` is about
    bool owned{};
} g_app;

void note(const std::string& line) { gta6master_log::write("Watercraft: " + line); }

std::string hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

void finish(Text status) {
    g_work = {};
    g_app.asked = {};  // the job may have changed who owns the boat
    game_features::report_status(status);
}

std::uintptr_t running_program() {
    const auto context = native_invoker::find_script_context_for_programs({kMainProgramHash, kProgramHash});
    const auto where = script_statics::locate(game_memory::Reader{}, context.context, kProgramHash);
    return context.context && where.ok() ? where.program : 0;
}

// A save load loads the program again and can leave the manager of the old copy on the heap, which
// still answers, so only the running program counts. Every press starts with a full scan and goes on
// only when there is exactly one.
Text find_manager() {
    g_manager = {};
    const auto running = running_program();
    if (!running) return Text::WatercraftCallFailed;
    DistinctObjects managers;
    script_heap::Found none;
    const auto add = [](void* user, std::uintptr_t object) noexcept {
        static_cast<DistinctObjects*>(user)->add(object);
        return false;
    };
    (void)script_heap::find_matching({kManagerTypeHash, kProgramHash, running}, add, &managers, none);
    const auto count = managers.count;
    note("garage managers on the script heap: " + std::to_string(count) + ".");
    if (count > 1) return Text::WatercraftRestartGame;
    if (count == 0 || !script_heap::find_first({kManagerTypeHash, kProgramHash, running}, g_manager))
        return Text::WatercraftCallFailed;
    return Text::Count;
}

bool locate_manager() {
    if (g_manager.object && script_heap::still_there(g_manager.object, g_manager.record)) return true;
    g_manager = {};
    const auto running = running_program();
    if (running && script_heap::find_first({kManagerTypeHash, kProgramHash, running}, g_manager)) return true;
    note("the garage manager is not on the script heap (not in story mode yet?).");
    return false;
}

// `make` gets the manager's address inside the VM lock, where it cannot move, and returns the cells.
template <typename Make>
bool call_manager(const char* name, std::uint32_t function, std::uint32_t count, Make make,
                  std::uint64_t* results = nullptr, std::uint32_t result_count = 0) {
    if (!locate_manager()) return false;
    const auto context = native_invoker::find_script_context_for_programs({kMainProgramHash, kProgramHash});
    if (!context.context) {
        note(std::string(name) + ": no story script context.");
        return false;
    }
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        if (!script_heap::still_there(g_manager.object, g_manager.record)) {
            spec.refusal = "the garage manager moved";
            return false;
        }
        const Cells cells = make(static_cast<std::uint64_t>(g_manager.object));
        spec.code_offset = function;
        spec.program = g_manager.program;
        spec.argc = count;
        for (std::uint32_t i = 0; i < count; ++i) spec.args[i] = cells[i];
        spec.result_out = results;
        spec.result_count = result_count;
        return true;
    };
    const auto result = script_call::invoke(context.context, "Watercraft", fill);
    if (result == script_call::Result::Ok) return true;
    note(std::string(name) + ": " + script_call::describe(result) + ".");
    return false;
}

bool ask_int(const char* name, std::uint32_t function, std::int32_t& out) {
    std::uint64_t result[1]{};
    if (!call_manager(name, function, 1, [](std::uint64_t manager) noexcept { return Cells{manager}; }, result, 1) ||
        result[0] == script_call::kNoResult)
        return false;
    out = static_cast<std::int32_t>(result[0]);
    return true;
}

bool ownership(std::uint32_t id, Ownership& out) {
    std::uint64_t result[1]{};
    if (!call_manager("ownership", kOwnership, 2,
                      [id](std::uint64_t manager) noexcept { return Cells{manager, id}; }, result, 1) ||
        result[0] == script_call::kNoResult)
        return false;
    out = static_cast<Ownership>(static_cast<std::int32_t>(result[0]));
    return true;
}

const char* name(Ownership value) {
    return value == Ownership::Owned ? "owned" : value == Ownership::Tracked ? "tracked only" : "not loaded";
}

Entity record_entity(std::uint32_t id) {
    std::uint64_t result[2]{};
    Entity entity{};
    static_assert(sizeof(entity) == sizeof(result));
    if (call_manager("record vehicle", kRecordEntity, 2,
                     [id](std::uint64_t manager) noexcept { return Cells{manager, id}; }, result, 2) &&
        result[0] != script_call::kNoResult && result[1] != script_call::kNoResult)
        std::memcpy(&entity, result, sizeof(entity));
    return entity;
}

bool exists(const Entity& entity) { return entity.IsValid() && invoke<bool>(kDoesEntityExist, entity); }

Entity current_vehicle() {
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid()) return {};
    const auto vehicle = invoke<Entity>(kGetVehiclePedIsIn, ped, false);
    return exists(vehicle) ? vehicle : Entity{};
}

// After a call that changes the garage failed: a fault can leave the change half done.
Text changing_call_failed() {
    return script_call::suspect() ? Text::WatercraftIncomplete : Text::WatercraftCallFailed;
}

std::uint32_t vehicle_id(const Entity& vehicle) {
    return invoke<bool>(kDecoratorExists, vehicle, kDecoratorId) ?
        static_cast<std::uint32_t>(invoke<std::int32_t>(kDecoratorGetInt, vehicle, kDecoratorId)) : 0;
}

bool is_boat(std::uint64_t model) { return model && invoke<bool>(kIsBoatModel, model); }

Text run_register() {
    const auto vehicle = current_vehicle();
    RegisterCheck check;
    check.in_vehicle = vehicle.IsValid();
    std::uint64_t model = 0;
    std::uint32_t id = 0;
    if (check.in_vehicle) {
        model = invoke<std::uint64_t>(kGetEntityModel, vehicle);
        check.boat = is_boat(model);
        note("model " + hex(model) + (check.boat ? ": a boat." : ": not a boat."));
    }
    if (check.boat) {
        id = vehicle_id(vehicle);
        auto owned = Ownership::NotLoaded;
        if (id && !ownership(id, owned)) return Text::WatercraftCallFailed;
        check.already_owned = owned == Ownership::Owned;
        const auto flag = [&vehicle](std::uint32_t name, bool missing) {
            return invoke<bool>(kDecoratorExists, vehicle, name) ?
                invoke<bool>(kDecoratorGetBool, vehicle, name) : missing;
        };
        const bool ownable = flag(kDecoratorOwnable, true);
        const bool blocked = flag(kDecoratorBlocked, false);
        note(std::string("marked ownable ") + (ownable ? "yes" : "no") + ", marked blocked " + (blocked ? "yes." : "no."));
        check.blocked = !ownable || blocked;
        if (!ask_int("storage spaces", kStorageSpaces, check.spaces) ||
            !ask_int("storage used", kStorageUsed, check.used))
            return Text::WatercraftCallFailed;
        note("register: id " + hex(id) + ", " + name(owned) + ", blocked " +
             (check.blocked ? "yes" : "no") + ", storage " + std::to_string(check.used) + "/" +
             std::to_string(check.spaces) + ".");
    }
    switch (check_register(check)) {
    case RegisterAnswer::NotInBoat: return Text::WatercraftNotInBoat;
    case RegisterAnswer::AlreadyOwned: return Text::WatercraftAlreadyOwned;
    case RegisterAnswer::Blocked: return Text::WatercraftBlocked;
    case RegisterAnswer::NoSpace: return Text::WatercraftNoSpace;
    case RegisterAnswer::Go: break;
    }
    std::uint64_t handle[2]{};
    std::memcpy(handle, &vehicle, sizeof(handle));
    if (!call_manager("register", kRegister, 14, [&](std::uint64_t manager) noexcept {
            return register_cells(manager, handle[0], handle[1]);
        }))
        return changing_call_failed();
    g_work = {};
    g_work.job = Job::ConfirmRegister;
    g_work.vehicle = vehicle;
    g_work.model = model;
    g_work.since = GetTickCount64();
    return Text::WatercraftRegistering;
}

// The register call returns nothing, so only an owned record that holds this vehicle counts.
void confirm_register(ULONGLONG now) {
    const auto id = exists(g_work.vehicle) ? vehicle_id(g_work.vehicle) : 0;
    auto owned = Ownership::NotLoaded;
    if (id && ownership(id, owned) && owned == Ownership::Owned && record_entity(id) == g_work.vehicle) {
        std::int32_t used = -1;
        ask_int("storage used", kStorageUsed, used);
        note("registered: id " + hex(id) + ", model " + hex(g_work.model) + ", storage used now " +
             std::to_string(used) + ".");
        finish(Text::WatercraftRegistered);
    } else if (now - g_work.since >= kConfirmMs) {
        note("register not confirmed: id " + hex(id) + ", " + name(owned) + ".");
        finish(Text::WatercraftNotRegistered);
    }
}

Text run_request(std::uint32_t id, std::uint64_t model) {
    const auto current = current_vehicle();
    if (current.IsValid() && vehicle_id(current) == id) return Text::WatercraftAlreadyAboard;
    if (current.IsValid()) return Text::WatercraftOnFoot;  // only the player is moved to the boat
    auto owned = Ownership::NotLoaded;
    if (!ownership(id, owned)) return Text::WatercraftCallFailed;
    note("request: id " + hex(id) + ", model " + hex(model) + ", " + name(owned) + ".");
    if (owned == Ownership::Tracked) return Text::WatercraftNotInSave;
    Text status{};
    if (!builtin_cheats::start_placed_spawn(model, status, true)) return status;
    g_work = {};
    g_work.job = Job::Search;
    g_work.id = id;
    g_work.model = model;
    g_work.since = GetTickCount64();
    return Text::WatercraftSearching;
}

void search() {
    Entity vehicle{};
    auto& spot = g_work.spot;
    switch (builtin_cheats::poll_placed_spawn(vehicle, &spot)) {
    case PlacedSpawn::Running: return;
    case PlacedSpawn::Held: break;
    case PlacedSpawn::Finished:
        finish(exists(vehicle) ? Text::WatercraftOrdinaryBoat : Text::WatercraftNoWater);
        return;
    default: finish(Text::WatercraftNotDelivered); return;
    }
    const auto id = g_work.id;
    std::uint64_t result[2]{};
    const bool placed = call_manager("place", kPlace, kPlaceCells, [&](std::uint64_t manager) noexcept {
        return place_cells(manager, id, spot);
    }, result, 2);
    // The call loads the record of a stored boat.
    auto owned = Ownership::NotLoaded;
    const bool read = placed && ownership(id, owned);
    note(std::string("place: ") + (placed ? "done" : "failed") + ", " + (read ? name(owned) : "ownership unknown") +
         ", vehicle handle " + hex(result[0]) + " " + hex(result[1]) + ".");
    if (!read || owned != Ownership::Owned) {
        builtin_cheats::cancel_held_spawn();
        finish(read ? Text::WatercraftNotInSave
                    : script_call::suspect() ? Text::WatercraftIncomplete : Text::WatercraftNotDelivered);
        return;
    }
    g_work.job = Job::Arrive;
    g_work.since = GetTickCount64();
}

// The game creates a boat that is far away only when the player comes near, so the player goes first,
// to a place beside the spot where the boat does not appear on top of them.
void move_player() {
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid()) return;
    g_work.origin = invoke<Position>(kGetEntityCoords, ped, true);
    g_work.origin_heading = invoke<float>(kGetEntityHeading, ped);
    g_work.program = running_program();
    g_work.ped = ped;
    const auto& spot = g_work.spot;
    const auto beside = beside_spot(spot);
    invoke<void>(kSetEntityCoords, ped, Position{beside.x, beside.y, beside.z}, false, false, false, false, -1.0f);
    g_work.player_moved = true;
    note("player moved " + std::to_string(std::hypot(g_work.origin.x - spot.x, g_work.origin.y - spot.y)) +
         " m to the boat.");
}

bool same_game() {
    return running_program() == g_work.program && invoke<Ped>(kGetPlayerPed, std::int32_t{0}) == g_work.ped;
}

// Ends the job with "not delivered", after the player is back where they were.
void return_player(bool closing = false) {
    if (!g_work.player_moved || !same_game()) {
        finish(Text::WatercraftNotDelivered);
        return;
    }
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    const auto origin = g_work.origin;
    const auto teleports = trainer_features::teleport_finish_count();
    // The teleport waits for the ground to load.
    const bool waiting = !closing && trainer_features::begin_teleport(ped, ped, {origin.x, origin.y, origin.z},
        g_work.origin_heading, false, 0.0f, true) == Text::TeleportLoading;
    note(std::string("player taken back") + (waiting ? " by a teleport." : " at once."));
    if (waiting) {
        g_work.teleports = teleports;
        g_work.job = Job::Return;
        return;
    }
    if (ped.IsValid()) invoke<void>(kSetEntityCoords, ped, origin, false, false, false, false, -1.0f);
    finish(Text::WatercraftNotDelivered);
}

void wait_for_return() {
    if (trainer_features::teleport_finish_count() == g_work.teleports) return;
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    const auto result = trainer_features::last_teleport_result();
    if (result != Text::TeleportVerified && result != Text::TeleportCancelled && same_game()) {
        note("the teleport back did not finish; the player is placed at once.");
        invoke<void>(kSetEntityCoords, ped, g_work.origin, false, false, false, false, -1.0f);
    }
    finish(Text::WatercraftNotDelivered);
}

void arrive(ULONGLONG now) {
    Entity ignored{};
    if (builtin_cheats::poll_placed_spawn(ignored) != PlacedSpawn::Held) {
        note("the game's spawn ended before the boat arrived.");
        return_player();
        return;
    }
    const auto boat = record_entity(g_work.id);
    Arrival arrival;
    arrival.exists = exists(boat);
    if (arrival.exists) {
        const auto at = invoke<Position>(kGetEntityCoords, boat, true);
        arrival.distance = std::hypot(at.x - g_work.spot.x, at.y - g_work.spot.y);
        arrival.height = at.z - g_work.spot.z;
    }
    const auto waited = now - g_work.since;
    const auto answer = check_arrival(arrival, waited);
    if (answer == ArrivalAnswer::Wait) {
        if (!g_work.player_moved) move_player();
        return;
    }
    note("arrival after " + std::to_string(waited) + " ms: exists " + (arrival.exists ? "yes" : "no") + ", " +
         std::to_string(arrival.distance) + " m from the spot, " + std::to_string(arrival.height) + " m above it.");
    if (answer == ArrivalAnswer::Seat && builtin_cheats::resume_held_spawn(boat)) {
        g_work.vehicle = boat;
        g_work.job = Job::Seat;
        return;
    }
    builtin_cheats::cancel_held_spawn();
    return_player();
}

void seat() {
    Entity ignored{};
    if (builtin_cheats::poll_placed_spawn(ignored) == PlacedSpawn::Running) return;
    const bool aboard = current_vehicle() == g_work.vehicle;
    note(std::string("spawn ended, player aboard: ") + (aboard ? "yes." : "no."));
    finish(aboard ? Text::WatercraftDelivered : Text::WatercraftDeliveredNotSeated);
}

Text run_unregister(std::uint32_t id) {
    auto owned = Ownership::NotLoaded;
    std::int32_t used = 0;
    if (!ownership(id, owned) || !ask_int("storage used", kStorageUsed, used)) return Text::WatercraftCallFailed;
    note("unregister: id " + hex(id) + ", " + name(owned) + ", storage used " + std::to_string(used) + ".");
    if (owned == Ownership::Tracked) return Text::WatercraftNotInSave;
    if (!call_manager("unregister", kUnregister, 3, [id](std::uint64_t manager) noexcept {
            return Cells{manager, id, static_cast<std::uint64_t>(kUnregisterMode)};
        }))
        return changing_call_failed();
    g_work = {};
    g_work.job = Job::ConfirmUnregister;
    g_work.id = id;
    g_work.was_loaded = owned == Ownership::Owned;
    g_work.used = used;
    g_work.since = GetTickCount64();
    return Text::WatercraftRemoving;
}

// The call also returns true for an unknown id, and a boat in a garage may have no loaded record.
void confirm_unregister(ULONGLONG now) {
    auto owned = Ownership::Owned;
    std::int32_t used = g_work.used;
    const bool read = ownership(g_work.id, owned) &&
        ask_int("storage used", kStorageUsed, used);
    const bool removed = read && unregister_confirmed(g_work.was_loaded, owned, g_work.used, used);
    const bool freed = used < g_work.used;
    if ((!removed || !freed) && now - g_work.since < kConfirmMs) return;
    note(std::string("unregister ") + (removed ? "confirmed: " : "not confirmed: ") + name(owned) +
         ", storage used " + std::to_string(g_work.used) + " -> " + std::to_string(used) + ".");
    if (removed) {
        finish(Text::WatercraftRemoved);
    } else {
        finish(read && !g_work.was_loaded ? Text::WatercraftNotInSave : Text::WatercraftNotRemoved);
    }
}

bool locate_service(ULONGLONG now) {
    auto& w = g_app;
    if (w.service.object && script_heap::still_there(w.service.object, w.service.record) &&
        (now < w.next_check || running_program() == w.service.program)) {
        if (now >= w.next_check) w.next_check = now + kServiceCheckMs;
        return true;
    }
    w.service = {};
    if (!scan_backoff::due(w.scan, now)) return false;
    const auto running = running_program();
    if (!running || !script_heap::find_first({scooter_delivery::kServiceTypeHash, kProgramHash, running}, w.service)) {
        scan_backoff::missed(w.scan, now);
        return false;
    }
    scan_backoff::reset(w.scan);
    if (w.service.program != std::exchange(w.program, w.service.program)) {
        w.order = {};
        w.press_ready = false;
    }
    w.next_check = now + kServiceCheckMs;
    note("watching Scooter Bros orders, service " + hex(w.service.object) + ".");
    return true;
}

bool write_press(std::uint32_t value, std::uint32_t& previous) {
    const auto& service = g_app.service;
    bool written = false;
    auto body = [&]() noexcept -> bool {
        written = script_heap::still_there(service.object, service.record) &&
            game_memory::read(service.object + loadout_anywhere::kScooterPress, previous) &&
            game_memory::write(service.object + loadout_anywhere::kScooterPress, value);
        return true;
    };
    return script_call::invoke_scope("Scooter Bros boats", body) == script_call::Result::Ok && written;
}

// Register is only of use in a boat that is not owned yet.
bool offer_register() {
    const auto vehicle = current_vehicle();
    if (!vehicle.IsValid() || !is_boat(invoke<std::uint64_t>(kGetEntityModel, vehicle))) return false;
    auto& w = g_app;
    if (!(vehicle == w.asked)) {
        if (g_manager.program != running_program()) g_manager = {};
        const auto id = vehicle_id(vehicle);
        auto owned = Ownership::NotLoaded;
        w.owned = id && ownership(id, owned) && owned == Ownership::Owned;
        w.asked = vehicle;
    }
    return !w.owned;
}

// Takes the number that a press of Register or Sell left in the service; 0 when there is none.
std::uint32_t take_press() {
    auto& w = g_app;
    std::uint32_t press = 0;
    if (!game_memory::read(w.service.object + loadout_anywhere::kScooterPress, press)) return 0;
    if (press <= loadout_anywhere::kShowRegister) {
        w.press_ready = true;
        const auto now = GetTickCount64();
        if (now < w.next_offer) return 0;
        w.next_offer = now + kOfferMs;
        const auto idle = offer_register() ? loadout_anywhere::kShowRegister : loadout_anywhere::kHideRegister;
        // No script runs between the read above and this write, so no press is overwritten.
        if (press != idle) (void)write_press(idle, press);
        return 0;
    }
    if (!write_press(loadout_anywhere::kHideRegister, press)) return 0;
    const bool fresh = std::exchange(w.press_ready, true);
    if (!fresh) note("Scooter Bros button press " + hex(press) + " from an earlier session ignored.");
    return fresh ? press : 0;
}

void watch_buttons() {
    const auto press = take_press();
    if (!press) return;
    const bool registering = press == loadout_anywhere::kRegisterPress;
    note(registering ? std::string("Register pressed in Scooter Bros.") :
                       "Sell confirmed in Scooter Bros: id " + hex(press) + ".");
    if (g_work.job != Job::None || (g_app.order.active && g_app.order.id == press)) {
        game_features::report_status(Text::WatercraftBusy);
        return;
    }
    auto status = find_manager();
    if (status == Text::Count) status = registering ? run_register() : run_unregister(press);
    game_features::report_status(status);
}

// Every tick: an order can start and end within a quarter of a second.
void watch_app(ULONGLONG now) {
    if (!loadout_anywhere::enabled(loadout_anywhere::Toggle::ScooterBoats)) {
        g_app = {};
        return;
    }
    if (!available() || !locate_service(now)) return;
    watch_buttons();
    AppOrder seen;
    const auto service = g_app.service.object;
    if (!game_memory::read(service + scooter_delivery::kRequestFlags, seen.flags) ||
        !game_memory::read(service + kOrderedId, seen.id) || !game_memory::read(service + kOrderedModel, seen.model))
        return;
    seen.active = (seen.flags & scooter_delivery::kOrderFlag) != 0;
    std::array<float, 3> delivered_at{};
    seen.delivered = !seen.active && game_memory::read(service + scooter_delivery::kDeliveredAt, delivered_at) &&
        delivered_at != std::array<float, 3>{};
    if (!order_ended(g_app.order, seen)) return;
    const auto& order = g_app.order;
    const bool boat = is_boat(order.model);
    note("Scooter Bros order ended: id " + hex(order.id) + ", model " + hex(order.model) + ", flags " +
         hex(order.flags) + (boat ? ", a boat, " : ", not a boat, ") +
         (order.delivered ? "delivered." : "not delivered."));
    if (!boat || !order.delivered) return;
    if (g_work.job != Job::None) {
        game_features::report_status(Text::WatercraftBusy);
        return;
    }
    auto status = find_manager();
    if (status == Text::Count) status = run_request(order.id, order.model);
    game_features::report_status(status);
}

bool handlers() noexcept {
    for (const auto hash : {kGetPlayerPed, kGetVehiclePedIsIn, kDoesEntityExist, kGetEntityModel, kGetEntityCoords,
                            kGetEntityHeading, kSetEntityCoords,
                            kDecoratorExists, kDecoratorGetBool, kDecoratorGetInt, kIsBoatModel})
        if (!native_invoker::find_handler(hash)) return false;
    return true;
}

}  // namespace

bool available() noexcept {
    return script_heap::available() && builtin_cheats::game_cheats_available() && handlers();
}
void tick() {
    watch_app(GetTickCount64());
    if (g_work.job == Job::None) return;
    const auto now = GetTickCount64();  // after watch_app, which can start a job
    if (now < g_work.next) return;
    g_work.next = now + kPollMs;
    switch (g_work.job) {
    case Job::ConfirmRegister: confirm_register(now); break;
    case Job::Search: search(); break;
    case Job::Arrive: arrive(now); break;
    case Job::Seat: seat(); break;
    case Job::Return: wait_for_return(); break;
    case Job::ConfirmUnregister: confirm_unregister(now); break;
    case Job::None: break;
    }
}

void shutdown() {
    if ((g_work.job == Job::Arrive || g_work.job == Job::Return) && native_invoker::ready()) return_player(true);
    g_work = {};
    g_manager = {};
    g_app = {};
}

}  // namespace watercraft
