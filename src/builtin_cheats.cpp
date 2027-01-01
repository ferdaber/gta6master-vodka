#include "builtin_cheats.hpp"

#include "carried.hpp"
#include "cheat_features.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "process_memory.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

namespace builtin_cheats {

namespace {

using i18n::Text;
using script_code::CodeByteWrite;
using script_code::protect_name;
using script_code::write_code;
using native_invoker::Entity;
using native_invoker::Ped;
using native_invoker::invoke;

// Shared Natives (same hashes the other feature modules use).
constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetPlayerIndex = 0x26A8372BB81C7A4F;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kGetCurrentPedWeapon = 0x465FE2ABC5781BB4;
constexpr std::uint64_t kGetPlayerWantedLevel = 0xF6740262543ACD06;
constexpr std::uint64_t kSetPlayerWantedLevel = 0x88C97E5E37D82C5F;
constexpr std::uint64_t kSetVehicleFixed = 0x562E51A9867EED7D;
constexpr std::uint64_t kReferenceVehicleFuelValue = 0x27AF2B2CB362AC7B;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kClearWeatherOverride = 0xECE1B51627A201A3;  // no arguments
constexpr std::uint64_t kGetClockHours = 0x3D4E6E6637D30DF7;
constexpr std::uint64_t kGetClockMinutes = 0x47DC2440B1E9DDCE;
constexpr std::uint64_t kGetClockSeconds = 0x9D4A0F7F49EFE541;
constexpr std::uint64_t kSetClockLikeGame = 0x1772F4E2FE7B8AF5;      // (h, m, s), as f_041dec calls it

// Natives that only the built-in cheat handlers call (unnamed; roles from the cheat they serve).
constexpr std::uint64_t kSetIncendiaryAmmo = 0x080FFE81EDA3499E;   // (playerIdx, bool)
constexpr std::uint64_t kSetExplosiveAmmo = 0xFC2FB742A0E6A6F3;    // (playerIdx, bool)
constexpr std::uint64_t kSetPlayerModifier = 0x1AC032FA6C0B6635;   // (playerIdx, slot, float)
constexpr std::uint64_t kSetPedFallLimit = 0x904A2993EA9F3327;     // (ped, float)
constexpr std::uint64_t kStartFilter = 0x5EB9148687FC9B77;         // (u32 hash, int)
constexpr std::uint64_t kStopFilter = 0x0A91EC79125A3413;          // (u32 hash)
constexpr std::uint64_t kHeatGet = 0x1DF6322485C715F2;             // (ped, key, ped, bool) -> u32
constexpr std::uint64_t kHeatClear = 0xD2E370F78B14A944;           // (ped, key, Entity)
constexpr std::uint64_t kHeatHasRecord = 0xEA75345552BFE39C;       // (ped, key, bool) -> bool
constexpr std::uint64_t kHeatSet = 0xBB220F6518A9D70E;             // (ped, key, ped, level, bool, bool, float, bool)
constexpr std::uint64_t kClearWanted = 0x6D738559B1B46693;         // (ped)
constexpr std::uint64_t kGiveParachute = 0xECDECAA4EBA97F19;       // (ped, bool, int)
constexpr std::uint64_t kGetLastVehicle = 0x1BAF6545A8D34CFD;      // (ped) -> Entity
constexpr std::uint64_t kRepairPrepare = 0xE645C63385285F13;       // (vehicle, bool)

constexpr ULONGLONG kReapplyMs = 750;

enum class GameCheatKind { Plain, VehicleSpawn, WeatherVariantOne };
// placed_model (VehicleSpawn only): replaces the model the handler put in the spawn request.
Text run_game_cheat(const char* name, std::uint32_t offset, GameCheatKind kind = GameCheatKind::Plain,
                    std::uint64_t placed_model = 0);
void tick_spawn_watch() noexcept;

std::atomic<bool> g_enabled[kToggleCount]{};
std::atomic<bool> g_stopping{};

// Game-script-thread-only state.
struct PedTrack {
    Ped ped{};
    ULONGLONG last{};
};
PedTrack g_nofall;
int g_incendiary_index = -1;
ULONGLONG g_incendiary_last{};
// Explosive Shotgun.
std::atomic<bool> g_shotgun_clear_requested{};
std::atomic<bool> g_shotgun_grant_pending{};
bool g_shotgun_touched{};
int g_shotgun_index = -1;
int g_shotgun_flag = -1;
ULONGLONG g_shotgun_last{};
ULONGLONG g_shotgun_grant_next{};
int g_shotgun_grant_attempts{};
// Screen filters.
std::uint16_t g_filters_applied{};
Ped g_filters_ped{};
// Vehicle spawn watch (script thread): logs the game's spawn state until it returns to zero.
struct SpawnWatch {
    bool active{};
    std::int32_t last_state{};
    ULONGLONG started{};
    ULONGLONG last_poll{};
    const char* name{};
    bool placed{};          // started by start_placed_spawn
    ULONGLONG in_state{};   // time in last_state, counted only while the polls keep coming
    ULONGLONG watched{};    // the same for the whole spawn
    ULONGLONG unreadable{};
    bool hold{};            // stop when the place is known
    bool own_vehicle{};     // resume_held_spawn gave it a vehicle
} g_spawn_watch;
// Result of the last placed spawn, until poll_placed_spawn takes it.
struct PlacedResult {
    PlacedSpawn status{PlacedSpawn::None};
    Entity vehicle{};
    SpawnSpot spot{};
} g_placed;

bool handlers(std::initializer_list<std::uint64_t> hashes) noexcept {
    if (!native_invoker::ready()) return false;
    for (const auto hash : hashes)
        if (!native_invoker::find_handler(hash)) return false;
    return true;
}

void note(const std::string& line) { gta6master_log::write("In-game cheats: " + line); }

const char* toggle_name(std::size_t index) noexcept {
    switch (static_cast<Toggle>(index)) {
    case Toggle::NoFallDamage: return "No Fall Damage";
    case Toggle::IncendiaryAmmo: return "Incendiary Ammo";
    case Toggle::ExplosiveShotgun: return "Explosive Shotgun";
    default: break;
    }
    if (index >= kFirstFilterToggle && index < kToggleCount) return kFilterNames[index - kFirstFilterToggle];
    return "?";
}

bool exists(const Entity& entity) noexcept {
    return entity.IsValid() && invoke<bool>(kDoesEntityExist, entity);
}

// The player's ped, or an invalid handle while it is missing (loading, switching character).
Ped current_ped() noexcept {
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    return exists(ped) ? ped : Ped{};
}

// Player index, or -1 when the Native fails. The Natives take it as a byte.
int player_index() noexcept {
    const auto index = invoke<std::int32_t>(kGetPlayerIndex);
    return index >= 0 && index <= 255 ? index : -1;
}

std::uint16_t desired_filters() noexcept {
    std::uint16_t mask = 0;
    for (int i = 0; i < kFilterCount; ++i)
        if (g_enabled[kFirstFilterToggle + static_cast<std::size_t>(i)].load(std::memory_order_acquire))
            mask = static_cast<std::uint16_t>(mask | (1u << i));
    return mask;
}

bool any_desired() noexcept {
    for (const auto& flag : g_enabled)
        if (flag.load(std::memory_order_acquire)) return true;
    return false;
}

// ---- No Fall Damage ----------------------------------------------------------------------
void nofall_apply(const Ped& ped) noexcept {
    const auto index = player_index();
    if (index >= 0) invoke<void>(kSetPlayerModifier, index, kNoFallPlayerSlot, kNoFallSlotEnableValue);
    invoke<void>(kSetPedFallLimit, ped, kNoFallPedEnableValue);
}

void nofall_undo(const Ped& ped, bool ped_exists) noexcept {
    if (ped_exists) invoke<void>(kSetPedFallLimit, ped, kNoFallPedDisableValue);
    const auto index = player_index();
    if (index >= 0) invoke<void>(kSetPlayerModifier, index, kNoFallPlayerSlot, kNoFallSlotDisableValue);
}

// Applies on the current ped, undoes on the previous one (if it still exists) when the ped changes
// or the toggle goes off, and reapplies about every 750 ms.
void tick_nofall(bool want, const Ped& current, ULONGLONG now) noexcept {
    if (g_nofall.ped.IsValid() && (!want || !(g_nofall.ped == current))) {
        nofall_undo(g_nofall.ped, exists(g_nofall.ped));
        note("No Fall Damage undone.");
        g_nofall = {};
    }
    if (!want || !current.IsValid()) return;
    if (!(g_nofall.ped == current) || now - g_nofall.last >= kReapplyMs) {
        if (!(g_nofall.ped == current)) note("No Fall Damage applied to the current ped.");
        nofall_apply(current);
        g_nofall.ped = current;
        g_nofall.last = now;
    }
}

// ---- Incendiary Ammo ---------------------------------------------------------------------
void tick_incendiary(bool want, ULONGLONG now) noexcept {
    const auto index = (want || g_incendiary_index >= 0) ? player_index() : -1;
    if (g_incendiary_index >= 0 && (!want || index != g_incendiary_index)) {
        invoke<void>(kSetIncendiaryAmmo, g_incendiary_index, false);
        note("Incendiary Ammo undone.");
        g_incendiary_index = -1;
    }
    if (!want || index < 0) return;
    if (index != g_incendiary_index || now - g_incendiary_last >= kReapplyMs) {
        if (index != g_incendiary_index) note("Incendiary Ammo applied to the current player.");
        invoke<void>(kSetIncendiaryAmmo, index, true);
        g_incendiary_index = index;
        g_incendiary_last = now;
    }
}

// ---- Explosive Shotgun -------------------------------------------------------------------
void tick_shotgun(bool want, const Ped& ped, ULONGLONG now) noexcept {
    if (!want) {
        // Always clear the flag when the toggle goes off, even if it was never set.
        if (g_shotgun_touched || g_shotgun_clear_requested.exchange(false, std::memory_order_acq_rel)) {
            const auto index = player_index();
            if (index >= 0) {
                invoke<void>(kSetExplosiveAmmo, index, false);
                note("Explosive Shotgun flag cleared.");
            }
            g_shotgun_touched = false;
            g_shotgun_index = -1;
            g_shotgun_flag = -1;
        }
        g_shotgun_grant_pending.store(false, std::memory_order_release);
        return;
    }
    g_shotgun_clear_requested.store(false, std::memory_order_release);
    if (g_shotgun_grant_pending.load(std::memory_order_acquire) && now >= g_shotgun_grant_next) {
        // The game's own grant (f_041694) on enable; it also sets the flag from the current weapon.
        g_shotgun_grant_next = now + 2000;
        const auto status = run_game_cheat("Explosive Shotgun", kHandlerExplosiveShotgun);
        if (status == Text::CheatApplied) {
            g_shotgun_grant_pending.store(false, std::memory_order_release);
            g_shotgun_touched = true;
        } else if (++g_shotgun_grant_attempts >= 3) {
            g_shotgun_grant_pending.store(false, std::memory_order_release);
            game_features::report_status(status);
            note("Explosive Shotgun: the game's grant failed after 3 attempts; the flag still follows the held weapon.");
        }
    }
    if (!ped.IsValid()) return;
    const auto index = player_index();
    if (index < 0) return;
    std::uint32_t weapon = 0;
    const bool read = invoke<bool>(kGetCurrentPedWeapon, ped, &weapon, std::int32_t{0}, false);
    const int flag = read && weapon == kShortstrawWeapon ? 1 : 0;
    if (flag != g_shotgun_flag || index != g_shotgun_index || now - g_shotgun_last >= kReapplyMs) {
        if (flag != g_shotgun_flag) note(flag ? "Explosive Shotgun flag on (Shortstraw held)."
                                              : "Explosive Shotgun flag off (another weapon held).");
        invoke<void>(kSetExplosiveAmmo, index, flag != 0);
        g_shotgun_flag = flag;
        g_shotgun_index = index;
        g_shotgun_last = now;
        g_shotgun_touched = true;
    }
}

// ---- Screen filters ----------------------------------------------------------------------
void tick_filters(const Ped& ped) noexcept {
    const auto desired = desired_filters();
    if (!desired && !g_filters_applied) {
        g_filters_ped = {};
        return;
    }
    // A new ped (character switch) restarts the active filters once. With no ped (loading) the
    // applied set is left alone until one is back.
    bool restart = false;
    if (ped.IsValid()) {
        restart = g_filters_ped.IsValid() && !(g_filters_ped == ped) && g_filters_applied != 0;
        g_filters_ped = ped;
    } else if (desired) {
        return;
    }
    const auto ops = plan_filter_ops(desired, g_filters_applied, restart);
    for (int i = 0; i < kFilterCount; ++i) {
        if (ops.stop & (1u << i)) invoke<void>(kStopFilter, filter_hash(i));
    }
    for (int i = 0; i < kFilterCount; ++i) {
        if (ops.start & (1u << i)) invoke<void>(kStartFilter, filter_hash(i), std::int32_t{0});
    }
    if (ops.stop || ops.start) {
        g_filters_applied = apply_filter_ops(g_filters_applied, ops);
        char line[160];
        std::snprintf(line, sizeof(line), "screen filters: stopped mask 0x%04X, started mask 0x%04X, active mask 0x%04X%s.",
            ops.stop, ops.start, g_filters_applied, restart ? " (restarted after a ped change)" : "");
        note(line);
    }
}

void tick_impl() noexcept {
    if (!native_invoker::ready()) return;
    const bool desired = any_desired();
    const bool applied = g_nofall.ped.IsValid() || g_incendiary_index >= 0 ||
        g_shotgun_touched || g_shotgun_clear_requested.load(std::memory_order_acquire) ||
        g_filters_applied != 0 || g_spawn_watch.active;
    if (!desired && !applied) return;
    tick_spawn_watch();
    const auto now = GetTickCount64();
    const auto ped = current_ped();
    tick_nofall(g_enabled[static_cast<std::size_t>(Toggle::NoFallDamage)].load(std::memory_order_acquire), ped, now);
    tick_incendiary(g_enabled[static_cast<std::size_t>(Toggle::IncendiaryAmmo)].load(std::memory_order_acquire), now);
    tick_shotgun(g_enabled[static_cast<std::size_t>(Toggle::ExplosiveShotgun)].load(std::memory_order_acquire), ped, now);
    tick_filters(ped);
}

// ---- The game's own cheat handlers (script_call) ---------------------------------------------
template <typename T>
bool mem_read(std::uintptr_t address, T& value) noexcept {
    return game_memory::read(address, value);
}
template <typename T>
bool mem_write(std::uintptr_t address, const T& value) noexcept {
    return game_memory::write(address, value);
}

std::string hex(unsigned long long value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", value);
    return text;
}

// Runs one of the game's cheat handlers: handler(manager, true) through script_call. Script thread
// only. Every step that fails stops with its own log line and a status message.
Text run_game_cheat(const char* name, std::uint32_t offset, GameCheatKind kind, std::uint64_t placed_model) {
    const std::string label = std::string("game cheat '") + name + "' (f_" + hex(offset) + ")";
    auto stop = [&](const std::string& why, Text status) {
        note(label + " not run: " + why);
        return status;
    };
    if (!native_invoker::ready()) return stop("the game is not ready", Text::LocalPlayerNotReady);
    if (!script_call::usable())
        return stop(script_call::suspect() ? "script_call is latched off after an earlier failure"
                                           : "script_call was not found at startup", Text::GameCheatUnavailable);
    // A script context, not a thread: script_call borrows a thread for each call.
    const auto context = native_invoker::find_script_context_for_programs({kCheatsProgramHash, kGamemodesProgramHash});
    if (!context.context) return stop("no running script context that runs both c3607fd5 and 17ca1d94", Text::GameCheatFailed);
    static std::atomic<bool> logged_context{false};
    if (!logged_context.exchange(true))
        note("game cheats use script context id " + std::to_string(context.id) + " (" + hex(context.context) +
             "), status " + std::to_string(context.status) + ", root hash " + hex(context.root_hash) + ", matched as " +
             (context.kind == script_context::MatchKind::Root ? "the root program" : "an import") + ".");

    cheat_features::Manager manager;
    const char* why = nullptr;
    if (!cheat_features::locate_manager(manager, why, true))
        return stop(std::string("manager: ") + (why ? why : "unknown"), Text::GameCheatNoManager);
    const auto flags_before = manager.flags;

    // A vehicle spawn is one request object reused by all 21 handlers: a nonzero state means a
    // spawn is still running and the handler would be ignored.
    std::uintptr_t request = 0;
    if (kind == GameCheatKind::VehicleSpawn) {
        std::int32_t state = 0;
        if (mem_read(manager.object + kManagerSpawnRequestOffset, request) && request >= 0x10000) {
            if (!mem_read(request + kSpawnRequestStateOffset, state))
                return stop("the spawn request state could not be read", Text::GameCheatFailed);
            if (spawn_running(state)) return stop("a spawn is already running, state=" + std::to_string(state),
                                                  Text::GameCheatSpawnRunning);
        } else {
            request = 0;  // no request object yet: the handler creates it
        }
    }

    // Each round (activation, handler) is one script_call. The manager is resolved AGAIN inside the
    // script VM lock, where the GC cannot move it; the address found before the lock is never used
    // for a call. Nothing in these callbacks allocates or logs: they run under the fault guard.
    struct Round {
        std::uint32_t offset{};
        bool handler{};
        GameCheatKind kind{};
        // results, read inside the lock
        std::uintptr_t object{};
        std::uint32_t flags_after{};
        bool flags_read{};
        std::uint8_t saved_variant{};
        bool variant_changed{};
        bool variant_restored{};
        std::int32_t spawn_state{-1};
        bool spawn_read{};
        std::uint64_t placed_model{};
        bool model_placed{};
        bool spawn_withdrawn{};
    };
    auto fill_round = [](Round& r, script_call::CallSpec& spec) noexcept -> bool {
        cheat_features::Manager current;
        const char* why = nullptr;
        if (!cheat_features::revalidate_manager(current, why)) { spec.refusal = why; return false; }
        if (r.handler && !cheat_system_active(current.flags)) {
            spec.refusal = "the cheat system is not active";
            return false;
        }
        if (r.handler && r.kind == GameCheatKind::WeatherVariantOne) {
            std::uint8_t one = 1;
            if (!mem_read(current.object + kManagerVariantOffset, r.saved_variant)) {
                spec.refusal = "the handler variant byte could not be read";
                return false;
            }
            if (!mem_write(current.object + kManagerVariantOffset, one)) {
                spec.refusal = "the handler variant byte could not be set";
                return false;
            }
            r.variant_changed = true;
        }
        r.object = current.object;
        spec.code_offset = r.offset;
        spec.program = current.program;
        spec.argc = 2;
        spec.args[0] = current.object;
        spec.args[1] = 1;
        return true;
    };
    auto after_round = [](Round& r, bool finished) noexcept {
        // Still inside the lock: r.object is valid here and nowhere else.
        if (!r.object) return;
        r.flags_read = mem_read(r.object + kManagerFlagsOffset, r.flags_after);
        if (r.variant_changed && !r.variant_restored)
            r.variant_restored = mem_write(r.object + kManagerVariantOffset, r.saved_variant);
        if (r.kind == GameCheatKind::VehicleSpawn && r.handler) {
            std::uintptr_t request = 0;
            r.spawn_read = mem_read(r.object + kManagerSpawnRequestOffset, request) && request >= 0x10000 &&
                           mem_read(request + kSpawnRequestStateOffset, r.spawn_state);
            if (r.placed_model && finished && r.spawn_read) {
                // The state machine first runs in a later script frame, so nothing has read the
                // model yet. If it cannot be replaced, state 0 withdraws the request: the game's
                // tick then only unregisters itself, and no Bulldozer appears.
                SpawnRequestView view;
                std::uint64_t written = 0;
                view.state = r.spawn_state;
                r.model_placed = mem_read(request + kSpawnRequestModelOffset, view.model) &&
                                 mem_read(request + kSpawnRequestVariantOffset, view.variant) &&
                                 mem_read(request + kSpawnRequestEnteredOffset, view.entered) &&
                                 placement_request_fresh(view) &&
                                 mem_write(request + kSpawnRequestModelOffset, r.placed_model) &&
                                 mem_read(request + kSpawnRequestModelOffset, written) && written == r.placed_model;
                if (!r.model_placed && view.state == 1)
                    r.spawn_withdrawn = mem_write(request + kSpawnRequestStateOffset, std::int32_t{0});
            }
        }
    };
    auto run_round = [&](Round& r, const char* caller) {
        auto fill = [&](script_call::CallSpec& spec) noexcept { return fill_round(r, spec); };
        auto after = [&](bool finished) noexcept { after_round(r, finished); };
        const auto result = script_call::invoke(context.context, caller, fill, after);
        if (r.variant_changed && !r.variant_restored) {
            // The call never ran (enter failed): put the variant back from outside the lock.
            cheat_features::Manager again;
            const char* reason = nullptr;
            if (cheat_features::revalidate_manager(again, reason) &&
                mem_write(again.object + kManagerVariantOffset, r.saved_variant))
                r.variant_restored = true;
            else
                note(label + ": the handler variant byte could not be put back after a failed call.");
        }
        return result;
    };

    if (!cheat_system_active(manager.flags)) {
        Round activate;
        activate.offset = kActivateCheatSystem;
        const auto result = run_round(activate, "In-game cheats (activate)");
        if (result != script_call::Result::Ok)
            return stop(std::string("f_0975a2 (activate): ") + script_call::describe(result), Text::GameCheatFailed);
        if (!activate.flags_read || !cheat_system_active(activate.flags_after))
            return stop("the active bit (flags&2) is still clear after f_0975a2, flags=" + hex(activate.flags_after),
                        Text::GameCheatFailed);
    }

    Round main_round;
    main_round.offset = offset;
    main_round.handler = true;
    main_round.kind = kind;
    main_round.placed_model = placed_model;
    const auto result = run_round(main_round, "In-game cheats");

    std::string line = label + ": context=" + hex(context.context) + " id=" + std::to_string(context.id) + " root=" + hex(context.root_hash) +
        " manager=" + hex(main_round.object) + " flags before=" + hex(flags_before) + " after=" +
        (main_round.flags_read ? hex(main_round.flags_after) : std::string("?")) + " result=" + script_call::describe(result);
    if (result != script_call::Result::Ok) {
        note(line);
        return Text::GameCheatFailed;
    }
    if (placed_model && !main_round.model_placed) {
        note(line + "; the model could not be put in the spawn request" +
             (main_round.spawn_withdrawn ? ", the request was withdrawn." : "."));
        return Text::GameCheatFailed;
    }
    if (kind == GameCheatKind::VehicleSpawn && main_round.spawn_read) {
        line += " spawn state=" + std::to_string(main_round.spawn_state);
        if (placed_model) line += " model=" + hex(placed_model);
        // The game allows one spawn at a time, so a placed spawn still watched here has ended.
        if (g_spawn_watch.active && g_spawn_watch.placed) g_placed = {PlacedSpawn::Lost, {}};
        const auto now = GetTickCount64();
        g_spawn_watch = {true, main_round.spawn_state, now, now, name, placed_model != 0, 0};
        if (placed_model) g_placed = {PlacedSpawn::Running, {}};
    }
    note(line);
    return Text::CheatApplied;
}

// ---- Slot cheats (Attack Force, Vehicle Force, Exploding Balls, Exploding Bottles) ----------------
// Spec: re-kit/reports/slot-cheats-re-report.md, sections 4 and 7. Everything below runs on the game
// script thread, except the atomics the menu reads and writes.

// Guarded reads for resolve_cheat_statics (game_memory: a plain copy, run on every slot tick).
using ProcessReader = game_memory::Reader;

std::atomic<SlotCheat> g_slot_desired{SlotCheat::None};    // menu: the wanted cheat
std::atomic<SlotCheat> g_slot_owned_view{SlotCheat::None}; // mirror of g_slot.owned for the menu
std::atomic<SlotStatus> g_slot_status{SlotStatus::Idle};
std::atomic<bool> g_slot_balls_waiting{};                  // Balls is waiting to go off
std::atomic<bool> g_pair_desired{};  // menu: Vehicle Force beside Attack Force (only with g_slot_desired == AF)

// The force pair (Attack Force and Vehicle Force together, defined further down).
struct PairState {
    bool owned{};    // the three Vehicle Force checks compare with AF (confirmed by a read)
    bool touched{};  // pair_touched_after: something of the pair may be left; clean up, and gate AF/VF alone
    std::uintptr_t program{};    // program and code base the pair wrote to (reload detection)
    std::uintptr_t code_base{};
    ULONGLONG unreadable_since{};  // track_code_unreadable
    ULONGLONG next_attempt{};
    ULONGLONG next_failure_log{};
} g_pair;
std::atomic<bool> g_pair_stuck{};  // menu: VF acts with AF and cannot be put back (pair_shown_stuck)
bool pair_blocks(SlotCheat cheat) noexcept;

constexpr ULONGLONG kSlotContextRefreshMs = 5000;
constexpr ULONGLONG kSlotManagerLostGiveUpMs = 30000;
constexpr ULONGLONG kSlotRetryMs = 2000;

struct SlotState {
    SlotCheat owned{SlotCheat::None};  // the slot holds this cheat's ID because we wrote it
    std::uintptr_t owned_object{};     // manager address when we switched on (GC move / replacement check)
    ULONGLONG on_since{};
    bool suspended{};                  // the game suspended cheats while ours was on
    bool af_cleanup_done{};
    std::uint32_t guard_id{};          // the ID whose copy in static 0x224 is zeroed
    bool prev_flags_known{};
    std::uint32_t prev_flags{};
    bool prev_keep_saving{};
    ULONGLONG lost_since{};
    bool moved_logged{};
    // Exploding Balls off
    ULONGLONG balls_wait_since{};
    ULONGLONG armed_empty_since{};
    BallsOff balls_last{BallsOff::Now};
    // Context cache (the context search walks the whole script table)
    std::uintptr_t context{};
    ULONGLONG context_checked{};
    // Throttles
    ULONGLONG next_off_attempt{};
    ULONGLONG next_guard_log{};
    ULONGLONG next_idle_poll{};
    ULONGLONG next_pair_wait_log{};
    bool calls_off_logged{};
    bool penalty_warned{};
} g_slot;

// What one look at the manager and the statics found. Plain guarded reads, no allocation.
struct SlotSnapshot {
    bool manager_valid{};
    cheat_features::Manager manager{};
    std::uint32_t slot{};
    CheatStatics statics{};
    std::uint8_t static_suspended{};
    std::uint32_t saved_id{};
};

std::string slot_hex(std::uint32_t value) { return hex(value); }

// The main story context, cached. The search walks the script table, so it runs at most every 5 s
// unless `force` is set.
std::uintptr_t slot_context(bool force) noexcept {
    const auto now = GetTickCount64();
    if (!force && g_slot.context && now - g_slot.context_checked < kSlotContextRefreshMs) return g_slot.context;
    g_slot.context_checked = now;
    g_slot.context = native_invoker::find_script_context_for_programs({kCheatsProgramHash, kGamemodesProgramHash}).context;
    return g_slot.context;
}

SlotSnapshot read_slot_snapshot(std::uintptr_t context) noexcept {
    SlotSnapshot s;
    const char* why = nullptr;
    s.manager_valid = cheat_features::revalidate_manager(s.manager, why) &&
        mem_read(s.manager.object + kManagerSlotOffset, s.slot);
    s.statics = resolve_cheat_statics(ProcessReader{}, context, s.manager_valid ? s.manager.program : 0);
    if (s.statics.ok && (!mem_read(s.statics.address(kStaticSuspended), s.static_suspended) ||
                         !mem_read(s.statics.address(kStaticSavedId), s.saved_id))) {
        s.statics.ok = false;
        s.statics.failure = "the suspend statics could not be read";
    }
    return s;
}

// Logs the resolved statics once per distinct context, root, record and address (rule 3).
void log_statics(std::uintptr_t context, const CheatStatics& s) {
    static std::uintptr_t last_context{}, last_root{}, last_record{}, last_address{};
    static const char* last_failure{};
    if (s.ok) {
        const auto address = s.address(kStaticSavedId);
        if (context == last_context && s.root == last_root && s.record == last_record && address == last_address) return;
        last_context = context;
        last_root = s.root;
        last_record = s.record;
        last_address = address;
        last_failure = nullptr;
        note("slot cheats: suspend protection resolved: context=" + hex(context) + " root=" + hex(s.root) + " (hash " +
             hex(s.root_hash) + ") statics=" + hex(s.statics) + " record " + std::to_string(s.record_index) + " at " +
             hex(s.record) + " program=" + hex(s.program) + " base=" + hex(s.base) +
             (s.size_checked ? " (size 0x498 checked)" : " (last record, size not checked)") + " static 0x224 at " +
             hex(address) + ".");
        return;
    }
    if (s.failure == last_failure && context == last_context) return;
    last_failure = s.failure;
    last_context = context;
    last_root = last_record = last_address = 0;
    note(std::string("slot cheats: suspend protection NOT resolved (context=") + hex(context) + "): " +
         (s.failure ? s.failure : "unknown") + ". None of the four can be switched on.");
}

std::string slot_state_text(const SlotSnapshot& s) {
    if (!s.manager_valid) return "manager not valid";
    std::string text = "slot " + slot_hex(s.slot) + ", flags " + slot_hex(s.manager.flags);
    if (s.statics.ok)
        text += ", static 0x220=" + std::to_string(s.static_suspended) + " 0x224=" + slot_hex(s.saved_id);
    else
        text += ", statics unresolved";
    return text;
}

void set_slot_owned(SlotCheat cheat) noexcept {
    g_slot.owned = cheat;
    g_slot_owned_view.store(cheat, std::memory_order_release);
}

// Clears the wanted cheat only if it is still `cheat` (the menu may have chosen another meanwhile).
// Vehicle Force beside Attack Force goes with it.
void clear_desired_if(SlotCheat cheat) noexcept {
    auto expected = cheat;
    if (g_slot_desired.compare_exchange_strong(expected, SlotCheat::None, std::memory_order_acq_rel) &&
        cheat == SlotCheat::AttackForce)
        g_pair_desired.store(false, std::memory_order_release);
}

bool keep_saving_on() noexcept {
    return cheat_features::toggle_enabled(cheat_features::Toggle::KeepSavingAndProgress);
}

// Writes 0 to static 0x224 when it holds our guard ID during a suspension, and reads it back. A
// plain guarded write: the statics block is not a GC object (spec 7.3).
void zero_saved_id_if_needed(const SlotSnapshot& s, const char* when) {
    if (!should_zero_saved_id(g_slot.guard_id, s.statics.ok, s.static_suspended, s.saved_id)) return;
    const std::uint32_t zero = 0;
    std::uint32_t back = 0xFFFFFFFFu;
    const bool wrote = mem_write(s.statics.address(kStaticSavedId), zero) &&
        mem_read(s.statics.address(kStaticSavedId), back) && back == 0;
    const auto now = GetTickCount64();
    if (wrote || now >= g_slot.next_guard_log) {
        g_slot.next_guard_log = now + 5000;
        note(std::string("slot cheats: suspend (") + when + "): static 0x224 at " + hex(s.statics.address(kStaticSavedId)) +
             " " + slot_hex(s.saved_id) + " -> " + (wrote ? "0x0" : "?") + (wrote ? " (read back 0)" : " FAILED to write") +
             ", so the game's resume cannot switch " + slot_cheat_name(slot_cheat_from_id(g_slot.guard_id)) +
             " back on with the save penalty; " + slot_state_text(s) + ".");
    }
}

// Reads the two ball sets through the statics (never kept: the GC may move them between ticks).
struct BallSets {
    bool read{};
    bool spawned_present{};
    std::int32_t spawned_count{};
    bool armed_present{};
    std::int32_t armed_count{};
};
BallSets read_ball_sets(const CheatStatics& statics) noexcept {
    BallSets b;
    if (!statics.ok) return b;
    std::uintptr_t spawned = 0, armed = 0;
    if (!mem_read(statics.address(kStaticBallsSpawned), spawned) || !mem_read(statics.address(kStaticBallsArmed), armed))
        return b;
    b.spawned_present = spawned != 0;
    b.armed_present = armed != 0;
    if (b.spawned_present && !mem_read(spawned + kSetCountOffset, b.spawned_count)) return b;
    if (b.armed_present && !mem_read(armed + kSetCountOffset, b.armed_count)) return b;
    b.read = true;
    return b;
}

// Keeps g_slot.armed_empty_since up to date from a fresh read of the sets.
void track_armed(const BallSets& b, ULONGLONG now) noexcept {
    g_slot.armed_empty_since = track_armed_empty_since(g_slot.armed_empty_since, b.read, b.armed_present, b.armed_count, now);
}

BallsInput balls_input(const BallSets& b, ULONGLONG now, bool waiting) noexcept {
    BallsInput in;
    in.spawned_present = b.spawned_present;
    in.spawned_count = b.spawned_count;
    in.armed_present = b.armed_present;
    in.armed_count = b.armed_count;
    in.ms_since_on = g_slot.on_since ? now - g_slot.on_since : 0;
    in.ms_armed_empty = g_slot.armed_empty_since ? now - g_slot.armed_empty_since : 0;
    in.ms_waiting = waiting && g_slot.balls_wait_since ? now - g_slot.balls_wait_since : 0;
    return in;
}

const char* balls_off_name(BallsOff value) noexcept {
    switch (value) {
    case BallsOff::Now: return "safe now";
    case BallsOff::WaitNoSet: return "the spawned set is null";
    case BallsOff::WaitSpawning: return "the balls are still spawning";
    case BallsOff::WaitArmed: return "a thrown ball is armed (or the armed set emptied less than 1 s ago)";
    case BallsOff::Timeout: return "timed out after 15 s";
    }
    return "?";
}

// One locked script_call round for a slot cheat. Everything that decides, reads or writes the slot
// runs inside the VM lock, on the manager revalidated there.
enum class SlotRoundKind { On, Off, AfCleanup };
struct SlotRound {
    SlotRoundKind kind{};
    SlotCheat cheat{};
    std::uint32_t id{};
    std::uintptr_t context{};
    bool need_zero_slot{};   // AfCleanup during a suspension: the condition is slot == 0
    BallsInput balls{};      // Balls off: the times; the counts are read again inside the lock
    // Results, read inside the lock.
    std::uintptr_t object{};
    std::uint32_t flags_before{};
    std::uint32_t flags_after{};
    bool flags_after_read{};
    std::uint32_t slot_before{};
    std::uint32_t slot_after{};
    bool slot_after_read{};
    bool wrote{};
    bool finished{};
};

bool fill_slot_round(SlotRound& r, script_call::CallSpec& spec) noexcept {
    cheat_features::Manager current;
    const char* why = nullptr;
    if (!cheat_features::revalidate_manager(current, why)) { spec.refusal = why; return false; }
    std::uint32_t slot = 0;
    if (!mem_read(current.object + kManagerSlotOffset, slot)) { spec.refusal = "the slot could not be read"; return false; }
    r.object = current.object;
    r.flags_before = current.flags;
    r.slot_before = slot;
    SlotCall call;
    switch (r.kind) {
    case SlotRoundKind::On: {
        const auto statics = resolve_cheat_statics(ProcessReader{}, r.context, current.program);
        std::uint8_t suspended = 0;
        std::uint32_t saved = 0;
        const bool statics_ok = statics.ok && mem_read(statics.address(kStaticSuspended), suspended) &&
            mem_read(statics.address(kStaticSavedId), saved);
        const auto refusal = may_switch_on({true, current.flags, slot, statics_ok, suspended, saved, false});
        if (refusal != SlotRefusal::None) { spec.refusal = describe(refusal); return false; }
        call = slot_on_call(r.cheat, current.object);
        break;
    }
    case SlotRoundKind::Off: {
        if (!cheat_system_active(current.flags)) { spec.refusal = "the cheat system is not active"; return false; }
        if (slot != r.id) { spec.refusal = "the slot does not hold our ID"; return false; }
        if (r.cheat == SlotCheat::ExplodingBalls) {
            const auto statics = resolve_cheat_statics(ProcessReader{}, r.context, current.program);
            const auto sets = read_ball_sets(statics);
            if (!sets.read) { spec.refusal = "the ball sets could not be read"; return false; }
            auto in = r.balls;
            in.spawned_present = sets.spawned_present;
            in.spawned_count = sets.spawned_count;
            in.armed_present = sets.armed_present;
            in.armed_count = sets.armed_count;
            in.ms_waiting = 0;  // a timeout never calls the handler
            if (balls_off_decision(in) != BallsOff::Now) { spec.refusal = "the balls are not safe to remove now"; return false; }
        }
        call = slot_off_call(r.cheat, current.object);
        break;
    }
    case SlotRoundKind::AfCleanup:
        if (slot == kAttackForceId || slot == kVehicleForceId) {
            spec.refusal = "the slot holds Attack Force or Vehicle Force, which use the same fields";
            return false;
        }
        if (r.need_zero_slot && slot != 0) { spec.refusal = "the slot is not empty"; return false; }
        call = slot_off_call(SlotCheat::AttackForce, current.object);
        break;
    }
    if (!call.offset) { spec.refusal = "no script function for this cheat"; return false; }
    spec.code_offset = call.offset;
    spec.program = current.program;
    spec.argc = call.argc;
    for (std::uint32_t i = 0; i < call.argc; ++i) spec.args[i] = call.args[i];
    return true;
}

void after_slot_round(SlotRound& r, bool finished) noexcept {
    r.finished = finished;
    if (!r.object) return;
    r.flags_after_read = mem_read(r.object + kManagerFlagsOffset, r.flags_after);
    std::uint32_t slot = 0;
    if (!mem_read(r.object + kManagerSlotOffset, slot)) return;
    if (r.kind == SlotRoundKind::On && finished && slot == 0) {
        // The handler has finished: now the ID may go in (AF's checks need +160 to exist first).
        r.wrote = mem_write(r.object + kManagerSlotOffset, r.id);
    } else if (r.kind == SlotRoundKind::Off && slot == r.id) {
        // Also after a failed off call: an empty slot makes every check fail, which is safe.
        const std::uint32_t zero = 0;
        r.wrote = mem_write(r.object + kManagerSlotOffset, zero);
    }
    r.slot_after_read = mem_read(r.object + kManagerSlotOffset, r.slot_after);
}

script_call::Result run_slot_round(SlotRound& r, const char* caller) noexcept {
    auto fill = [&](script_call::CallSpec& spec) noexcept { return fill_slot_round(r, spec); };
    auto after = [&](bool finished) noexcept { after_slot_round(r, finished); };
    return script_call::invoke(r.context, caller, fill, after);
}

// Slot = 0 inside the VM lock with no script call (the Balls timeout, and shutdown while the balls
// are not safe). Only when the slot still holds our ID.
struct SlotClear {
    std::uint32_t id{};
    std::uintptr_t object{};
    std::uint32_t flags{};
    std::uint32_t slot_before{};
    std::uint32_t slot_after{};
    bool wrote{};
    const char* refusal{};
};
script_call::Result run_slot_clear(SlotClear& c, const char* caller) noexcept {
    auto body = [&c]() noexcept -> bool {
        cheat_features::Manager current;
        const char* why = nullptr;
        if (!cheat_features::revalidate_manager(current, why)) { c.refusal = why; return true; }
        c.object = current.object;
        c.flags = current.flags;
        if (!mem_read(current.object + kManagerSlotOffset, c.slot_before)) { c.refusal = "the slot could not be read"; return true; }
        if (c.slot_before != c.id) { c.refusal = "the slot does not hold our ID"; return true; }
        const std::uint32_t zero = 0;
        c.wrote = mem_write(current.object + kManagerSlotOffset, zero);
        mem_read(current.object + kManagerSlotOffset, c.slot_after);
        return true;
    };
    return script_call::invoke_scope(caller, body);
}

// f_0975a2(manager, true) when the cheat system is not active yet (as run_game_cheat does).
script_call::Result run_slot_activation(std::uintptr_t context, std::uint32_t& flags_after, bool& flags_read) noexcept {
    std::uintptr_t object = 0;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        cheat_features::Manager current;
        const char* why = nullptr;
        if (!cheat_features::revalidate_manager(current, why)) { spec.refusal = why; return false; }
        object = current.object;
        spec.code_offset = kActivateCheatSystem;
        spec.program = current.program;
        spec.argc = 2;
        spec.args[0] = current.object;
        spec.args[1] = 1;
        return true;
    };
    auto after = [&](bool) noexcept { if (object) flags_read = mem_read(object + kManagerFlagsOffset, flags_after); };
    return script_call::invoke(context, "Slot cheats (activate)", fill, after);
}

std::string round_text(const SlotRound& r, script_call::Result result) {
    return "manager=" + hex(r.object) + " slot " + slot_hex(r.slot_before) + " -> " +
        (r.slot_after_read ? slot_hex(r.slot_after) : std::string("?")) + ", flags " + slot_hex(r.flags_before) + " -> " +
        (r.flags_after_read ? slot_hex(r.flags_after) : std::string("?")) + ", call " +
        (r.finished ? "finished" : "not finished") + ", result=" + script_call::describe(result);
}

Text slot_refusal_status(SlotRefusal refusal) noexcept {
    switch (refusal) {
    case SlotRefusal::NoManager: return Text::GameCheatNoManager;
    case SlotRefusal::NoSaveGuard:
    case SlotRefusal::GuardMismatch: return Text::SlotCheatNoSaveGuard;
    case SlotRefusal::Suspended: return Text::SlotCheatSuspendedTryLater;
    case SlotRefusal::SlotInUse: return Text::SlotCheatGameActive;
    case SlotRefusal::Inactive:
    case SlotRefusal::None: break;
    }
    return Text::GameCheatFailed;
}

SlotStatus slot_refusal_view(SlotRefusal refusal) noexcept {
    switch (refusal) {
    case SlotRefusal::NoSaveGuard:
    case SlotRefusal::GuardMismatch: return SlotStatus::NoSaveGuard;
    case SlotRefusal::SlotInUse: return SlotStatus::GameCheatActive;
    case SlotRefusal::Suspended: return SlotStatus::SuspendedRefused;
    default: break;
    }
    return SlotStatus::Idle;
}

// Refuses switching `cheat` on: the menu unticks it, the footer and the log say why.
void refuse_on(SlotCheat cheat, const std::string& why, Text status, SlotStatus view) {
    note(std::string("slot cheats: refused to switch on ") + slot_cheat_name(cheat) + ": " + why + ".");
    clear_desired_if(cheat);
    g_slot_status.store(view, std::memory_order_release);
    game_features::report_status(status);
}

// Switches `cheat` on: activation round if needed, then handler(manager, 1) and slot = ID after it.
// `resume` marks the switch back on after the game's suspension.
bool slot_switch_on(SlotCheat cheat, bool resume) {
    const char* label = resume ? "resume" : "on";
    if (!script_call::usable()) {
        refuse_on(cheat, script_call::suspect() ? "script_call is latched off after an earlier failure"
                                                : "script_call was not found at startup",
                  Text::GameCheatUnavailable, SlotStatus::Idle);
        return false;
    }
    const auto context = slot_context(true);
    if (!context) {
        refuse_on(cheat, "no running script context runs both c3607fd5 and 17ca1d94", Text::GameCheatFailed, SlotStatus::Idle);
        return false;
    }
    cheat_features::Manager manager;
    const char* why = nullptr;
    if (!cheat_features::locate_manager(manager, why, true)) {
        refuse_on(cheat, std::string("manager: ") + (why ? why : "unknown"), Text::GameCheatNoManager, SlotStatus::Idle);
        return false;
    }
    const auto before = read_slot_snapshot(context);
    log_statics(context, before.statics);
    const auto pre = may_switch_on({before.manager_valid, before.manager.flags, before.slot, before.statics.ok,
                                    before.static_suspended, before.saved_id, true});
    if (pre != SlotRefusal::None) {
        refuse_on(cheat, std::string(describe(pre)) + " (" + slot_state_text(before) + ")" +
                  (pre == SlotRefusal::SlotInUse ? std::string(", the slot holds ") +
                   slot_cheat_name(slot_cheat_from_id(before.slot)) : std::string()),
                  slot_refusal_status(pre), slot_refusal_view(pre));
        return false;
    }
    if (!cheat_system_active(before.manager.flags)) {
        std::uint32_t flags_after = 0;
        bool flags_read = false;
        const auto result = run_slot_activation(context, flags_after, flags_read);
        if (result != script_call::Result::Ok || !flags_read || !cheat_system_active(flags_after)) {
            refuse_on(cheat, std::string("the cheat system could not be activated (f_0975a2: ") +
                      script_call::describe(result) + ", flags after " + (flags_read ? slot_hex(flags_after) : "?") + ")",
                      Text::GameCheatFailed, SlotStatus::Idle);
            return false;
        }
        note("slot cheats: cheat system activated, flags " + slot_hex(before.manager.flags) + " -> " + slot_hex(flags_after) + ".");
    }
    SlotRound r;
    r.kind = SlotRoundKind::On;
    r.cheat = cheat;
    r.id = slot_cheat_id(cheat);
    r.context = context;
    const auto result = run_slot_round(r, "Slot cheats (on)");
    const bool owned = r.wrote && r.slot_after_read && r.slot_after == r.id;
    const auto* info = slot_cheat_info(cheat);
    note(std::string("slot cheats: ") + label + " " + slot_cheat_name(cheat) + " (f_" + hex(info ? info->on_handler : 0) +
         "): " + round_text(r, result) + (owned ? "; the slot holds our ID." : "; NOT on."));
    if (!owned) {
        // A failed on call leaves the slot at 0 and never calls the off function (spec 7.2).
        if (r.finished && !r.wrote)
            note(std::string("slot cheats: ") + slot_cheat_name(cheat) + ": the handler ran but the slot was not written; "
                 "its objects stay without effect until the game switches the cheat off.");
        clear_desired_if(cheat);
        g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
        game_features::report_status(Text::GameCheatFailed);
        return false;
    }
    set_slot_owned(cheat);
    g_slot.owned_object = r.object;
    g_slot.on_since = GetTickCount64();
    g_slot.suspended = false;
    g_slot.af_cleanup_done = false;
    g_slot.guard_id = r.id;
    g_slot.prev_flags_known = r.flags_after_read;
    g_slot.prev_flags = r.flags_after;
    g_slot.prev_keep_saving = keep_saving_on();
    g_slot.lost_since = 0;
    g_slot.moved_logged = false;
    g_slot.balls_wait_since = 0;
    g_slot.armed_empty_since = 0;
    g_slot.calls_off_logged = false;
    g_slot.penalty_warned = false;
    g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
    game_features::report_status(Text::SlotCheatOn);
    return true;
}

// The cheat is no longer ours (switched off, taken, forgotten).
void slot_forget(const char* why) {
    note(std::string("slot cheats: ") + slot_cheat_name(g_slot.owned) + " forgotten: " + why + ".");
    set_slot_owned(SlotCheat::None);
    g_slot.owned_object = 0;
    g_slot.suspended = false;
    g_slot.balls_wait_since = 0;
    g_slot.armed_empty_since = 0;
    g_slot_balls_waiting.store(false, std::memory_order_release);
}

// AF's cleanup through the shared worker f_07306d(manager, 0, AF), leaving the slot alone.
void slot_af_cleanup(bool need_zero_slot, const char* why) {
    g_slot.af_cleanup_done = true;  // once: never retried, whatever the result
    const auto context = slot_context(true);  // fresh: a round never runs in a cached context
    if (!context || !script_call::usable()) {
        note(std::string("slot cheats: Attack Force cleanup (") + why + ") not run: " +
             (context ? "script_call is unavailable or latched off" : "no script context") +
             "; the game's residue (config flag 1033, ped states, one object) stays.");
        return;
    }
    SlotRound r;
    r.kind = SlotRoundKind::AfCleanup;
    r.cheat = SlotCheat::AttackForce;
    r.id = kAttackForceId;
    r.context = context;
    r.need_zero_slot = need_zero_slot;
    const auto result = run_slot_round(r, "Slot cheats (Attack Force cleanup)");
    note(std::string("slot cheats: Attack Force cleanup f_07306d(manager, 0, AF) (") + why + "): " + round_text(r, result) + ".");
}

// Switches the owned cheat off: one locked round, slot = 0 after it. Returns true when the slot no
// longer holds our ID.
bool slot_switch_off(const char* why) {
    const auto cheat = g_slot.owned;
    const auto id = slot_cheat_id(cheat);
    const auto context = script_call::usable() ? slot_context(true) : g_slot.context;  // fresh for a round
    if (!script_call::usable() || !context) {
        // No locked round is possible, so the slot is not written (rule: slot writes only inside the
        // lock). The cheat stays on; the game's own button combination still switches it off.
        if (!g_slot.calls_off_logged) {
            g_slot.calls_off_logged = true;
            note(std::string("slot cheats: cannot switch off ") + slot_cheat_name(cheat) + " (" + why + "): " +
                 (context ? "script_call is unavailable or latched off" : "no script context") +
                 "; the slot keeps our ID and static 0x224 stays guarded while the trainer runs.");
            game_features::report_status(Text::SlotCheatCallsOff);
        }
        g_slot_status.store(SlotStatus::CallsOff, std::memory_order_release);
        return false;
    }
    SlotRound r;
    r.kind = SlotRoundKind::Off;
    r.cheat = cheat;
    r.id = id;
    r.context = context;
    const auto now = GetTickCount64();
    r.balls = balls_input({}, now, false);
    const auto result = run_slot_round(r, "Slot cheats (off)");
    const bool cleared = r.slot_after_read && r.slot_after != id;
    const auto* info = slot_cheat_info(cheat);
    std::string line = std::string("slot cheats: off ") + slot_cheat_name(cheat) + " (" + why + ", f_" +
        hex(info ? info->off_function : 0) + (cheat == SlotCheat::AttackForce ? "(manager, 0, AF)" : "(manager, 0)") +
        "): " + round_text(r, result);
    if (cleared && !r.finished && r.object) line += "; the off call did not finish, so the cheat's cleanup was NOT done";
    note(line + (cleared ? "." : "; the slot still holds our ID."));
    if (cleared) {
        if (cheat == SlotCheat::AttackForce) g_slot.af_cleanup_done = r.finished;
        slot_forget(r.finished ? "switched off" : "slot cleared after a failed off call");
        g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
        game_features::report_status(r.finished ? Text::SlotCheatOff : Text::GameCheatFailed);
        return true;
    }
    if (!script_call::usable()) g_slot_status.store(SlotStatus::CallsOff, std::memory_order_release);
    return false;
}

// Exploding Balls: Slot = 0 without the handler (15 s timeout, or shutdown at an unsafe moment).
bool slot_clear_without_handler(const char* why) {
    const auto id = slot_cheat_id(g_slot.owned);
    if (!script_call::usable()) {
        note(std::string("slot cheats: ") + slot_cheat_name(g_slot.owned) + " (" + why +
             "): slot not cleared, script_call is unavailable or latched off.");
        g_slot_status.store(SlotStatus::CallsOff, std::memory_order_release);
        return false;
    }
    SlotClear c;
    c.id = id;
    const auto result = run_slot_clear(c, "Slot cheats (clear)");
    const bool cleared = result == script_call::Result::Ok && c.wrote && c.slot_after != id;
    note(std::string("slot cheats: ") + slot_cheat_name(g_slot.owned) + " slot cleared WITHOUT its handler (" + why +
         "): manager=" + hex(c.object) + " slot " + slot_hex(c.slot_before) + " -> " +
         (c.wrote ? slot_hex(c.slot_after) : std::string("unchanged")) + ", flags " + slot_hex(c.flags) + ", result=" +
         script_call::describe(result) + (c.refusal ? std::string(", ") + c.refusal : std::string()) +
         (cleared ? "; both ball sets are left as they are (the balls stay in the world)." : "."));
    if (cleared || (c.refusal && c.object && c.slot_before != id)) {
        slot_forget(cleared ? why : "the slot no longer held our ID");
        return true;
    }
    return false;
}

// Exploding Balls off: waits for a safe moment (spec 7.4). Returns true once the slot is free.
bool slot_balls_off(const SlotSnapshot& s, ULONGLONG now, const char* why) {
    const auto sets = read_ball_sets(s.statics);
    if (!g_slot.balls_wait_since) g_slot.balls_wait_since = now;
    track_armed(sets, now);
    const auto decision = sets.read ? balls_off_decision(balls_input(sets, now, true))
        : (now - g_slot.balls_wait_since >= kBallsTimeoutMs ? BallsOff::Timeout : BallsOff::WaitNoSet);
    if (decision != g_slot.balls_last || decision == BallsOff::Now || decision == BallsOff::Timeout) {
        if (decision != BallsOff::Now)
            note(std::string("slot cheats: Exploding Balls off (") + why + "): " + balls_off_name(decision) +
                 (sets.read ? ", spawned " + std::string(sets.spawned_present ? std::to_string(sets.spawned_count) : "null") +
                  ", armed " + (sets.armed_present ? std::to_string(sets.armed_count) : std::string("null"))
                            : std::string(", the sets could not be read")) +
                 ", waited " + std::to_string(now - g_slot.balls_wait_since) + " ms; " + slot_state_text(s) + ".");
        g_slot.balls_last = decision;
    }
    if (decision == BallsOff::Now || decision == BallsOff::Timeout) {
        g_slot_balls_waiting.store(false, std::memory_order_release);
        const bool done = decision == BallsOff::Now ? slot_switch_off(why)
                                                    : slot_clear_without_handler("waited 15 s for the balls");
        if (done) {
            g_slot.balls_last = BallsOff::Now;
            g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
        } else {
            g_slot.next_off_attempt = now + kSlotRetryMs;  // a refused or failed round is not retried every tick
        }
        return done;
    }
    g_slot_balls_waiting.store(true, std::memory_order_release);
    g_slot_status.store(SlotStatus::WaitingForBalls, std::memory_order_release);
    return false;
}

void tick_slot() {
    const auto desired = g_slot_desired.load(std::memory_order_acquire);
    const auto now = GetTickCount64();
    if (g_slot.owned == SlotCheat::None && now >= g_slot.next_idle_poll) {
        // None of ours is on: keep a refusal status honest with cheap guarded reads once a second.
        const auto status = g_slot_status.load(std::memory_order_acquire);
        if (idle_status_polled(status)) {
            g_slot.next_idle_poll = now + 1000;
            const auto context = slot_context(false);
            const auto s = read_slot_snapshot(context);
            const IdleStatusInput in{s.manager_valid, s.manager.flags, s.slot, s.statics.ok, s.static_suspended, s.saved_id};
            if (idle_status_stale(status, in)) {
                // Compare and exchange: a refusal stored meanwhile on this thread is never wiped.
                auto expected = status;
                if (g_slot_status.compare_exchange_strong(expected, SlotStatus::Idle, std::memory_order_acq_rel))
                    note(std::string("slot cheats: status cleared (") + slot_state_text(s) + ").");
            }
        }
    }
    if (g_slot.owned == SlotCheat::None && desired == SlotCheat::None && !g_slot.guard_id) return;  // idle

    // 1. State check, before anything else: plain guarded reads of the cached manager and statics.
    // The context is looked up again at most every 5 s (a walk of the script table, no allocation).
    const auto context = slot_context(false);
    const auto s = read_slot_snapshot(context);
    if (!s.statics.ok && (g_slot.owned != SlotCheat::None || g_slot.guard_id)) log_statics(context, s.statics);
    zero_saved_id_if_needed(s, g_slot.owned != SlotCheat::None ? "while ours is on" : "after ours went off");

    if (g_slot.owned != SlotCheat::None) {
        const auto owned = g_slot.owned;
        const bool keep_saving = keep_saving_on();
        TickInput in;
        in.owned = owned;
        in.suspended = g_slot.suspended;
        in.af_cleanup_done = g_slot.af_cleanup_done;
        in.manager_valid = s.manager_valid;
        in.manager_moved = s.manager_valid && g_slot.owned_object && s.manager.object != g_slot.owned_object;
        in.flags = s.manager.flags;
        in.slot = s.slot;
        in.prev_flags_known = g_slot.prev_flags_known;
        in.prev_flags = g_slot.prev_flags;
        in.keep_saving = keep_saving || g_slot.prev_keep_saving;
        in.player_ready = g_slot.suspended && current_ped().IsValid();
        const auto decision = decide_tick(in);
        if (s.manager_valid) {
            g_slot.prev_flags_known = true;
            g_slot.prev_flags = s.manager.flags;
            g_slot.lost_since = 0;
        }
        g_slot.prev_keep_saving = keep_saving;
        if (in.manager_moved && !g_slot.moved_logged) {
            g_slot.moved_logged = true;
            note(std::string("slot cheats: the cheat manager is now at ") + hex(s.manager.object) + " (was " +
                 hex(g_slot.owned_object) + "): moved by the GC or replaced (new session, save or player); " +
                 slot_state_text(s) + ".");
        }
        switch (decision.state) {
        case TickState::Idle:
            break;
        case TickState::ManagerLost: {
            if (!g_slot.lost_since) {
                g_slot.lost_since = now;
                note(std::string("slot cheats: the cheat manager could not be validated while ") + slot_cheat_name(owned) +
                     " is on; looking for it again (static 0x224 stays guarded).");
            }
            cheat_features::Manager manager;
            const char* why = nullptr;
            if (cheat_features::locate_manager(manager, why, false)) return;  // decided again next tick
            if (now - g_slot.lost_since >= kSlotManagerLostGiveUpMs) {
                clear_desired_if(owned);
                slot_forget("the cheat manager was not found for 30 s (session ended or Story Mode left)");
            }
            return;
        }
        case TickState::Inactive:
            note(std::string("slot cheats: the cheat system is no longer active (") + slot_state_text(s) + ").");
            clear_desired_if(owned);
            slot_forget("the cheat system was switched off");
            return;
        case TickState::Suspended:
            if (!g_slot.suspended) {
                g_slot.suspended = true;
                note(std::string("slot cheats: suspended by the game while ") + slot_cheat_name(owned) + " is on (" +
                     slot_state_text(s) + "); it will be switched on again when the game resumes cheats.");
            }
            g_slot_status.store(SlotStatus::Paused, std::memory_order_release);
            if (decision.af_cleanup) slot_af_cleanup(true, "after the game's suspend");
            if (desired != owned) {
                // Switched off by the user while suspended: the game's suspend already switched it off.
                clear_desired_if(owned);
                slot_forget("switched off by the user while the game had it suspended");
                g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
            }
            return;
        case TickState::WaitPlayer:
            if (desired != owned) {
                slot_forget("switched off by the user while the game had it suspended");
                g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
            }
            return;
        case TickState::Resume:
            if (desired != owned) {
                slot_forget("switched off by the user while the game had it suspended");
                g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
                return;
            }
            if (pair_blocks(owned)) {
                // The Vehicle Force checks may still compare with AF: Attack Force alone waits for them.
                if (now >= g_slot.next_pair_wait_log) {
                    g_slot.next_pair_wait_log = now + 30000;
                    note(std::string("slot cheats: ") + slot_cheat_name(owned) +
                         " waits to be switched on again until the Vehicle Force checks are put back.");
                }
                return;
            }
            note(std::string("slot cheats: the game resumed cheats (") + slot_state_text(s) + "); switching " +
                 slot_cheat_name(owned) + " on again.");
            // The game's suspend switched it off; it is not ours until the on round writes the slot again.
            set_slot_owned(SlotCheat::None);
            g_slot.suspended = false;
            if (!slot_switch_on(owned, true))
                note(std::string("slot cheats: ") + slot_cheat_name(owned) + " could not be switched on again after the suspension.");
            return;
        case TickState::ResumedByGame:
            g_slot.suspended = false;
            note(std::string("slot cheats: the game resumed cheats and put ") + slot_cheat_name(owned) +
                 " back itself (" + slot_state_text(s) + ").");
            g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
            [[fallthrough]];
        case TickState::Owned:
            if (decision.warn_penalty && !g_slot.penalty_warned) {
                g_slot.penalty_warned = true;
                note(std::string("slot cheats: WARNING: flag 0x08 (save penalty) became set while ") + slot_cheat_name(owned) +
                     " is on and Keep saving is off; probably a suspend and resume fell between two ticks (" +
                     slot_state_text(s) + "). The cheat stays on.");
                game_features::report_status(Text::SlotCheatPenalty);
                g_slot_status.store(SlotStatus::PenaltyApplied, std::memory_order_release);
            }
            if (in.manager_moved) g_slot.owned_object = s.manager.object;  // still ours: moved by the GC
            // Exploding Balls: track the armed set on every tick, so an off (or the trainer close)
            // with no ball thrown does not have to wait the 1 s first.
            if (owned == SlotCheat::ExplodingBalls) track_armed(read_ball_sets(s.statics), now);
            break;
        case TickState::Taken: {
            const auto taker = slot_cheat_from_id(s.slot);
            note(std::string("slot cheats: takeover: ") + slot_cheat_name(owned) + " is no longer in the slot (" +
                 slot_state_text(s) + (s.slot ? std::string(", now ") + slot_cheat_name(taker) : std::string(", empty")) +
                 "); the trainer will not touch the slot.");
            if (decision.af_cleanup) slot_af_cleanup(false, "after the slot was taken");
            else if (owned == SlotCheat::AttackForce && !g_slot.af_cleanup_done)
                note(std::string("slot cheats: Attack Force cleanup skipped: ") +
                     (s.slot == kVehicleForceId ? "Vehicle Force now uses the same fields"
                      : in.manager_moved ? "the manager was replaced or moved" : "the slot holds Attack Force again") + ".");
            clear_desired_if(owned);
            slot_forget("taken by the game or the user");
            if (s.slot) {
                g_slot.guard_id = 0;  // the slot is someone else's now; 0x224 will hold their ID
                g_slot_status.store(SlotStatus::GameCheatActive, std::memory_order_release);
            } else {
                g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
            }
            game_features::report_status(s.slot ? Text::SlotCheatGameActive : Text::SlotCheatOff);
            return;
        }
        }
        if (g_slot.owned != SlotCheat::None && !script_call::usable()) {
            g_slot_status.store(SlotStatus::CallsOff, std::memory_order_release);
        } else if (g_slot.owned != SlotCheat::None && g_slot_status.load(std::memory_order_acquire) == SlotStatus::CallsOff) {
            g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
        }
    }

    // 2. The guard of static 0x224 ends once nothing of ours can be pending in a suspension.
    if (g_slot.owned == SlotCheat::None && g_slot.guard_id && s.manager_valid && s.statics.ok &&
        (s.manager.flags & kManagerSuspendedBit) == 0 && s.static_suspended == 0 && s.saved_id != g_slot.guard_id) {
        note(std::string("slot cheats: suspend guard for ") + slot_cheat_name(slot_cheat_from_id(g_slot.guard_id)) +
             " ended (" + slot_state_text(s) + ").");
        g_slot.guard_id = 0;
    }

    // 3. Desired versus owned: off first, on at a later tick.
    if (g_slot.owned != SlotCheat::None && desired != g_slot.owned) {
        if (now < g_slot.next_off_attempt) return;
        const char* why = desired == SlotCheat::None ? "switched off by the user" : "switching to another cheat";
        if (desired != SlotCheat::None && !g_slot.balls_wait_since)
            note(std::string("slot cheats: switch ") + slot_cheat_name(g_slot.owned) + " -> " + slot_cheat_name(desired) +
                 " requested; " + slot_state_text(s) + ".");
        const bool done = g_slot.owned == SlotCheat::ExplodingBalls ? slot_balls_off(s, now, why) : slot_switch_off(why);
        if (!done && g_slot.owned != SlotCheat::ExplodingBalls) g_slot.next_off_attempt = now + kSlotRetryMs;
        return;
    }
    if (g_slot.owned != SlotCheat::None && g_slot.balls_wait_since) {
        // The user ticked Exploding Balls again while it was waiting: it simply stays on.
        note("slot cheats: Exploding Balls off cancelled, it stays on.");
        g_slot.balls_wait_since = 0;  // armed_empty_since keeps being tracked every tick
        g_slot.balls_last = BallsOff::Now;
        g_slot_balls_waiting.store(false, std::memory_order_release);
        g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
        return;
    }
    if (g_slot.owned == SlotCheat::None && desired != SlotCheat::None) {
        if (!current_ped().IsValid()) return;  // switched on once the player exists
        if (pair_blocks(desired)) {
            // The Vehicle Force checks may still compare with AF (tick_pair puts them back first).
            if (now >= g_slot.next_pair_wait_log) {
                g_slot.next_pair_wait_log = now + 30000;
                note(std::string("slot cheats: ") + slot_cheat_name(desired) +
                     " waits until the Vehicle Force checks are put back.");
            }
            return;
        }
        slot_switch_on(desired, false);
    }
}

void shutdown_slot() {
    g_slot_desired.store(SlotCheat::None, std::memory_order_release);
    if (g_slot.owned == SlotCheat::None && !g_slot.guard_id) return;
    const auto context = slot_context(true);
    const auto s = read_slot_snapshot(context);
    log_statics(context, s.statics);
    zero_saved_id_if_needed(s, "trainer closing");
    if (g_slot.owned != SlotCheat::None) {
        const auto owned = g_slot.owned;
        note(std::string("slot cheats: trainer closing with ") + slot_cheat_name(owned) + " on (" + slot_state_text(s) +
             (g_slot.suspended ? ", suspended by the game" : "") + ").");
        const bool suspended_now = s.manager_valid && (s.manager.flags & kManagerSuspendedBit) != 0;
        if (g_slot.suspended || suspended_now) {
            // The game's suspend already switched it off; only AF's cleanup is missing.
            if (owned == SlotCheat::AttackForce && !g_slot.af_cleanup_done) slot_af_cleanup(true, "trainer closing while suspended");
            slot_forget("trainer closing while the game had it suspended");
        } else if (!s.manager_valid || s.slot != slot_cheat_id(owned)) {
            slot_forget("trainer closing; the slot no longer holds our ID or the manager is not valid");
        } else if (owned == SlotCheat::ExplodingBalls) {
            const auto now = GetTickCount64();
            const auto sets = read_ball_sets(s.statics);
            track_armed(sets, now);  // an armed ball now resets it, so it takes the path without the handler
            const auto in = balls_input(sets, now, false);
            note(std::string("slot cheats: Exploding Balls at close: ") + balls_off_name(balls_off_decision(in)) +
                 (sets.read ? ", spawned " + std::string(sets.spawned_present ? std::to_string(sets.spawned_count) : "null") +
                  ", armed " + (sets.armed_present ? std::to_string(sets.armed_count) : std::string("null")) +
                  ", armed set empty for " + std::to_string(in.ms_armed_empty) + " ms"
                            : std::string(", the sets could not be read")) + ".");
            if (sets.read && balls_off_decision(in) == BallsOff::Now) slot_switch_off("trainer closing");
            else slot_clear_without_handler("trainer closing while the balls are not safe to remove");
        } else {
            slot_switch_off("trainer closing");
        }
        if (g_slot.owned != SlotCheat::None)
            note(std::string("slot cheats: WARNING: ") + slot_cheat_name(g_slot.owned) +
                 " still holds the slot as the trainer closes; a later mission start and end may apply the save penalty. "
                 "Switch it off with its button combination in the game.");
    }
    const auto after = read_slot_snapshot(context);
    zero_saved_id_if_needed(after, "trainer closing");
    set_slot_owned(SlotCheat::None);
    g_slot = {};
    g_slot_status.store(SlotStatus::Idle, std::memory_order_release);
    g_slot_balls_waiting.store(false, std::memory_order_release);
}

// ---- Exploding Bottles beside the other three (the +76 patch) -------------------------------------
// The check in f_0675fb is changed to read manager VM +76 instead of the slot, and the trainer writes
// the Bottles ID to +76. Every write (the code byte and +76) happens inside one locked round
// (script_call::invoke_scope: domain, VM lock), after the same checks are repeated there. Script
// thread only, except the atomics.
enum class BottlesMode : std::uint8_t { Stack, Fallback };
std::atomic<BottlesMode> g_bottles_mode{BottlesMode::Stack};
std::atomic<bool> g_bottles_desired{};  // menu: Bottles wanted beside the others (Stack mode only)
std::atomic<bool> g_bottles_stuck{};    // menu: on and cannot be switched off (bottles_shown_stuck)
// False after a failed protection restore.
bool code_writes_allowed() noexcept { return !carried::get(Carried::CheatCodeWritesOff); }

constexpr ULONGLONG kBottlesRetryMs = 2000;

struct BottlesState {
    bool owned{};            // wanted and in place: the byte reads +76 and +76 is managed by us
    bool touched{};          // we may have left the byte patched or our ID in +76: clean up when off
    bool suspended{};        // the last look found the game's suspension (for the log)
    ULONGLONG next_attempt{};
    ULONGLONG lost_since{};
    bool failure_logged{};
    ULONGLONG next_failure_log{};
    ULONGLONG unreadable_since{};  // track_code_unreadable
} g_bottles;


// One look at the manager, the statics and the code around the check. Guarded reads only.
struct BottlesLook {
    StackInput in{};
    std::uintptr_t object{};
    std::uintptr_t program{};
    std::uintptr_t code_base{};
    std::uintptr_t window_address{};
    std::uintptr_t byte_address{};
};

BottlesLook look_bottles(std::uintptr_t context, bool wanted, bool first_on) noexcept {
    BottlesLook l;
    l.in.wanted = wanted;
    l.in.first_on = first_on;
    l.in.code_writes_allowed = code_writes_allowed();
    cheat_features::Manager manager;
    const char* why = nullptr;
    l.in.manager_valid = cheat_features::revalidate_manager(manager, why) &&
        mem_read(manager.object + kManagerBottlesFieldOffset, l.in.field);
    if (l.in.manager_valid) {
        l.object = manager.object;
        l.program = manager.program;
        l.in.flags = manager.flags;
    }
    const auto statics = resolve_cheat_statics(ProcessReader{}, context, l.in.manager_valid ? manager.program : 0);
    l.in.statics_ok = statics.ok && mem_read(statics.address(kStaticSuspended), l.in.static_suspended);
    // Without a manager (it was lost, or the trainer is closing) the program comes from the statics.
    if (!l.program && statics.ok) l.program = statics.program;
    std::uint64_t base = 0;
    l.in.code_read = l.program >= 0x10000 &&
        mem_read(l.program + script_context::kProgramHashOffset, l.in.program_hash) &&
        mem_read(l.program + kProgramCodeOffset, base) && base >= 0x10000 &&
        mem_read(l.program + kProgramCodeSizeOffset, l.in.code_size);
    if (l.in.code_read) {
        l.code_base = static_cast<std::uintptr_t>(base);
        l.window_address = l.code_base + kBottlesWindowOffset;
        l.byte_address = l.code_base + kBottlesPatchOffset;
        // Only read inside the program's own code.
        l.in.code_read = l.in.code_size >= kBottlesWindowOffset + kBottlesWindow.size() &&
            mem_read(l.window_address, l.in.window);
    }
    return l;
}

// A guarded copy (game_memory), cheap enough for every tick.
bool mem_read_bytes(std::uintptr_t address, std::uint8_t* out, std::size_t size) noexcept {
    return address >= 0x10000 && game_memory::read(address, out, size);
}

CodeByteWrite write_code_byte(std::uintptr_t address, std::uint8_t expected, std::uint8_t value) noexcept {
    return write_code(address, &expected, &value, 1);
}

// One locked round: looks again inside the lock, plans, and writes.
struct BottlesRound {
    bool wanted{};
    bool first_on{};
    std::uintptr_t context{};
    // Results.
    BottlesLook look{};
    StackPlan plan{};
    bool ran{};
    CodeByteWrite code{};
    bool code_attempted{};
    bool field_written{};
    bool field_rolled_back{};
    bool field_after_read{};
    std::uint32_t field_after{};
    bool byte_after_read{};
    std::uint8_t byte_after{};
};

script_call::Result run_bottles_round(BottlesRound& r, const char* caller) noexcept {
    auto body = [&r]() noexcept -> bool {
        r.ran = true;
        r.look = look_bottles(r.context, r.wanted, r.first_on);
        r.plan = plan_stack_round(r.look.in);
        const auto& l = r.look;
        const auto field_address = l.object + kManagerBottlesFieldOffset;
        auto write_field = [&](std::uint32_t value) noexcept {
            return l.object && mem_write(field_address, value);
        };
        auto write_byte = [&]() noexcept {
            r.code_attempted = true;
            const bool apply = r.plan.patch == PatchStep::Apply;
            r.code = write_code_byte(l.byte_address, apply ? kBottlesByteOriginal : kBottlesBytePatched,
                                     apply ? kBottlesBytePatched : kBottlesByteOriginal);
            return r.code.wrote;
        };
        if (r.plan.refusal == StackRefusal::None || !r.wanted) {
            if (r.wanted) {
                // On: +76 first (harmless while the check still reads the slot), then the byte. If the
                // byte cannot be written, +76 goes back to 0.
                if (r.plan.write_field) r.field_written = write_field(r.plan.field_value);
                if (r.plan.patch == PatchStep::Apply && !write_byte() && r.field_written &&
                    r.plan.field_value != 0)
                    r.field_rolled_back = write_field(0u);
            } else {
                // Off: the byte first, then +76.
                if (r.plan.patch == PatchStep::Restore) write_byte();
                if (r.plan.write_field) r.field_written = write_field(0u);
            }
        }
        if (l.object) r.field_after_read = mem_read(field_address, r.field_after);
        if (l.byte_address) r.byte_after_read = mem_read(l.byte_address, r.byte_after);
        return true;
    };
    return script_call::invoke_scope(caller, body);
}

std::string byte_hex(std::uint8_t value) {
    char text[8];
    std::snprintf(text, sizeof(text), "%02X", value);
    return text;
}

std::string bottles_round_text(const BottlesRound& r, script_call::Result result) {
    const auto& l = r.look;
    const auto i = kBottlesWindowPatchIndex;
    std::string text = "manager=" + hex(l.object) + " flags " + hex(l.in.flags) + " program=" + hex(l.program) +
        " code=" + hex(l.code_base) + " check at " + hex(l.code_base ? l.code_base + kBottlesCheckOffset : 0) + " bytes " +
        (l.in.code_read ? byte_hex(l.in.window[i - 2]) + " " + byte_hex(l.in.window[i - 1]) + " " + byte_hex(l.in.window[i])
                        : std::string("unread")) +
        " -> " + (r.byte_after_read ? "?? ?? " + byte_hex(r.byte_after) : std::string("unread")) + ", +76 " +
        (l.in.manager_valid ? hex(l.in.field) : std::string("unread")) + " -> " +
        (r.field_after_read ? hex(r.field_after) : std::string("unread")) + (r.plan.suspended ? ", suspended by the game" : "");
    if (r.code_attempted) {
        text += std::string(", protection ") + protect_name(r.code.protect_before) + " (" + hex(r.code.protect_before) + ")";
        if (r.code.changed)
            text += std::string(" changed to ") + protect_name(r.code.protect_temporary) + " for the write, " +
                (r.code.restored ? "restored to " : "NOT restored, now ") + protect_name(r.code.protect_after);
        else
            text += " (written directly)";
        if (r.code.failure) text += std::string(", byte write failed: ") + r.code.failure;
    }
    if (r.field_rolled_back) text += ", +76 put back to 0 because the byte was not written";
    if (r.plan.refusal != StackRefusal::None) text += std::string(", refused: ") + describe(r.plan.refusal);
    text += std::string(", result=") + script_call::describe(result);
    return text;
}

BottlesEvidence round_evidence(const BottlesRound& r) noexcept {
    return {r.plan.code_ok, r.byte_after_read, r.byte_after, r.look.in.manager_valid && r.field_after_read, r.field_after};
}
BottlesEvidence look_evidence(const BottlesLook& l) noexcept {
    return {plan_stack_round(l.in).code_ok, l.in.code_read, l.in.window[kBottlesWindowPatchIndex], l.in.manager_valid,
            l.in.field};
}

// A protection we changed and could not restore: warn, and no code write for the rest of the session.
void check_protection_restore(const BottlesRound& r) {
    if (!r.code_attempted || !r.code.changed || r.code.restored) return;
    carried::set(Carried::CheatCodeWritesOff);
    note(std::string("slot cheats: WARNING: the page protection at ") + hex(r.look.byte_address) + " could not be restored to " +
         protect_name(r.code.protect_before) + " (now " + protect_name(r.code.protect_after) +
         "); no more code writes this session.");
    game_features::report_status(Text::GameCheatFailed);
}

// The round reached the state it planned. On: byte 79 and +76 equal to the target. Off: a read
// confirms the effect is off (bottles_off_done).
bool bottles_round_done(const BottlesRound& r) noexcept {
    if (!r.ran) return false;
    const bool protection_ok = !r.code_attempted || !r.code.changed || r.code.restored;
    if (r.wanted) {
        return protection_ok && r.plan.refusal == StackRefusal::None && r.byte_after_read &&
            r.byte_after == kBottlesBytePatched && r.field_after_read && r.field_after == r.plan.field_value;
    }
    return bottles_off_done(round_evidence(r), r.code_attempted && r.code.changed, r.code_attempted && r.code.restored);
}

// Unreadable code inside the lock is retried for 30 s before it counts as permanent (a script
// reload may be in progress). Returns true when the caller should simply retry later.
bool bottles_unreadable_retry(const BottlesRound& r, StackRefusal refusal) {
    const auto now = GetTickCount64();
    g_bottles.unreadable_since = track_code_unreadable(g_bottles.unreadable_since, !r.ran || r.look.in.code_read, now);
    if (refusal != StackRefusal::CodeUnreadable || code_unreadable_long(g_bottles.unreadable_since, now)) return false;
    if (now >= g_bottles.next_failure_log) {
        g_bottles.next_failure_log = now + 30000;
        note("slot cheats: Exploding Bottles: the code could not be read (a script reload?); retried, and given up after 30 s.");
    }
    return true;
}

bool other_slot_cheat_on() noexcept {
    return g_slot.owned != SlotCheat::None || g_slot_desired.load(std::memory_order_acquire) != SlotCheat::None;
}

// Bottles wanted while the patch is refused: today's single-slot behaviour. When none of the
// other three is wanted or on, Bottles goes straight into the slot path; otherwise it is unticked
// and the user is told, so ticking it again switches to it alone.
void bottles_to_slot(const char* why) {
    auto expected = SlotCheat::None;
    if (g_slot.owned == SlotCheat::None &&
        g_slot_desired.compare_exchange_strong(expected, SlotCheat::ExplodingBottles, std::memory_order_acq_rel)) {
        note(std::string("slot cheats: Exploding Bottles uses the single slot instead (") + why + ").");
        return;
    }
    note(std::string("slot cheats: Exploding Bottles unticked: it cannot run beside ") +
         slot_cheat_name(expected != SlotCheat::None ? expected : g_slot.owned) + " (" + why +
         "). Ticking it again switches to it alone.");
    game_features::report_status(Text::BottlesStackRefused);
}

void bottles_fallback(StackRefusal refusal) {
    g_bottles_mode.store(BottlesMode::Fallback, std::memory_order_release);
    note(std::string("slot cheats: Exploding Bottles beside the others is OFF for this session: ") + describe(refusal) +
         ". From now on it shares the slot with the other three, as before.");
}

// Refuses switching Bottles on (beside the others) for a reason that may pass.
void bottles_refuse(const std::string& why, Text status) {
    note("slot cheats: refused to switch on Exploding Bottles (beside the others): " + why + ".");
    g_bottles_desired.store(false, std::memory_order_release);
    game_features::report_status(status);
}

// Off (or close): one round that puts the byte back and clears +76. Returns true once a read
// confirms the effect is off. `allow_scan` false (the close) uses only the cached manager.
bool bottles_clean_up(const char* why, bool allow_scan) {
    const auto now = GetTickCount64();
    const bool log_failure = now >= g_bottles.next_failure_log;
    if (!script_call::usable()) {
        if (log_failure) {
            g_bottles.next_failure_log = now + 30000;
            note(std::string("slot cheats: Exploding Bottles (") + why +
                 "): cannot put the byte back or clear +76, script_call is unavailable or latched off.");
        }
        return false;
    }
    if (allow_scan) {
        // Refresh the cached manager outside the lock (it may have moved); the round revalidates it.
        cheat_features::Manager manager;
        const char* why_manager = nullptr;
        cheat_features::locate_manager(manager, why_manager, false);
    }
    BottlesRound r;
    r.wanted = false;
    r.context = slot_context(true);
    const auto result = run_bottles_round(r, "Slot cheats (Bottles off)");
    check_protection_restore(r);
    const bool done = result == script_call::Result::Ok && bottles_round_done(r);
    if (done || log_failure) {
        if (!done) g_bottles.next_failure_log = now + 30000;
        note(std::string("slot cheats: Exploding Bottles off (") + why + "): " + bottles_round_text(r, result) +
             (!r.look.in.manager_valid ? "; the cheat manager could not be validated, the byte was handled through the program" : "") +
             (done ? (r.byte_after_read && r.byte_after == kBottlesBytePatched
                          ? "; +76 no longer holds our ID, but the byte still reads 79 (the game's own Bottles combination "
                            "will not work until the story scripts are reloaded)."
                          : "; confirmed off.")
                   : "; NOT confirmed off, retried later."));
    }
    if (done) {
        const bool was_owned = g_bottles.owned;
        g_bottles = {};
        g_bottles_stuck.store(false, std::memory_order_release);
        if (was_owned) game_features::report_status(Text::SlotCheatOff);
    }
    return done;
}

// A permanent refusal found inside a locked round.
void bottles_permanent(StackRefusal refusal) {
    g_bottles_desired.store(false, std::memory_order_release);
    g_bottles.owned = false;
    bottles_fallback(refusal);
    bottles_clean_up("the patch was refused", true);
    switch (bottles_fallback_action(refusal, true, other_slot_cheat_on())) {
    case FallbackAction::ToSlot:
        bottles_to_slot(describe(refusal));  // moves Bottles to the slot (or unticks if one was ticked meanwhile)
        break;
    case FallbackAction::Untick:
        note(std::string("slot cheats: Exploding Bottles unticked: it cannot run beside ") +
             slot_cheat_name(g_slot.owned != SlotCheat::None ? g_slot.owned : g_slot_desired.load(std::memory_order_acquire)) +
             " (" + describe(refusal) + "). Ticking it again switches to it alone.");
        game_features::report_status(Text::BottlesStackRefused);
        break;
    default:
        break;
    }
}

// Switching on: the same checks as the slot cheats, the activation round if needed, then one round.
// Permanent refusals are only acted on when the locked round finds them too.
void bottles_switch_on() {
    if (!script_call::usable()) {
        bottles_refuse(script_call::suspect() ? "script_call is latched off after an earlier failure"
                                              : "script_call was not found at startup",
                       Text::GameCheatUnavailable);
        return;
    }
    const auto context = slot_context(true);
    if (!context) {
        bottles_refuse("no running script context runs both c3607fd5 and 17ca1d94", Text::GameCheatFailed);
        return;
    }
    cheat_features::Manager manager;
    const char* why = nullptr;
    if (!cheat_features::locate_manager(manager, why, true)) {
        bottles_refuse(std::string("manager: ") + (why ? why : "unknown"), Text::GameCheatNoManager);
        return;
    }
    auto pre = plan_stack_round(look_bottles(context, true, true).in);
    if (pre.refusal == StackRefusal::Inactive) {
        std::uint32_t slot = 0;
        if (!mem_read(manager.object + kManagerSlotOffset, slot) || slot != 0) {
            // f_0975a2(true) zeroes the slot: never with a cheat in it.
            bottles_refuse("the cheat system is not active and the slot is not empty (" + hex(slot) + ")", Text::GameCheatFailed);
            return;
        }
        std::uint32_t flags_after = 0;
        bool flags_read = false;
        const auto result = run_slot_activation(context, flags_after, flags_read);
        if (result != script_call::Result::Ok || !flags_read || !cheat_system_active(flags_after)) {
            bottles_refuse(std::string("the cheat system could not be activated (f_0975a2: ") + script_call::describe(result) +
                           ", flags after " + (flags_read ? hex(flags_after) : std::string("?")) + ")",
                           Text::GameCheatFailed);
            return;
        }
        note("slot cheats: cheat system activated for Exploding Bottles, flags " + hex(manager.flags) + " -> " +
             hex(flags_after) + ".");
        pre = plan_stack_round(look_bottles(context, true, true).in);
    }
    if (pre.refusal != StackRefusal::None && !stack_refusal_permanent(pre.refusal)) {
        bottles_refuse(describe(pre.refusal), pre.refusal == StackRefusal::Suspended ? Text::SlotCheatSuspendedTryLater
                                              : pre.refusal == StackRefusal::NoManager ? Text::GameCheatNoManager
                                                                                       : Text::GameCheatFailed);
        return;
    }
    if (pre.refusal != StackRefusal::None)
        note(std::string("slot cheats: Exploding Bottles: ") + describe(pre.refusal) + " (read outside the lock); checking again inside it.");
    BottlesRound r;
    r.wanted = true;
    r.first_on = true;
    r.context = context;
    g_bottles.touched = true;  // from here on the close puts things back
    const auto result = run_bottles_round(r, "Slot cheats (Bottles on)");
    check_protection_restore(r);
    const bool done = result == script_call::Result::Ok && bottles_round_done(r);
    note(std::string("slot cheats: on Exploding Bottles beside the others: ") + bottles_round_text(r, result) +
         (done ? "; the check reads +76, which holds the Bottles ID." : "; NOT on."));
    if (done) {
        g_bottles.owned = true;
        g_bottles.suspended = r.plan.suspended;
        g_bottles.lost_since = 0;
        g_bottles.failure_logged = false;
        game_features::report_status(Text::SlotCheatOn);
        return;
    }
    auto refusal = r.ran ? r.plan.refusal : StackRefusal::None;
    if (refusal == StackRefusal::None && r.code_attempted && !r.code.wrote) refusal = StackRefusal::SiteForeign;
    if (refusal == StackRefusal::None && !code_writes_allowed()) refusal = StackRefusal::CodeWritesOff;
    if (bottles_unreadable_retry(r, refusal)) return;  // still wanted: tick_bottles tries again
    if (bottles_fallback_action(refusal, true, other_slot_cheat_on()) != FallbackAction::None) {
        if (r.code_attempted && !r.code.wrote)
            note(std::string("slot cheats: the Bottles check could not be written (") + (r.code.failure ? r.code.failure : "?") + ").");
        bottles_permanent(refusal);
        return;
    }
    g_bottles_desired.store(false, std::memory_order_release);
    bottles_clean_up("the switch on did not complete", true);
    game_features::report_status(Text::GameCheatFailed);
}

// Keeps the menu honest while Bottles is off but its cleanup cannot run: a plain guarded look.
void update_stuck(std::uintptr_t context) noexcept {
    const auto look = look_bottles(context, false, false);
    const bool possible = bottles_cleanup_possible(script_call::usable(), code_writes_allowed(), look.in.manager_valid);
    const bool stuck = bottles_shown_stuck(look_evidence(look), possible);
    if (stuck != g_bottles_stuck.exchange(stuck, std::memory_order_acq_rel))
        note(stuck ? "slot cheats: Exploding Bottles is still on and cannot be switched off now (script_call unavailable); "
                     "it stays on until the game reloads its story scripts (load a save)."
                   : "slot cheats: Exploding Bottles is no longer known to be on.");
}

void tick_bottles() {
    const auto now = GetTickCount64();
    if (g_bottles_mode.load(std::memory_order_acquire) == BottlesMode::Fallback &&
        g_bottles_desired.exchange(false, std::memory_order_acq_rel))
        bottles_to_slot("the patch was refused earlier in this session");
    const bool wanted = g_bottles_desired.load(std::memory_order_acquire);
    if (!wanted && !g_bottles.touched) return;
    if (now < g_bottles.next_attempt) return;

    if (!wanted) {
        if (!bottles_clean_up("switched off by the user", true)) {
            g_bottles.next_attempt = now + kBottlesRetryMs;
            update_stuck(slot_context(false));
        }
        return;
    }
    g_bottles_stuck.store(false, std::memory_order_release);  // wanted: the box is ticked anyway
    if (!g_bottles.owned) {
        if (!current_ped().IsValid()) return;  // switched on once the player exists
        bottles_switch_on();
        if (!g_bottles.owned) g_bottles.next_attempt = now + kBottlesRetryMs;
        return;
    }

    // Ours: plain guarded reads first; a round only when something has to change or looks wrong.
    const auto context = slot_context(false);
    const auto look = look_bottles(context, true, false);
    if (!look.in.manager_valid) {
        if (!g_bottles.lost_since) {
            g_bottles.lost_since = now;
            note("slot cheats: the cheat manager could not be validated while Exploding Bottles is on; looking for it again.");
        }
        cheat_features::Manager manager;
        const char* why = nullptr;
        if (!cheat_features::locate_manager(manager, why, false)) {
            g_bottles.next_attempt = now + kBottlesRetryMs;
            if (now - g_bottles.lost_since >= kSlotManagerLostGiveUpMs) {
                note("slot cheats: Exploding Bottles switched off: the cheat manager was not found for 30 s.");
                g_bottles_desired.store(false, std::memory_order_release);
                g_bottles.owned = false;  // `touched` stays: the byte is put back when the program can be checked
            }
        }
        return;
    }
    g_bottles.lost_since = 0;
    if (!cheat_system_active(look.in.flags)) {
        note("slot cheats: the cheat system is no longer active (flags " + hex(look.in.flags) +
             "); Exploding Bottles is switched off.");
        g_bottles_desired.store(false, std::memory_order_release);
        g_bottles.owned = false;
        bottles_clean_up("the cheat system was switched off", true);
        return;
    }
    const auto plan = plan_stack_round(look.in);
    if (plan.suspended != g_bottles.suspended) {
        g_bottles.suspended = plan.suspended;
        note(std::string("slot cheats: ") + (plan.suspended ? "the game suspended cheats" : "the game resumed cheats") +
             " while Exploding Bottles is on (flags " + hex(look.in.flags) + ", static 0x220=" +
             (look.in.statics_ok ? std::to_string(look.in.static_suspended) : std::string("unresolved")) + ", +76 " +
             hex(look.in.field) + "); +76 is " + (plan.suspended ? "cleared until the suspension ends." : "set again."));
    }
    if (plan.refusal == StackRefusal::None && !plan.writes()) return;
    if (bottles_fallback_action(plan.refusal, false, other_slot_cheat_on()) == FallbackAction::RecheckLocked)
        note(std::string("slot cheats: Exploding Bottles: ") + describe(plan.refusal) +
             " (read outside the lock); checking again inside it.");
    if (!script_call::usable()) {
        if (!g_bottles.failure_logged) {
            g_bottles.failure_logged = true;
            note("slot cheats: Exploding Bottles needs a change (" + std::string(plan.patch == PatchStep::Apply ? "byte reads ED again" : "+76") +
                 ") but script_call is unavailable or latched off.");
        }
        g_bottles.next_attempt = now + kBottlesRetryMs;
        return;
    }
    // A change: the program was reloaded (byte ED again), the manager was replaced (+76 is 0), the
    // suspension started or ended, or the outside look found a refusal to check again.
    BottlesRound r;
    r.wanted = true;
    r.context = slot_context(true);
    const auto result = run_bottles_round(r, "Slot cheats (Bottles keep)");
    check_protection_restore(r);
    const bool done = result == script_call::Result::Ok && bottles_round_done(r);
    note(std::string("slot cheats: Exploding Bottles kept in place: ") + bottles_round_text(r, result) + (done ? "." : "; NOT done, retried."));
    if (done) return;
    g_bottles.next_attempt = now + kBottlesRetryMs;
    auto refusal = r.ran ? r.plan.refusal : StackRefusal::None;
    if (refusal == StackRefusal::None && r.code_attempted && !r.code.wrote) refusal = StackRefusal::SiteForeign;
    if (refusal == StackRefusal::None && !code_writes_allowed()) refusal = StackRefusal::CodeWritesOff;
    if (bottles_unreadable_retry(r, refusal)) return;
    if (bottles_fallback_action(refusal, true, other_slot_cheat_on()) != FallbackAction::None) {
        note(std::string("slot cheats: Exploding Bottles can no longer run beside the others: ") + describe(refusal) + ".");
        bottles_permanent(refusal);
    }
}

void shutdown_bottles() {
    g_bottles_desired.store(false, std::memory_order_release);
    if (!g_bottles.touched) return;
    note("slot cheats: trainer closing with Exploding Bottles " + std::string(g_bottles.owned ? "on" : "off") +
         " beside the others; putting the byte back and clearing +76 (cached manager only, no heap scan).");
    g_bottles.next_failure_log = 0;  // always log the close
    if (!bottles_clean_up("trainer closing", false))
        note("slot cheats: WARNING: Exploding Bottles could not be cleaned up at close; the Bottles check may still read +76 "
             "until the game reloads its story scripts (load a save). No save penalty: neither the slot nor static 0x224 is involved.");
    g_bottles = {};
    g_bottles_stuck.store(false, std::memory_order_release);
}

// ---- Attack Force and Vehicle Force together (the force pair) ---------------------------------------
// Attack Force holds the slot the normal way; the three Vehicle Force checks are patched to compare
// the slot with the AF ID (report section 9). Every write (the code and +180) happens inside one
// locked round (script_call::invoke_scope) after the same checks are repeated there. Script thread
// only, except the atomics.
enum class PairMode : std::uint8_t { Stack, Fallback };
std::atomic<PairMode> g_pair_mode{PairMode::Stack};

constexpr ULONGLONG kPairRetryMs = 2000;

// One look at the manager, the statics and the code around the three checks. Guarded reads only.
struct PairLook {
    PairInput in{};
    std::uintptr_t object{};
    std::uintptr_t program{};
    std::uintptr_t code_base{};
    bool operands_read{};
    std::array<ForceOperand, kForceSiteCount> operands{ForceOperand::Other, ForceOperand::Other, ForceOperand::Other};
};

PairLook look_pair(std::uintptr_t context, bool wanted, bool full) noexcept {
    PairLook l;
    l.in.wanted = wanted;
    l.in.code_writes_allowed = code_writes_allowed();
    cheat_features::Manager manager;
    const char* why = nullptr;
    l.in.manager_valid = cheat_features::revalidate_manager(manager, why) &&
        mem_read(manager.object + kManagerSlotOffset, l.in.slot);
    if (l.in.manager_valid) {
        l.object = manager.object;
        l.program = manager.program;
        l.in.flags = manager.flags;
        std::array<std::uint8_t, kManagerVehicleSize> vehicle{};
        l.in.vehicle_read = mem_read(manager.object + kManagerVehicleOffset, vehicle);
        for (const auto b : vehicle) l.in.vehicle_set = l.in.vehicle_set || b != 0;
    }
    const auto statics = resolve_cheat_statics(ProcessReader{}, context, l.in.manager_valid ? manager.program : 0);
    l.in.statics_ok = statics.ok && mem_read(statics.address(kStaticSuspended), l.in.static_suspended);
    // Without a manager (it was lost, or the trainer is closing) the program comes from the statics.
    if (!l.program && statics.ok) l.program = statics.program;
    std::uint64_t base = 0;
    const bool program_read = l.program >= 0x10000 &&
        mem_read(l.program + script_context::kProgramHashOffset, l.in.program_hash) &&
        mem_read(l.program + kProgramCodeOffset, base) && base >= 0x10000 &&
        mem_read(l.program + kProgramCodeSizeOffset, l.in.code_size);
    if (!program_read) return l;  // code_read false: CodeUnreadable
    l.code_base = static_cast<std::uintptr_t>(base);
    if (l.in.program_hash != kCheatsProgramHash || l.in.code_size < force_sites_end()) {
        l.in.code_read = full;  // read, but not our code: ProgramMismatch or CodeMismatch; nothing more is read
        return l;
    }
    // The 12 operand bytes (every tick); the full windows only for a round.
    l.operands_read = true;
    for (std::size_t i = 0; i < kForceSiteCount; ++i) {
        std::uint8_t op[kForcePatchSize]{};
        l.operands_read = l.operands_read && mem_read_bytes(l.code_base + kForceSites[i].patch_offset(), op, kForcePatchSize);
        l.operands[i] = classify_force_operand(op);
    }
    if (full) {
        l.in.code_read = true;
        for (std::size_t i = 0; i < kForceSiteCount && l.in.code_read; ++i)
            l.in.code_read = mem_read_bytes(l.code_base + kForceSites[i].window_offset, l.in.windows[i].data(),
                                            kForceSites[i].size);
    }
    return l;
}

// What the pair may have left, from a look (and what the round just tried).
PairResidue pair_residue(const PairLook& l, bool wrote_code) noexcept {
    PairResidue r;
    r.previously_touched = g_pair.touched;
    r.wrote_code = wrote_code;
    r.operands_read = l.operands_read;
    r.operands = l.operands;
    r.program_changed = g_pair.code_base && l.code_base &&
        (l.program != g_pair.program || l.code_base != g_pair.code_base);
    r.vehicle_pending = l.in.manager_valid && l.in.vehicle_read && l.in.vehicle_set && l.in.slot != kVehicleForceId;
    return r;
}

// Records the result of a round or look in g_pair.touched (and where the pair wrote).
void update_pair_touched(const PairLook& l, bool wrote_code) noexcept {
    const auto residue = pair_residue(l, wrote_code);
    g_pair.touched = pair_touched_after(residue);
    bool af_seen = false;
    if (l.operands_read)
        for (const auto op : l.operands) af_seen = af_seen || op == ForceOperand::Af;
    if ((wrote_code || af_seen) && l.code_base) {
        g_pair.program = l.program;
        g_pair.code_base = l.code_base;
    }
    if (!g_pair.touched) {
        g_pair.program = 0;
        g_pair.code_base = 0;
    }
}

// One locked round: looks again inside the lock, plans, writes, and reads everything back.
struct PairRound {
    bool wanted{};
    std::uintptr_t context{};
    // Results.
    PairLook look{};
    PairPlan plan{};
    bool ran{};
    std::array<CodeByteWrite, kForceSiteCount> code{};
    std::array<bool, kForceSiteCount> attempted{};
    std::array<bool, kForceSiteCount> rolled_back{};
    std::array<CodeByteWrite, kForceSiteCount> rollback{};
    bool vehicle_attempted{};
    bool vehicle_written{};
    bool after_ran{};
    PairLook after{};
    PairPlan after_plan{};
};

script_call::Result run_pair_round(PairRound& r, const char* caller) noexcept {
    auto body = [&r]() noexcept -> bool {
        r.ran = true;
        r.look = look_pair(r.context, r.wanted, true);
        r.plan = plan_pair_round(r.look.in);
        const auto& l = r.look;
        auto write_site = [&](std::size_t i, bool apply) noexcept {
            const auto address = l.code_base + kForceSites[i].patch_offset();
            const auto& from = apply ? kForceOperandVf : kForceOperandAf;
            const auto& to = apply ? kForceOperandAf : kForceOperandVf;
            return write_code(address, from.data(), to.data(), kForcePatchSize);
        };
        if (r.wanted && r.plan.refusal == PairRefusal::None) {
            // On: every original site gets the AF constant. If one write fails, the ones already
            // written in this round are put back.
            for (std::size_t i = 0; i < kForceSiteCount; ++i) {
                if (r.plan.steps[i] != PatchStep::Apply) continue;
                r.attempted[i] = true;
                r.code[i] = write_site(i, true);
                if (r.code[i].wrote) continue;
                for (std::size_t j = 0; j < i; ++j) {
                    if (!r.attempted[j] || !r.code[j].wrote) continue;
                    r.rollback[j] = write_site(j, false);
                    r.rolled_back[j] = r.rollback[j].wrote;
                }
                break;
            }
        } else if (!r.wanted) {
            // Off: the code first, then +180 (as Vehicle Force's own off zeroes it).
            for (std::size_t i = 0; i < kForceSiteCount; ++i) {
                if (r.plan.steps[i] != PatchStep::Restore) continue;
                r.attempted[i] = true;
                r.code[i] = write_site(i, false);
            }
            if (r.plan.clear_vehicle && l.object) {
                r.vehicle_attempted = true;
                const std::array<std::uint8_t, kManagerVehicleSize> zero{};
                r.vehicle_written = mem_write(l.object + kManagerVehicleOffset, zero);
            }
        }
        r.after_ran = true;
        r.after = look_pair(r.context, r.wanted, true);
        r.after_plan = plan_pair_round(r.after.in);
        return true;
    };
    return script_call::invoke_scope(caller, body);
}

bool pair_protection_ok(const PairRound& r) noexcept {
    for (std::size_t i = 0; i < kForceSiteCount; ++i) {
        if (r.attempted[i] && r.code[i].changed && !r.code[i].restored) return false;
        if (r.rollback[i].changed && !r.rollback[i].restored) return false;
    }
    return true;
}

PairEvidence pair_evidence(const PairLook& l, const PairPlan& p) noexcept {
    return {p.code_ok, p.sites, l.in.vehicle_read, l.in.vehicle_set, l.in.manager_valid, l.in.slot};
}

const char* force_site_name(ForceSiteState state) noexcept {
    switch (state) {
    case ForceSiteState::Original: return "VF";
    case ForceSiteState::Patched: return "AF";
    case ForceSiteState::Foreign: return "unexpected";
    }
    return "?";
}

std::string pair_round_text(const PairRound& r, script_call::Result result) {
    const auto& l = r.look;
    std::string text = "manager=" + hex(l.object) + " slot " + (l.in.manager_valid ? hex(l.in.slot) : std::string("unread")) +
        " flags " + hex(l.in.flags) + " program=" + hex(l.program) + " code=" + hex(l.code_base) + ", checks";
    for (std::size_t i = 0; i < kForceSiteCount; ++i) {
        text += std::string(" ") + kForceSites[i].function + " at " +
            hex(l.code_base ? l.code_base + kForceSites[i].push_offset : 0) + " " +
            (l.in.code_read ? force_site_name(r.plan.sites[i]) : "unread") + " -> " +
            (r.after.in.code_read ? force_site_name(r.after_plan.sites[i]) : "unread");
        if (r.attempted[i]) {
            const auto& c = r.code[i];
            text += std::string(" (") + protect_name(c.protect_before);
            if (c.changed)
                text += std::string(" changed to ") + protect_name(c.protect_temporary) + ", " +
                    (c.restored ? "restored" : "NOT restored, now ") + (c.restored ? "" : protect_name(c.protect_after));
            if (c.failure) text += std::string(", write failed: ") + c.failure;
            if (r.rolled_back[i]) text += ", put back";
            text += ")";
        }
        text += i + 1 < kForceSiteCount ? "," : "";
    }
    text += std::string(", +180 ") + (l.in.vehicle_read ? (l.in.vehicle_set ? "set" : "zero") : "unread") + " -> " +
        (r.after.in.vehicle_read ? (r.after.in.vehicle_set ? "set" : "zero") : "unread");
    if (r.vehicle_attempted && !r.vehicle_written) text += " (write FAILED)";
    if (r.plan.suspended) text += ", suspended by the game";
    if (r.plan.refusal != PairRefusal::None) text += std::string(", refused: ") + describe(r.plan.refusal);
    text += std::string(", result=") + script_call::describe(result);
    return text;
}

// A protection we changed and could not restore: warn, and no code write for the rest of the session.
void check_pair_protection(const PairRound& r) {
    for (std::size_t n = 0; n < 2 * kForceSiteCount; ++n) {
        const std::size_t i = n % kForceSiteCount;
        const auto& c = n < kForceSiteCount ? r.code[i] : r.rollback[i];
        if (!c.changed || c.restored) continue;
        carried::set(Carried::CheatCodeWritesOff);
        note(std::string("slot cheats: WARNING: the page protection at ") +
             hex(r.look.code_base + kForceSites[i].patch_offset()) + " could not be restored to " +
             protect_name(c.protect_before) + " (now " + protect_name(c.protect_after) + "); no more code writes this session.");
        game_features::report_status(Text::GameCheatFailed);
        return;
    }
}

bool round_wrote_code(const PairRound& r) noexcept {
    for (std::size_t i = 0; i < kForceSiteCount; ++i)
        if (r.attempted[i] || r.rollback[i].wrote || r.rollback[i].failure || r.rollback[i].changed) return true;
    return false;
}

// After a round: the touched state from what the round tried and what reads back. A round that
// did not run its body changes nothing.
void after_pair_round(const PairRound& r) noexcept {
    if (!r.ran) return;
    const bool wrote = round_wrote_code(r);
    // The body ran its after-look only if it got that far (a fault stops it); without it, the
    // before-look and the writes it tried stand for it.
    const auto& l = r.after_ran ? r.after : r.look;
    update_pair_touched(l, wrote);
    g_pair.unreadable_since = track_code_unreadable(g_pair.unreadable_since, l.in.code_read, GetTickCount64());
}

bool pair_round_on(const PairRound& r, script_call::Result result) noexcept {
    if (result != script_call::Result::Ok || !r.ran || r.plan.refusal != PairRefusal::None) return false;
    return pair_on_done(pair_evidence(r.after, r.after_plan), pair_protection_ok(r));
}

// The refusal a failed on round stands for (a failed write counts as code that is not ours).
PairRefusal pair_round_refusal(const PairRound& r) noexcept {
    auto refusal = r.ran ? r.plan.refusal : PairRefusal::None;
    bool write_failed = false;
    for (std::size_t i = 0; i < kForceSiteCount; ++i) write_failed = write_failed || (r.attempted[i] && !r.code[i].wrote);
    if (refusal == PairRefusal::None && write_failed) refusal = PairRefusal::CodeMismatch;
    if (refusal == PairRefusal::None && !code_writes_allowed()) refusal = PairRefusal::CodeWritesOff;
    return refusal;
}

bool pair_unreadable_long() noexcept {
    return code_unreadable_long(g_pair.unreadable_since, GetTickCount64());
}

// Keeps the menu honest while the pair should be off but cannot be put back: a plain guarded look.
void update_pair_stuck(std::uintptr_t context) noexcept {
    const auto look = look_pair(context, false, false);
    bool af_seen = false;
    if (look.operands_read)
        for (const auto op : look.operands) af_seen = af_seen || op == ForceOperand::Af;
    const bool possible = script_call::usable() && code_writes_allowed();
    const bool stuck = pair_shown_stuck(af_seen, look.in.manager_valid && look.in.slot == kAttackForceId, possible);
    if (stuck != g_pair_stuck.exchange(stuck, std::memory_order_acq_rel))
        note(stuck ? "slot cheats: Vehicle Force is still acting with Attack Force and its checks cannot be put back now "
                     "(script_call unavailable or code writes off); it stays on with Attack Force until the game reloads "
                     "its story scripts (load a save)."
                   : "slot cheats: Vehicle Force is no longer known to act with Attack Force.");
}

// Off (pair ended, suspension, close): one round that puts the three checks back and zeroes +180.
// Returns true once nothing of the pair is left (pair_touched_after). `allow_scan` false (the
// close) uses only the cached manager.
bool pair_clean_up(const char* why, bool allow_scan, bool report_off) {
    const auto now = GetTickCount64();
    const bool log_failure = now >= g_pair.next_failure_log;
    if (!script_call::usable()) {
        if (log_failure) {
            g_pair.next_failure_log = now + 30000;
            note(std::string("slot cheats: Vehicle Force beside Attack Force (") + why +
                 "): cannot put the three checks back, script_call is unavailable or latched off.");
        }
        return false;
    }
    if (allow_scan) {
        // Refresh the cached manager outside the lock (it may have moved); the round revalidates it.
        cheat_features::Manager manager;
        const char* why_manager = nullptr;
        cheat_features::locate_manager(manager, why_manager, false);
    }
    PairRound r;
    r.wanted = false;
    r.context = slot_context(true);
    const auto result = run_pair_round(r, "Slot cheats (forces apart)");
    check_pair_protection(r);
    after_pair_round(r);
    const bool done = r.ran && !g_pair.touched;
    if (done || log_failure) {
        if (!done) g_pair.next_failure_log = now + 30000;
        note(std::string("slot cheats: Vehicle Force beside Attack Force off (") + why + "): " + pair_round_text(r, result) +
             (!r.look.in.manager_valid ? "; the cheat manager could not be validated, the code was handled through the program" : "") +
             (done ? "; nothing of the pair is left." : "; NOT confirmed off, retried later."));
    }
    if (done) {
        const bool was_owned = g_pair.owned;
        g_pair = {};
        g_pair_stuck.store(false, std::memory_order_release);
        if (was_owned && report_off) game_features::report_status(Text::SlotCheatOff);
    }
    return done;
}

// A permanent refusal found inside a locked round: Vehicle Force is unticked (Attack Force stays),
// and the two exclude each other again for the session.
void pair_permanent(PairRefusal refusal) {
    g_pair_mode.store(PairMode::Fallback, std::memory_order_release);
    g_pair_desired.store(false, std::memory_order_release);
    g_pair.owned = false;
    note(std::string("slot cheats: Vehicle Force beside Attack Force is OFF for this session: ") + describe(refusal) +
         ". Vehicle Force is unticked; from now on the two exclude each other, as before.");
    if (g_pair.touched) pair_clean_up("the patch was refused", true, false);
    game_features::report_status(Text::ForcePairRefused);
}

// Refuses the pair for a reason that may pass: Vehicle Force is unticked, Attack Force stays.
void pair_refuse(const std::string& why, Text status) {
    note("slot cheats: refused to switch on Vehicle Force beside Attack Force: " + why + ".");
    g_pair_desired.store(false, std::memory_order_release);
    game_features::report_status(status);
}

// After a refused or failed on (or keep) round: permanent -> fallback; unreadable code for a short
// time -> retried; anything else -> whatever the round may have left is put back.
void pair_round_failed(const PairRound& r) {
    const auto refusal = pair_round_refusal(r);
    if (pair_fallback_action(refusal, true, pair_unreadable_long()) == PairFallback::Untick) {
        pair_permanent(refusal);
        return;
    }
    if (refusal == PairRefusal::CodeUnreadable) {
        const auto now = GetTickCount64();
        if (now >= g_pair.next_failure_log) {
            g_pair.next_failure_log = now + 30000;
            note("slot cheats: Vehicle Force beside Attack Force: the code could not be read (a script reload?); retried, "
                 "and given up after 30 s.");
        }
    }
    if (g_pair.touched) pair_clean_up("the round did not complete", true, false);
}

// Switching on (Attack Force is ours in the slot): one round that patches the three checks.
void pair_switch_on() {
    if (!script_call::usable()) {
        pair_refuse(script_call::suspect() ? "script_call is latched off after an earlier failure"
                                           : "script_call was not found at startup",
                    Text::GameCheatUnavailable);
        return;
    }
    const auto context = slot_context(true);
    if (!context) {
        pair_refuse("no running script context runs both c3607fd5 and 17ca1d94", Text::GameCheatFailed);
        return;
    }
    const auto pre = plan_pair_round(look_pair(context, true, true).in);
    if (pre.refusal != PairRefusal::None && !pair_refusal_permanent(pre.refusal)) {
        // Attack Force is ours, so this passes (the slot side handles a suspension or a takeover).
        const auto now = GetTickCount64();
        if (now >= g_pair.next_failure_log) {
            g_pair.next_failure_log = now + 30000;
            note(std::string("slot cheats: Vehicle Force beside Attack Force waits: ") + describe(pre.refusal) + ".");
        }
        return;
    }
    if (pre.refusal != PairRefusal::None)
        note(std::string("slot cheats: Vehicle Force beside Attack Force: ") + describe(pre.refusal) +
             " (read outside the lock); checking again inside it.");
    PairRound r;
    r.wanted = true;
    r.context = context;
    const auto result = run_pair_round(r, "Slot cheats (forces together)");
    check_pair_protection(r);
    after_pair_round(r);
    const bool done = pair_round_on(r, result);
    note(std::string("slot cheats: on Vehicle Force beside Attack Force: ") + pair_round_text(r, result) +
         (done ? "; the three Vehicle Force checks compare the slot with Attack Force's ID." : "; NOT on.") +
         (g_pair.touched ? "" : " Nothing was left in the code."));
    if (done) {
        g_pair.owned = true;
        g_pair.next_failure_log = 0;
        g_pair_stuck.store(false, std::memory_order_release);
        game_features::report_status(Text::ForcePairOn);
        return;
    }
    pair_round_failed(r);
}

// Whether a switch-on of `cheat` alone must wait for the pair's cleanup.
bool pair_blocks(SlotCheat cheat) noexcept {
    const bool with_af = g_pair_desired.load(std::memory_order_acquire) &&
        g_slot_desired.load(std::memory_order_acquire) == SlotCheat::AttackForce;
    return pair_blocks_slot_on(cheat, g_pair.touched, with_af);
}

void tick_pair() {
    const auto now = GetTickCount64();
    if (g_pair_mode.load(std::memory_order_acquire) == PairMode::Fallback &&
        g_pair_desired.exchange(false, std::memory_order_acq_rel)) {
        note("slot cheats: Vehicle Force unticked: it cannot run beside Attack Force (the patch was refused earlier in this session).");
        game_features::report_status(Text::ForcePairRefused);
    }
    const bool wanted = pair_wanted(g_pair_desired.load(std::memory_order_acquire),
                                    g_slot_desired.load(std::memory_order_acquire), g_slot.owned, g_slot.suspended);
    if (!wanted && !g_pair.touched) {
        g_pair_stuck.store(false, std::memory_order_release);
        return;
    }
    if (now < g_pair.next_attempt) return;

    if (!wanted) {
        g_pair.owned = false;
        const bool user = !g_pair_desired.load(std::memory_order_acquire) ||
            g_slot_desired.load(std::memory_order_acquire) != SlotCheat::AttackForce;
        const char* why = user ? "Attack Force or Vehicle Force unticked"
            : g_slot.suspended ? "the game suspended cheats" : "Attack Force is not ours in the slot";
        if (!pair_clean_up(why, true, user)) {
            g_pair.next_attempt = now + kPairRetryMs;
            update_pair_stuck(slot_context(false));
        }
        return;
    }
    g_pair_stuck.store(false, std::memory_order_release);  // wanted: the box is ticked anyway
    if (!g_pair.owned) {
        pair_switch_on();
        if (!g_pair.owned) g_pair.next_attempt = now + kPairRetryMs;
        return;
    }

    // Ours: a cheap guarded look first (program, code base, the 12 operand bytes); a locked round
    // with the full checks only when something changed (a reloaded program, or VF operands again).
    const auto look = look_pair(slot_context(false), true, false);
    const bool same_program = look.code_base && look.program == g_pair.program && look.code_base == g_pair.code_base;
    if (pair_keep_ok(same_program, look.operands_read, look.operands)) return;
    if (!look.in.manager_valid || look.in.slot != kAttackForceId) return;  // the slot side decides first
    if (!script_call::usable()) {
        g_pair.next_attempt = now + kPairRetryMs;
        return;
    }
    PairRound r;
    r.wanted = true;
    r.context = slot_context(true);
    const auto result = run_pair_round(r, "Slot cheats (forces kept together)");
    check_pair_protection(r);
    after_pair_round(r);
    const bool done = pair_round_on(r, result);
    note(std::string("slot cheats: Vehicle Force beside Attack Force kept in place: ") + pair_round_text(r, result) +
         (done ? "." : "; NOT done, retried."));
    if (done) return;
    g_pair.next_attempt = now + kPairRetryMs;
    const auto refusal = pair_round_refusal(r);
    if (refusal == PairRefusal::None || !pair_refusal_permanent(refusal)) return;  // transient: retried
    if (refusal == PairRefusal::CodeUnreadable && !pair_unreadable_long()) return;  // a reload in progress: retried
    g_pair.owned = false;
    pair_round_failed(r);
}

void shutdown_pair() {
    g_pair_desired.store(false, std::memory_order_release);
    if (!g_pair.touched) return;
    note("slot cheats: trainer closing with Vehicle Force beside Attack Force " + std::string(g_pair.owned ? "on" : "off") +
         "; putting the three checks back and zeroing +180 (cached manager only, no heap scan).");
    g_pair.next_failure_log = 0;  // always log the close
    if (!pair_clean_up("trainer closing", false, false))
        note("slot cheats: WARNING: the Vehicle Force checks could not be put back at close; while the game's Attack Force is "
             "on, Vehicle Force's effects come with it, and the game's own Vehicle Force combination does not work until the "
             "game reloads its story scripts (load a save). No save penalty: the slot and static 0x224 are not involved.");
    g_pair = {};
    g_pair_stuck.store(false, std::memory_order_release);
}

// Polls the spawn state about every 100 ms. The request object can move with the GC, so its
// pointer is read again from the validated manager on every poll and never kept.
void end_spawn_watch(PlacedSpawn status, const Entity& vehicle = {}) noexcept {
    if (g_spawn_watch.placed) g_placed = {status, vehicle};
    g_spawn_watch = {};
}

// Moves a placed spawn out of a state it is stuck in, exactly as the game's own f_01242d does
// (state, then the "entered" byte cleared), under the script VM lock so the request cannot move.
bool unstick_placed_spawn(std::int32_t from, std::int32_t to, const std::string& name) {
    bool moved = false;
    auto body = [&moved, from, to]() noexcept -> bool {
        cheat_features::Manager manager;
        const char* why = nullptr;
        std::uintptr_t request = 0;
        std::int32_t state = 0;
        if (!cheat_features::revalidate_manager(manager, why) ||
            !mem_read(manager.object + kManagerSpawnRequestOffset, request) || request < 0x10000 ||
            !mem_read(request + kSpawnRequestStateOffset, state) || state != from) return false;
        moved = mem_write(request + kSpawnRequestEnteredOffset, std::uint8_t{0}) &&
                mem_write(request + kSpawnRequestStateOffset, to);
        return moved;
    };
    const auto result = script_call::invoke_scope("In-game cheats (stuck spawn)", body);
    // script_call may be off after a fault. The screen is black, so the request is then moved without the lock.
    if (!moved && !script_call::usable()) body();
    note(name + "stuck in state " + std::to_string(from) + (moved ? ", moved to state " : ", could not be moved to state ") +
         std::to_string(to) + " (" + script_call::describe(result) + ").");
    return moved;
}

// The place is known for one script frame before the game creates its vehicle. Parks the spawn there.
void hold_placed_spawn(const std::string& name) {
    SpawnSpot spot;
    bool held = false;
    auto body = [&]() noexcept -> bool {
        cheat_features::Manager manager;
        const char* why = nullptr;
        std::uintptr_t request = 0;
        std::int32_t state = 0;
        std::uint8_t entered = 1;
        float position[3]{};
        if (!cheat_features::revalidate_manager(manager, why) ||
            !mem_read(manager.object + kManagerSpawnRequestOffset, request) || request < 0x10000 ||
            !mem_read(request + kSpawnRequestStateOffset, state) ||
            !mem_read(request + kSpawnRequestEnteredOffset, entered) || !spawn_can_hold(state, entered) ||
            !mem_read(request + kSpawnRequestPositionOffset, position) ||
            !mem_read(request + kSpawnRequestHeadingOffset, spot.heading)) return false;
        spot.x = position[0];
        spot.y = position[1];
        spot.z = position[2];
        held = mem_write(request + kSpawnRequestStateOffset, kSpawnHeldState);
        return held;
    };
    const auto result = script_call::invoke_scope("In-game cheats (hold spawn)", body);
    g_spawn_watch.hold = false;
    note(name + (held ? "held at " : "NOT held (the game creates its own vehicle), spot ") + std::to_string(spot.x) +
         ", " + std::to_string(spot.y) + ", " + std::to_string(spot.z) + ", heading " + std::to_string(spot.heading) +
         " (" + script_call::describe(result) + ").");
    if (!held) return;
    g_spawn_watch.last_state = kSpawnHeldState;
    g_spawn_watch.in_state = 0;
    g_placed = {PlacedSpawn::Held, {}, spot};
}

void tick_spawn_watch() noexcept {
    if (!g_spawn_watch.active) return;
    const auto now = GetTickCount64();
    const auto since_poll = now - g_spawn_watch.last_poll;
    // States 6 and 8 last one frame, so a spawn that is held or given a vehicle is read every frame.
    if (since_poll < 100 && !g_spawn_watch.hold && !g_spawn_watch.own_vehicle) return;
    g_spawn_watch.last_poll = now;
    const auto step = since_poll < 250 ? since_poll : 250;
    g_spawn_watch.in_state += step;
    g_spawn_watch.watched += step;
    const std::string name = std::string("spawn '") + g_spawn_watch.name + "': ";
    const auto elapsed = now - g_spawn_watch.started;
    cheat_features::Manager manager;
    const char* why = nullptr;
    std::uintptr_t request = 0;
    std::int32_t state = -1;
    // A spawn that is held or uses a given vehicle leaves the screen black when it is abandoned.
    const auto wait_for_memory = [step] {
        g_spawn_watch.unreadable += step;
        return (g_spawn_watch.hold || g_spawn_watch.own_vehicle || g_placed.status == PlacedSpawn::Held) &&
            g_spawn_watch.unreadable < 5000;
    };
    if (!cheat_features::locate_manager(manager, why, false)) {
        if (wait_for_memory()) return;
        note(name + "watch ended, the manager could not be validated: " + (why ? why : "unknown") + ".");
        end_spawn_watch(PlacedSpawn::Lost);
        return;
    }
    if (!mem_read(manager.object + kManagerSpawnRequestOffset, request) || request < 0x10000 ||
        !mem_read(request + kSpawnRequestStateOffset, state)) {
        if (wait_for_memory()) return;
        note(name + "watch ended, the request state could not be read.");
        end_spawn_watch(PlacedSpawn::Lost);
        return;
    }
    g_spawn_watch.unreadable = 0;
    if (state != g_spawn_watch.last_state) {
        note(name + "state " + std::to_string(g_spawn_watch.last_state) + " -> " + std::to_string(state) + " after " +
             std::to_string(elapsed) + " ms.");
        g_spawn_watch.last_state = state;
        g_spawn_watch.in_state = 0;
    }
    if (g_spawn_watch.hold && state == 6) {
        hold_placed_spawn(name);
        return;
    }
    if (!spawn_running(state)) {
        note(name + "finished (state 0) after " + std::to_string(elapsed) + " ms.");
        // The handle stays in the request until the next spawn clears it.
        Entity vehicle{};
        const bool read = !g_spawn_watch.placed || mem_read(request + kSpawnRequestVehicleOffset, vehicle);
        end_spawn_watch(read ? PlacedSpawn::Finished : PlacedSpawn::Lost, vehicle);
    } else if (g_spawn_watch.watched > 120000) {
        note(name + "still running after 120 s; no longer watched.");
        end_spawn_watch(PlacedSpawn::Lost);
    } else if (g_spawn_watch.placed) {
        if (const auto next = unstick_spawn_state(state, g_spawn_watch.in_state, g_spawn_watch.own_vehicle)) {
            // A move that failed is tried again on the next poll.
            if (unstick_placed_spawn(state, next, name)) {
                if (state == kSpawnHeldState) g_placed = {PlacedSpawn::Running, {}, {}};
                g_spawn_watch.in_state = 0;
            }
        }
    }
}

// ---- One-shots ---------------------------------------------------------------------------
Text run_heat() {
    const auto ped = current_ped();
    if (!ped.IsValid()) return Text::LocalPlayerNotReady;
    const auto hash = invoke<std::uint32_t>(kHeatGet, ped, kHeatCategory, ped, true);
    const int index = heat_index_from_hash(hash);
    const auto step = raise_step(index);
    note("Raise Heat Level: current index " + std::to_string(index) + ".");
    switch (step.kind) {
    case StepKind::AtCap:
    case StepKind::Nothing:
        return Text::CheatAtLimit;
    case StepKind::ClearOnly:
        invoke<void>(kHeatClear, ped, kHeatCategory, Entity{});
        return Text::CheatApplied;
    case StepKind::Set:
        if (invoke<bool>(kHeatHasRecord, ped, kHeatCategory, false) &&
            invoke<std::int32_t>(kGetPlayerWantedLevel, ped) == 0)
            invoke<void>(kClearWanted, ped);
        invoke<void>(kHeatClear, ped, kHeatCategory, Entity{});
        invoke<void>(kHeatSet, ped, kHeatCategory, ped, heat_hash_for_index(step.target), true, true, -1.0f, false);
        note("Raise Heat Level: set index " + std::to_string(step.target) + ".");
        return Text::CheatApplied;
    }
    return Text::ActionFailed;
}

Text run_wanted() {
    const auto ped = current_ped();
    if (!ped.IsValid()) return Text::LocalPlayerNotReady;
    const int level = invoke<std::int32_t>(kGetPlayerWantedLevel, ped);
    const auto step = raise_step(level);
    note("Raise Wanted Level: current level " + std::to_string(level) + ".");
    switch (step.kind) {
    case StepKind::AtCap:
    case StepKind::Nothing:
        return Text::CheatAtLimit;
    case StepKind::ClearOnly:
        invoke<void>(kClearWanted, ped);
        return Text::CheatApplied;
    case StepKind::Set:
        invoke<void>(kSetPlayerWantedLevel, ped, static_cast<std::int32_t>(step.target));
        note("Raise Wanted Level: set level " + std::to_string(step.target) + ".");
        return Text::CheatApplied;
    }
    return Text::ActionFailed;
}

Text run_parachute() {
    const auto ped = current_ped();
    if (!ped.IsValid()) return Text::LocalPlayerNotReady;
    invoke<void>(kGiveParachute, ped, true, std::int32_t{0});
    return Text::CheatApplied;
}

Text run_repair() {
    const auto ped = current_ped();
    if (!ped.IsValid()) return Text::LocalPlayerNotReady;
    auto vehicle = invoke<Entity>(kGetVehiclePedIsIn, ped, false);
    if (!exists(vehicle)) vehicle = invoke<Entity>(kGetLastVehicle, ped);
    if (!exists(vehicle)) return Text::VehicleRequired;
    invoke<void>(kRepairPrepare, vehicle, false);
    invoke<void>(kSetVehicleFixed, vehicle);
    invoke<void>(kReferenceVehicleFuelValue, vehicle, 1.0f);
    return Text::CheatApplied;
}

Text run_clear_weather() {
    invoke<void>(kClearWeatherOverride);
    note("Clear weather override sent.");
    return Text::CheatApplied;
}

// The spec's f_0694bf: the handler picks the next weather from the game's own counter when its
// variant byte is 1, so the byte is set around the call and restored.
Text run_weather() { return run_game_cheat("Cycle Weather", kHandlerCycleWeather, GameCheatKind::WeatherVariantOne); }

// +6 / -6 hours through the game's own clock native (f_041dec), keeping minutes and seconds.
Text run_clock(int delta) {
    const auto hour = invoke<std::int32_t>(kGetClockHours);
    const auto minute = invoke<std::int32_t>(kGetClockMinutes);
    const auto second = invoke<std::int32_t>(kGetClockSeconds);
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        note("Time shift not run: the clock read " + std::to_string(hour) + ":" + std::to_string(minute) + ":" +
             std::to_string(second) + ".");
        return Text::ActionFailed;
    }
    const int target = shifted_hour(hour, delta);
    invoke<void>(kSetClockLikeGame, target, minute, second);
    note("Time shifted " + std::to_string(delta) + " h: " + std::to_string(hour) + " -> " + std::to_string(target) + ".");
    return Text::CheatApplied;
}

} // namespace

