#include "builtin_cheats.hpp"

#include "cheat_features.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace builtin_cheats {

namespace {

using i18n::Text;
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
} g_spawn_watch;
// Result of the last placed spawn, until poll_placed_spawn takes it.
struct PlacedResult {
    PlacedSpawn status{PlacedSpawn::None};
    Entity vehicle{};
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
    return address >= 0x10000 && !process_memory::read(address, {reinterpret_cast<char*>(&value), sizeof(T)});
}
template <typename T>
bool mem_write(std::uintptr_t address, const T& value) noexcept {
    return address >= 0x10000 && !process_memory::write(address, {reinterpret_cast<const char*>(&value), sizeof(T)});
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

// Polls the spawn state about every 100 ms. The request object can move with the GC, so its
// pointer is read again from the validated manager on every poll and never kept.
void end_spawn_watch(PlacedSpawn status, const Entity& vehicle = {}) noexcept {
    if (g_spawn_watch.placed) g_placed = {status, vehicle};
    g_spawn_watch = {};
}

// Moves a placed spawn out of a state it is stuck in, exactly as the game's own f_01242d does
// (state, then the "entered" byte cleared), under the script VM lock so the request cannot move.
void unstick_placed_spawn(std::int32_t from, std::int32_t to, const std::string& name) {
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
    note(name + "stuck in state " + std::to_string(from) + (moved ? ", moved to state " : ", could not be moved to state ") +
         std::to_string(to) + " (" + script_call::describe(result) + ").");
}

void tick_spawn_watch() noexcept {
    if (!g_spawn_watch.active) return;
    const auto now = GetTickCount64();
    const auto since_poll = now - g_spawn_watch.last_poll;
    if (since_poll < 100) return;
    g_spawn_watch.last_poll = now;
    g_spawn_watch.in_state += since_poll < 250 ? since_poll : 250;
    const std::string name = std::string("spawn '") + g_spawn_watch.name + "': ";
    const auto elapsed = now - g_spawn_watch.started;
    cheat_features::Manager manager;
    const char* why = nullptr;
    std::uintptr_t request = 0;
    std::int32_t state = -1;
    if (!cheat_features::locate_manager(manager, why, false)) {
        note(name + "watch ended, the manager could not be validated: " + (why ? why : "unknown") + ".");
        end_spawn_watch(PlacedSpawn::Lost);
        return;
    }
    if (!mem_read(manager.object + kManagerSpawnRequestOffset, request) || request < 0x10000 ||
        !mem_read(request + kSpawnRequestStateOffset, state)) {
        note(name + "watch ended, the request state could not be read.");
        end_spawn_watch(PlacedSpawn::Lost);
        return;
    }
    if (state != g_spawn_watch.last_state) {
        note(name + "state " + std::to_string(g_spawn_watch.last_state) + " -> " + std::to_string(state) + " after " +
             std::to_string(elapsed) + " ms.");
        g_spawn_watch.last_state = state;
        g_spawn_watch.in_state = 0;
    }
    if (!spawn_running(state)) {
        note(name + "finished (state 0) after " + std::to_string(elapsed) + " ms.");
        // The handle stays in the request until the next spawn clears it.
        Entity vehicle{};
        const bool read = !g_spawn_watch.placed || mem_read(request + kSpawnRequestVehicleOffset, vehicle);
        end_spawn_watch(read ? PlacedSpawn::Finished : PlacedSpawn::Lost, vehicle);
    } else if (elapsed > 120000) {
        note(name + "still running after 120 s; no longer watched.");
        end_spawn_watch(PlacedSpawn::Lost);
    } else if (g_spawn_watch.placed) {
        if (const auto next = unstick_spawn_state(state, g_spawn_watch.in_state)) {
            unstick_placed_spawn(state, next, name);
            g_spawn_watch.in_state = 0;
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

bool start_placed_spawn(std::uint64_t model, Text& status) {
    if (!model || !vehicle_available()) {
        status = Text::GameCheatUnavailable;
        return false;
    }
    g_placed = {};
    status = run_game_cheat("any vehicle", kPlacementHandler, GameCheatKind::VehicleSpawn, model);
    return g_placed.status == PlacedSpawn::Running;
}

PlacedSpawn poll_placed_spawn(Entity& vehicle) {
    const auto result = g_placed;
    if (result.status != PlacedSpawn::Running) g_placed = {};
    vehicle = result.vehicle;
    return result.status;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    tick_impl();
}

void shutdown() {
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