bool toggle_available(Toggle toggle) noexcept {
    switch (toggle) {
    case Toggle::NoFallDamage:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGetPlayerIndex, kSetPlayerModifier, kSetPedFallLimit});
    case Toggle::IncendiaryAmmo:
        return handlers({kGetPlayerIndex, kSetIncendiaryAmmo});
    case Toggle::ExplosiveShotgun:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGetPlayerIndex, kGetCurrentPedWeapon, kSetExplosiveAmmo}) &&
            game_cheats_available();
    default:
        break;
    }
    return static_cast<std::size_t>(toggle) >= kFirstFilterToggle && static_cast<std::size_t>(toggle) < kToggleCount &&
        handlers({kGetPlayerPed, kDoesEntityExist, kStartFilter, kStopFilter});
}

bool toggle_enabled(Toggle toggle) noexcept {
    const auto index = static_cast<std::size_t>(toggle);
    return index < kToggleCount && g_enabled[index].load(std::memory_order_acquire);
}

bool set_toggle(Toggle toggle, bool value) {
    const auto index = static_cast<std::size_t>(toggle);
    if (index >= kToggleCount || g_stopping.load(std::memory_order_acquire)) return false;
    if (value && !toggle_available(toggle)) return false;
    const bool previous = g_enabled[index].exchange(value, std::memory_order_acq_rel);
    if (previous == value) return true;
    if (toggle == Toggle::ExplosiveShotgun) {
        if (value) {
            // The tick calls the game's own grant handler (f_041694) on the script thread, retrying a few times.
            g_shotgun_grant_attempts = 0;
            g_shotgun_grant_next = 0;
            g_shotgun_grant_pending.store(true, std::memory_order_release);
        } else {
            g_shotgun_clear_requested.store(true, std::memory_order_release);
        }
    }
    note(std::string(toggle_name(index)) + (value ? " switched on." : " switched off."));
    game_features::report_status(value ? Text::ModifiersApplied : Text::ModifiersRestored);
    return true;
}

bool game_cheats_available() noexcept {
    return native_invoker::ready() && script_call::usable() && cheat_features::available();
}

bool vehicle_available() noexcept { return game_cheats_available(); }

bool action_available(Action action) noexcept {
    switch (action) {
    case Action::Cash:
    case Action::BodyArmor:
    case Action::MaxAmmo:
    case Action::RocketLauncher:
    case Action::AllExplosiveWeapons:
    case Action::CycleWeather:
        return game_cheats_available();
    case Action::RaiseHeat:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGetPlayerWantedLevel, kHeatGet, kHeatClear, kHeatHasRecord,
            kHeatSet, kClearWanted});
    case Action::RaiseWanted:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGetPlayerWantedLevel, kSetPlayerWantedLevel, kClearWanted});
    case Action::Parachute:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGiveParachute});
    case Action::RepairVehicle:
        return handlers({kGetPlayerPed, kDoesEntityExist, kGetVehiclePedIsIn, kGetLastVehicle, kRepairPrepare,
            kSetVehicleFixed, kReferenceVehicleFuelValue});
    case Action::TimeForward:
    case Action::TimeBack:
        return handlers({kGetClockHours, kGetClockMinutes, kGetClockSeconds, kSetClockLikeGame});
    case Action::ClearWeather:
        return handlers({kClearWeatherOverride});
    case Action::Count:
        break;
    }
    return false;
}

bool run_action(Action action) {
    if (!action_available(action)) {
        game_features::report_status(Text::PlayerHandlersUnavailable);
        return false;
    }
    auto queue = [](Text (*fn)()) { return game_features::queue_action(Text::ActionQueued, [fn] { return fn(); }); };
    switch (action) {
    case Action::Cash: return queue([] { return run_game_cheat("$250,000", kHandlerCash); });
    case Action::RaiseHeat: return queue(run_heat);
    case Action::RaiseWanted: return queue(run_wanted);
    case Action::BodyArmor: return queue([] { return run_game_cheat("Body Armor", kHandlerBodyArmor); });
    case Action::Parachute: return queue(run_parachute);
    case Action::MaxAmmo: return queue([] { return run_game_cheat("Max Ammo", kHandlerMaxAmmo); });
    case Action::RocketLauncher: return queue([] { return run_game_cheat("Hauners H-AT", kHandlerRocketLauncher); });
    case Action::AllExplosiveWeapons:
        return queue([] { return run_game_cheat("All Explosive Weapons", kHandlerAllExplosives); });
    case Action::RepairVehicle: return queue(run_repair);
    case Action::TimeForward: return queue([] { return run_clock(6); });
    case Action::TimeBack: return queue([] { return run_clock(-6); });
    case Action::CycleWeather: return queue(run_weather);
    case Action::ClearWeather: return queue(run_clear_weather);
    case Action::Count: break;
    }
    return false;
}

bool spawn_vehicle(std::size_t index) {
    if (index >= kVehicleCheats.size() || !vehicle_available()) {
        game_features::report_status(Text::PlayerHandlersUnavailable);
        return false;
    }
    const auto& vehicle = kVehicleCheats[index];
    return game_features::queue_action(Text::ActionQueued, [vehicle] {
        return run_game_cheat(vehicle.name, vehicle.handler, GameCheatKind::VehicleSpawn);
    });
}

bool slot_cheats_available() noexcept { return game_cheats_available(); }

bool bottles_stacks() noexcept { return g_bottles_mode.load(std::memory_order_acquire) == BottlesMode::Stack; }
bool bottles_stuck() noexcept { return g_bottles_stuck.load(std::memory_order_acquire); }
bool forces_stack() noexcept { return g_pair_mode.load(std::memory_order_acquire) == PairMode::Stack; }
bool pair_stuck() noexcept { return g_pair_stuck.load(std::memory_order_acquire); }

bool slot_cheat_shown(SlotCheat cheat) noexcept {
    if (cheat == SlotCheat::None) return false;
    if (cheat == SlotCheat::ExplodingBottles && (g_bottles_desired.load(std::memory_order_acquire) ||
                                                 g_bottles_stuck.load(std::memory_order_acquire)))
        return true;
    const auto desired = g_slot_desired.load(std::memory_order_acquire);
    if (slot_wish_shows({desired, g_pair_desired.load(std::memory_order_acquire)}, cheat)) return true;
    if (cheat == SlotCheat::VehicleForce && g_pair_stuck.load(std::memory_order_acquire)) return true;
    // Exploding Balls waiting for a safe moment still holds the slot: shown on until it is off,
    // unless another cheat is already wanted (at most one box is ticked).
    return desired == SlotCheat::None && cheat == SlotCheat::ExplodingBalls &&
        g_slot_owned_view.load(std::memory_order_acquire) == cheat &&
        g_slot_balls_waiting.load(std::memory_order_acquire);
}

std::string slot_wish_text(SlotWish wish) {
    if (wish.cheat == SlotCheat::AttackForce && wish.pair) return "Attack Force + Vehicle Force";
    return slot_cheat_name(wish.cheat);
}

bool set_slot_cheat(SlotCheat cheat, bool value) {
    if (!slot_cheat_info(cheat) || g_stopping.load(std::memory_order_acquire)) return false;
    if (value) {
        if (!slot_cheats_available()) return false;
        if (!slot_cheat_exclusive(cheat, bottles_stacks())) {
            // Exploding Bottles beside the others: its own wish, the slot is left alone.
            if (!g_bottles_desired.exchange(true, std::memory_order_acq_rel))
                note(std::string("slot cheats: ") + slot_cheat_name(cheat) + " ticked (beside the others).");
            return true;
        }
    } else if (cheat == SlotCheat::ExplodingBottles && g_bottles_desired.exchange(false, std::memory_order_acq_rel)) {
        note(std::string("slot cheats: ") + slot_cheat_name(cheat) + " unticked (beside the others).");
    }
    // The slot wish (next_slot_wish). The pair flag is stored first: it only counts together with
    // Attack Force, so the script thread never acts on a half-made wish. The slot cheat is changed
    // by compare and exchange, so a refusal the script thread stored meanwhile is not overwritten.
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto current = g_slot_desired.load(std::memory_order_acquire);
        const SlotWish now{current, current == SlotCheat::AttackForce && g_pair_desired.load(std::memory_order_acquire)};
        const auto next = next_slot_wish(now, cheat, value, forces_stack());
        if (next == now) return true;
        g_pair_desired.store(next.pair, std::memory_order_release);
        if (g_slot_desired.compare_exchange_strong(current, next.cheat, std::memory_order_acq_rel)) {
            note(std::string("slot cheats: ") + slot_cheat_name(cheat) + (value ? " ticked" : " unticked") + ": " +
                 slot_wish_text(now) + " -> " + slot_wish_text(next) + ".");
            return true;
        }
    }
    return true;
}

SlotStatus slot_status() noexcept { return g_slot_status.load(std::memory_order_acquire); }

bool start_placed_spawn(std::uint64_t model, Text& status, bool hold) {
    if (!model || !vehicle_available()) {
        status = Text::GameCheatUnavailable;
        return false;
    }
    if (g_spawn_watch.active && g_spawn_watch.placed) {
        status = Text::GameCheatSpawnRunning;
        return false;
    }
    g_placed = {};
    status = run_game_cheat("any vehicle", kPlacementHandler, GameCheatKind::VehicleSpawn, model);
    if (g_placed.status != PlacedSpawn::Running) return false;
    g_spawn_watch.hold = hold;
    return true;
}

PlacedSpawn poll_placed_spawn(Entity& vehicle, SpawnSpot* spot) {
    const auto result = g_placed;
    if (result.status != PlacedSpawn::Running && result.status != PlacedSpawn::Held) g_placed = {};
    vehicle = result.vehicle;
    if (spot) *spot = result.spot;
    return result.status;
}

bool resume_held_spawn(const Entity& vehicle) {
    if (g_placed.status != PlacedSpawn::Held) return false;
    bool resumed = false;
    auto body = [&]() noexcept -> bool {
        cheat_features::Manager manager;
        const char* why = nullptr;
        std::uintptr_t request = 0;
        std::int32_t state = 0;
        resumed = cheat_features::revalidate_manager(manager, why) &&
            mem_read(manager.object + kManagerSpawnRequestOffset, request) && request >= 0x10000 &&
            mem_read(request + kSpawnRequestStateOffset, state) && state == kSpawnHeldState &&
            mem_write(request + kSpawnRequestVehicleOffset, vehicle) &&
            mem_write(request + kSpawnRequestEnteredOffset, std::uint8_t{0}) &&
            mem_write(request + kSpawnRequestStateOffset, std::int32_t{7});
        return resumed;
    };
    const auto result = script_call::invoke_scope("In-game cheats (resume spawn)", body);
    note(std::string("held spawn ") + (resumed ? "resumed with the given vehicle (" : "NOT resumed (") +
         script_call::describe(result) + ").");
    if (!resumed) return false;
    g_spawn_watch.own_vehicle = true;
    g_placed = {PlacedSpawn::Running, {}, {}};
    return true;
}

void cancel_held_spawn() {
    if (g_placed.status != PlacedSpawn::Held) return;
    if (unstick_placed_spawn(kSpawnHeldState, 9, "held spawn: ")) g_placed = {};
    else g_spawn_watch.in_state = kSpawnHeldLimitMs;  // the watch keeps trying
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    // The slot cheats' state check comes first on every tick (spec 7.3).
    if (native_invoker::ready()) {
        tick_slot();
        tick_pair();
        tick_bottles();
    }
    tick_impl();
}

void shutdown() {
    // Slot cheats first: the off round needs the cheat manager that cheat_features::shutdown()
    // forgets, so game_features calls this shutdown before that one.
    if (native_invoker::ready()) {
        cancel_held_spawn();
        if (g_spawn_watch.own_vehicle && !unstick_placed_spawn(7, 9, "trainer closing: "))
            unstick_placed_spawn(8, 9, "trainer closing: ");
        shutdown_bottles();
        shutdown_pair();  // before the slot: the checks go back while Attack Force still holds it
        shutdown_slot();
    }
    g_stopping.store(true, std::memory_order_release);
    for (auto& flag : g_enabled) flag.store(false, std::memory_order_release);
    g_shotgun_grant_pending.store(false, std::memory_order_release);
    // One last pass with everything off undoes whatever is still applied.
    tick_impl();
    g_nofall = {};
    g_incendiary_index = -1;
    g_shotgun_touched = false;
    g_filters_applied = 0;
    g_filters_ped = {};
    g_spawn_watch = {};
    g_placed = {};
}

} // namespace builtin_cheats
