#include "tool_unlocks.hpp"

#include "cheat_features.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"
#include "script_heap.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>

// See tool_unlocks.hpp. Everything here runs on the game script thread, from tick(). Structure as
// scooter_bros / ride_skip: find objects on the GC heap by type hash (outside the VM lock), then make
// script_calls whose callbacks find them again and check them inside the lock, where the GC cannot move
// them.
//
// Which tools component is the player's: the player's handle comes from the game's own native
// (0x5C09919CEC2DCB5D on the player ped), the heap scan collects every T8361 with that handle
// (de-duplicated by address), and the live one is the one whose S the game's entity registry holds for the
// handle (read through the game's own dictionary lookup). Without that proof nothing is asked or added.
namespace tool_unlocks {
namespace {

using native_invoker::Ped;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;

// Written on the script thread, read by the menu thread.
std::atomic<int> g_owned[kToolCount]{{static_cast<int>(Owned::Unknown)}, {static_cast<int>(Owned::Unknown)},
                                     {static_cast<int>(Owned::Unknown)}};
std::atomic<int> g_give[kToolCount]{{static_cast<int>(Give::Idle)}, {static_cast<int>(Give::Idle)},
                                    {static_cast<int>(Give::Idle)}};
std::atomic<int> g_request{-1};               // the tool the menu asked for, or -1
std::atomic<std::uint64_t> g_asked_ms{};      // when the page last read a status
std::atomic<bool> g_stopping{};

// Script thread only.
std::uint64_t g_last_poll_ms{};
std::string g_last_status_line;

enum class Phase : std::uint8_t { WaitHook, Polling };
struct Poll {
    bool active{};
    Tool tool{Tool::SlimJim};
    Phase phase{Phase::WaitHook};
    bool forced{};  // the tool's unlock is forced through cheat_features::force_unlock
    std::uint32_t hits_before{};
    std::chrono::steady_clock::time_point hook_deadline{};
    std::chrono::steady_clock::time_point next{};
    int done{};
    std::string detail;  // the last look at the heap, for the failure line
} g_poll;

void note(const std::string& line) { gta6master_log::write("Tools: " + line); }

std::string hex(unsigned long long value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", value);
    return text;
}

std::string handle_text(std::int32_t handle) { return hex(static_cast<std::uint32_t>(handle)); }

std::string slot_text(std::uint64_t slot) { return slot == script_call::kNoResult ? "none" : hex(slot); }

void set_owned(Tool tool, Owned owned) noexcept {
    g_owned[static_cast<std::size_t>(tool)].store(static_cast<int>(owned), std::memory_order_release);
}
void set_give(Tool tool, Give give) noexcept {
    g_give[static_cast<std::size_t>(tool)].store(static_cast<int>(give), std::memory_order_release);
}
Give give_of(Tool tool) noexcept {
    return static_cast<Give>(g_give[static_cast<std::size_t>(tool)].load(std::memory_order_acquire));
}
Owned owned_of(Tool tool) noexcept {
    return static_cast<Owned>(g_owned[static_cast<std::size_t>(tool)].load(std::memory_order_acquire));
}

// What the scan of the heap found.
struct Scan {
    std::int32_t player{};  // 0 when the player's handle is unknown: nothing is a candidate then
    CandidateSet candidates;
};

// Called by the heap scan for every T8361 (or other component, see find_player_component) in turn (outside the VM lock). It never takes an object, so the
// whole heap is seen; repeats and stale copies are de-duplicated by address.
bool accept_component(void* user, std::uintptr_t object) noexcept {
    auto& scan = *static_cast<Scan*>(user);
    const auto inspection = inspect(game_memory::Reader{}, object);
    if (is_player(inspection, scan.player)) scan.candidates.add(object, inspection.entity);
    return false;
}

struct RegistryScan {
    std::uint64_t type{};
    struct Item { std::uintptr_t object; std::uint64_t type; } items[RegistryList::kCapacity]{};
    std::size_t count{};
    AddressSet<64> seen;
};

bool accept_registry(void* user, std::uintptr_t object) noexcept {
    auto& scan = *static_cast<RegistryScan*>(user);
    if (scan.seen.insert(object) && scan.count < RegistryList::kCapacity) scan.items[scan.count++] = {object, scan.type};
    return false;
}

// An object's record and program, as script_call wants them, read the way the heap scan does.
bool describe_object(std::uintptr_t object, script_heap::Found& out) noexcept {
    using script_context::read_value;
    const game_memory::Reader reader;
    std::uint64_t header{};
    if ((object & 7u) != 0 || object < 0x10000 || !read_value(reader, object, header)) return false;
    const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
    std::uintptr_t program{};
    if (record < 0x10000 || !read_value(reader, record + script_heap::kTypeRecordProgram, program) || program < 0x10000)
        return false;
    out = {object, record, program};
    return true;
}

enum class PlayerState : std::uint8_t { Ok, NoPed, NoHandle };

struct Player {
    PlayerState state{PlayerState::NoPed};
    std::int32_t handle{};
};

// The player's ped, and the game's handle for it: native 0x5C09919CEC2DCB5D(ped) is what the game's own
// entity lookup uses to key its registry, and S+0 holds the same value.
Player current_player() noexcept {
    Player out;
    const auto ped = native_invoker::invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid()) return out;
    out.handle = native_invoker::invoke<std::int32_t>(kEntityToHandleNative, ped);
    out.state = valid_handle(out.handle) ? PlayerState::Ok : PlayerState::NoHandle;
    return out;
}

// Why nothing can be done, as a literal, or null.
const char* unavailable_reason() noexcept {
    if (g_stopping.load(std::memory_order_acquire)) return "the trainer is shutting down";
    if (!native_invoker::ready()) return "the game is not ready";
    if (!script_call::available()) return "script_call was not found at startup";
    if (script_call::suspect()) return "script_call is latched off after an earlier failure";
    if (!script_heap::available()) return "the script heap was not found at startup";
    return nullptr;
}

std::uintptr_t main_context() {
    return native_invoker::find_script_context_for_programs({kCheatsProgramHash, kGamemodesProgramHash}).context;
}

// One round: f_19ddd9(component, item) on `at`, which must still be a tools component of the entity
// `entity` with handle `handle`. The answer is Unknown unless the call finished and returned 0 or 1.
// `why` gets a line when it did not.
Owned run_has_tool(std::uintptr_t context, const script_heap::Found& at, std::uintptr_t entity, std::int32_t handle,
                   Tool tool, std::string& why) {
    std::uint64_t slot = script_call::kNoResult;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        // Inside the lock: the component is looked at again, where the GC cannot move it.
        if (!script_heap::still_there(at.object, at.record)) {
            spec.refusal = "the tools component moved";
            return false;
        }
        const auto now = inspect(game_memory::Reader{}, at.object);
        if (now.verdict != Verdict::Accepted || now.handle != handle || now.entity != entity) {
            spec.refusal = "the tools component no longer has the same entity";
            return false;
        }
        spec.code_offset = kHasToolFunction;
        spec.program = at.program;
        spec.argc = 2;
        spec.args[0] = at.object;
        spec.args[1] = script_int(info(tool).item);
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    const auto result = script_call::invoke(context, "Tools", fill);
    const Owned owned = decode_owned(result == script_call::Result::Ok, slot);
    if (owned == Owned::Unknown)
        why += " [has-tool on component " + hex(at.object) + ": " + script_call::describe(result) + ", result slot " +
               slot_text(slot) + "]";
    return owned;
}

// Asks one registry for the S of `handle`: f_44e238(dictionary, handle), read-only. True when the call
// finished with a usable answer; `entity` is S, or 0 when the registry has no entry for the handle.
bool run_registry_lookup(std::uintptr_t context, const script_heap::Found& registry, std::int32_t handle,
                         std::uintptr_t& entity) {
    entity = 0;
    std::uint64_t slot = script_call::kNoResult;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        if (!script_heap::still_there(registry.object, registry.record)) {
            spec.refusal = "the registry moved";
            return false;
        }
        std::uintptr_t dictionary{};
        if (!script_context::read_value(game_memory::Reader{}, registry.object + kRegistryDictionary, dictionary) ||
            dictionary < 0x10000 || (dictionary & 7u) != 0) {
            spec.refusal = "the registry has no dictionary";
            return false;
        }
        spec.code_offset = kRegistryGetFunction;
        spec.program = registry.program;
        spec.argc = 2;
        spec.args[0] = dictionary;
        spec.args[1] = script_int(static_cast<std::uint32_t>(handle));
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    const auto result = script_call::invoke(context, "Tools", fill);
    const bool usable = result == script_call::Result::Ok && slot != script_call::kNoResult &&
                        (slot == 0 || (slot >= 0x10000 && (slot & 7u) == 0 && (slot >> 47) == 0));
    if (usable) entity = static_cast<std::uintptr_t>(slot);
    return usable;
}

// What locate() found.
struct Located {
    Selection selection;
    RegistryList registries;
    CandidateSet candidates;
    script_heap::Found target;  // the target candidate's component (Registered)
    std::uintptr_t target_entity{};
    std::int32_t handle{};
};

// Finds the player's candidate components and the registries' answers, and picks the target. Allocates
// (heap scans) and makes the registry reads: never inside the VM lock. Logs nothing.
Basis locate(std::uintptr_t context, const Player& player, Located& out,
             std::uint64_t component_type = kComponentTypeHash) {
    out = {};
    out.handle = player.handle;
    Scan scan;
    scan.player = player.handle;
    script_heap::Found unused;
    (void)script_heap::find_matching({component_type, kSharedProgramHash}, accept_component, &scan, unused);
    out.candidates = scan.candidates;

    // The registries are only worth their calls when there is something to choose from.
    if (scan.candidates.count > 0) {
        RegistryScan found;
        found.type = kRegistryTypeHash;
        (void)script_heap::find_matching({kRegistryTypeHash, kSharedProgramHash}, accept_registry, &found, unused);
        found.type = kRegistrySubTypeHash;
        (void)script_heap::find_matching({kRegistrySubTypeHash, kSharedProgramHash}, accept_registry, &found, unused);
        for (std::size_t i = 0; i < found.count; ++i) {
            script_heap::Found registry;
            RegistryEntry entry{found.items[i].object, found.items[i].type, 0};
            if (describe_object(entry.registry, registry)) {
                ++out.registries.asked;
                std::uintptr_t entity{};
                if (run_registry_lookup(context, registry, player.handle, entity)) {
                    ++out.registries.answered;
                    entry.entity = entity;
                }
            }
            out.registries.add(entry);
            if (script_call::suspect()) break;
        }
    }

    out.selection = select(scan.candidates, out.registries);
    if (out.selection.basis == Basis::Registered) {
        const auto& chosen = scan.candidates.items[out.selection.target];
        if (describe_object(chosen.component, out.target)) out.target_entity = chosen.entity;
        else out.selection.basis = Basis::Ambiguous;
    }
    return out.selection.basis;
}

// The counts for the start line.
std::string counts(const Located& at) {
    return std::to_string(at.registries.count) + " registr" + (at.registries.count == 1 ? "y" : "ies") + ", " +
           std::to_string(at.candidates.count) + " candidate(s), " + std::to_string(at.selection.held_count) + " held";
}

// Everything needed to see why a look at the heap failed.
std::string detail(const Located& at) {
    std::string out = "handle " + handle_text(at.handle) + ", " + std::to_string(at.registries.asked) + " of " +
        std::to_string(at.registries.count) + " registries asked, " + std::to_string(at.registries.answered) +
        " answered, " + std::to_string(at.candidates.count) + " candidate(s) (" +
        std::to_string(at.candidates.duplicates) + " repeats, " + std::to_string(at.candidates.dropped) +
        " dropped), " + std::to_string(at.selection.held_count) + " held; basis: " + describe(at.selection.basis) + ".";
    for (std::size_t i = 0; i < at.registries.count; ++i)
        out += " [registry " + hex(at.registries.items[i].registry) + " -> " + hex(at.registries.items[i].entity) + "]";
    for (std::size_t i = 0; i < at.candidates.count; ++i)
        out += " [component " + hex(at.candidates.items[i].component) + ", entity " + hex(at.candidates.items[i].entity) +
               (at.selection.held[i] ? ", held]" : "]");
    return out;
}

// The game's answer for the player: has-tool on every registry-held candidate, which must agree. Anything
// else is Unknown, with `why` saying what stopped it.
Owned ask_tool(std::uintptr_t context, const Located& at, Tool tool, std::string& why) {
    if (!may_give(at.selection.basis)) {
        why += std::string(" [") + describe(at.selection.basis) + "]";
        return Owned::Unknown;
    }
    if (at.candidates.dropped != 0) {
        why += " [more candidates than fit]";
        return Owned::Unknown;
    }
    Owned results[CandidateSet::kCapacity]{};
    for (std::size_t i = 0; i < at.candidates.count && !script_call::suspect(); ++i) {
        if (!at.selection.held[i]) continue;
        script_heap::Found found;
        if (!describe_object(at.candidates.items[i].component, found)) {
            why += " [component " + hex(at.candidates.items[i].component) + " unreadable]";
            continue;
        }
        results[i] = run_has_tool(context, found, at.candidates.items[i].entity, at.handle, tool, why);
    }
    return combine(at.selection, results, at.candidates.count);
}

// The restore routine: f_5ca918(0, entity) once, with the entity object S of the target component. It
// returns nothing; whether the award went through is only read from has-tool afterwards.
script_call::Result run_restore(std::uintptr_t context, const Located& at) {
    const auto& component = at.target;
    const auto entity = at.target_entity;
    const auto handle = at.handle;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        if (!script_heap::still_there(component.object, component.record)) {
            spec.refusal = "the tools component moved";
            return false;
        }
        const auto now = inspect(game_memory::Reader{}, component.object);
        if (now.verdict != Verdict::Accepted || now.handle != handle || now.entity != entity) {
            spec.refusal = "the tools component no longer has the same entity";
            return false;
        }
        spec.code_offset = kRestoreFunction;
        spec.program = component.program;
        spec.argc = 2;
        spec.args[0] = 0;
        spec.args[1] = entity;
        return true;
    };
    return script_call::invoke(context, "Tools", fill);
}

// Direct award: f_79dee8(M, request, 1, awards, 0, 0, 3, 0, 0, 0) on program 08d17348, M the entity's
// request manager (S+40). The result (a task, or the game's "nothing done" constant) only goes to the log.
script_call::Result run_award(std::uintptr_t context, const Located& at, Tool tool, std::uint64_t& slot) {
    const auto& component = at.target;
    const auto entity = at.target_entity;
    const auto handle = at.handle;
    const auto request = info(tool).request;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        if (!script_heap::still_there(component.object, component.record)) {
            spec.refusal = "the tools component moved";
            return false;
        }
        const auto now = inspect(game_memory::Reader{}, component.object);
        if (now.verdict != Verdict::Accepted || now.handle != handle || now.entity != entity) {
            spec.refusal = "the tools component no longer has the same entity";
            return false;
        }
        std::uintptr_t manager{};
        if (!request_manager_of(game_memory::Reader{}, entity, manager)) {
            spec.refusal = "the entity's request manager is not a T11073 owned by it";
            return false;
        }
        spec.code_offset = kAwardFunction;
        spec.program = component.program;
        spec.argc = 10;
        const std::uint64_t args[10] = {manager, script_int(request), 1, script_int(kAwardsSourceHash), 0, 0, 3, 0, 0, 0};
        for (std::size_t i = 0; i < 10; ++i) spec.args[i] = args[i];
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    return script_call::invoke(context, "Tools", fill);
}

// Ends the give in progress: clears the forced unlock in every outcome, records the state for the page and
// asks for a fresh status check.
void finish(Tool tool, Give state, const std::string& line) {
    note("give " + std::string(info(tool).name) + ": " + line);
    if (g_poll.forced) cheat_features::force_unlock(0);
    g_poll = Poll{};
    set_give(tool, state);
    g_last_poll_ms = 0;
}

// The call round: looks at the heap again (nothing between rounds is trusted to stay put), then runs the
// restore routine or the award once on the registry-held target and starts the polling.
void call_round(std::uintptr_t context) {
    const Tool tool = g_poll.tool;
    const auto& tool_info = info(tool);
    const Player player = current_player();
    if (player.state != PlayerState::Ok) {
        finish(tool, Give::Failed, "failed: the player's handle is not available.");
        return;
    }
    Located at;
    if (!may_give(locate(context, player, at))) {
        finish(tool, Give::Failed, "failed: no registry-held tools component on the second look. " + detail(at));
        return;
    }
    script_call::Result result;
    std::string line;
    if (tool_info.route == Route::Award) {
        std::uint64_t slot = script_call::kNoResult;
        result = run_award(context, at, tool, slot);
        line = std::string("f_79dee8 ") + script_call::describe(result) + ", result slot " + slot_text(slot);
    } else {
        result = run_restore(context, at);
        line = std::string("f_5ca918 ") + script_call::describe(result) + ", unlock answered " +
               std::to_string(cheat_features::forced_unlock_hits() - g_poll.hits_before) + " time(s)";
    }
    note("give " + std::string(tool_info.name) + ": " + line + (script_call::suspect() ? " (script_call is now latched off)" : ""));
    if (result != script_call::Result::Ok) {
        finish(tool, Give::Failed, "failed: the call did not finish. " + detail(at));
        return;
    }
    g_poll.phase = Phase::Polling;
    g_poll.done = 0;
    g_poll.detail = detail(at);
    g_poll.next = std::chrono::steady_clock::now() + std::chrono::seconds(1);
}

// Runs once for a queued give: checks, then the forced unlock and the first call round.
void start_give(Tool tool) {
    const auto& tool_info = info(tool);
    const std::string name = tool_info.name;
    auto fail = [&](const std::string& why) {
        note("give " + name + ": failed: " + why);
        set_give(tool, Give::Failed);
    };
    if (const char* why = unavailable_reason()) return fail(std::string(why) + ".");
    const auto context = main_context();
    if (!context) return fail("no running script context that runs both c3607fd5 and 17ca1d94.");
    const Player player = current_player();
    if (player.state != PlayerState::Ok) return fail("the player's handle is not available.");
    Located at;
    if (!may_give(locate(context, player, at))) return fail("no registry-held tools component. " + detail(at));

    std::string why;
    const Owned before = ask_tool(context, at, tool, why);
    set_owned(tool, before);
    switch (decide_give(before)) {
    case GiveStep::Stop:
        return fail("could not tell whether it is already owned." + why + " " + detail(at));
    case GiveStep::AlreadyOwned:
        note("give " + name + ": already owned, nothing to do.");
        set_give(tool, Give::Idle);
        return;
    case GiveStep::Add:
        break;
    }

    // A forced unlock only works when the unlock table has an entry for it: otherwise the script native
    // answers "no" before it reaches the hook.
    if (tool_info.needs_entry) {
        const auto entry = cheat_features::read_unlock_entry(tool_info.unlock);
        if (!entry.readable) return fail("the unlock table could not be read.");
        if (!entry.registered) return fail("its unlock " + hex(tool_info.unlock) + " is not registered in this save.");
    }

    g_poll = Poll{};
    g_poll.active = true;
    g_poll.tool = tool;
    g_poll.hits_before = cheat_features::forced_unlock_hits();
    if (tool_info.route == Route::Restore) {
        if (!cheat_features::force_unlock(tool_info.unlock)) {
            g_poll = Poll{};
            return fail("the unlock override could not be switched on.");
        }
        g_poll.forced = true;
    }
    note("give " + name + ": route " + (tool_info.route == Route::Award ? "award" : "restore") + ", handle " +
         handle_text(at.handle) + ", " + counts(at) + ".");
    if (tool_info.route == Route::Award || cheat_features::unlock_hook_installed()) {
        call_round(context);
        return;
    }
    g_poll.phase = Phase::WaitHook;  // the menu thread installs the hook
    g_poll.hook_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
}

// The give in progress, once per tick: waits for the hook, then checks once a second.
void advance_give() {
    const Tool tool = g_poll.tool;
    const char* why = unavailable_reason();
    const auto context = why ? 0 : main_context();
    if (why || !context) {
        finish(tool, Give::Failed, std::string("failed: ") + (why ? why : "no script context") + ".");
        return;
    }
    if (g_poll.phase == Phase::WaitHook) {
        if (cheat_features::unlock_hook_installed()) call_round(context);
        else if (std::chrono::steady_clock::now() >= g_poll.hook_deadline)
            finish(tool, Give::Failed, "failed: the unlock hook was not installed within 3 s; nothing was done.");
        return;
    }
    if (std::chrono::steady_clock::now() < g_poll.next) return;
    ++g_poll.done;
    g_poll.next = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    const Player player = current_player();
    Owned now = Owned::Unknown;
    std::string note_why;
    if (player.state == PlayerState::Ok) {
        Located at;
        locate(context, player, at);
        g_poll.detail = detail(at);
        now = ask_tool(context, at, tool, note_why);
    } else {
        g_poll.detail = "the player's handle is not available.";
    }
    set_owned(tool, now);
    const std::string polls = std::to_string(g_poll.done) + " poll(s)";
    switch (poll_step(g_poll.done, now)) {
    case PollStep::Continue: break;
    case PollStep::Added:
        finish(tool, Give::Added, "added after " + polls + ".");
        break;
    case PollStep::NotAdded:
        finish(tool, Give::Failed, "not added: has-tool still says no after " + polls + ". " + g_poll.detail);
        break;
    case PollStep::GiveUp:
        finish(tool, Give::Failed, "failed: no definite answer after " + polls + "." + note_why + " " + g_poll.detail);
        break;
    }
}

// Refreshes what the page shows: one look at the heap, then has-tool for each tool. Logs only when the
// answers change.
void poll_status() {
    Owned results[kToolCount]{};
    std::string reason;
    if (const char* why = unavailable_reason()) {
        reason = why;
    } else if (const auto context = main_context(); !context) {
        reason = "no running script context that runs both c3607fd5 and 17ca1d94";
    } else {
        const Player player = current_player();
        if (player.state != PlayerState::Ok) {
            reason = "the player is not available";
        } else {
            Located at;
            locate(context, player, at);
            if (!may_give(at.selection.basis)) {
                reason = std::string("no registry-held tools component (") + describe(at.selection.basis) + ")";
            } else {
                for (std::size_t i = 0; i < kToolCount && !script_call::suspect(); ++i) {
                    std::string unused;
                    results[i] = ask_tool(context, at, static_cast<Tool>(i), unused);
                }
            }
        }
    }
    std::string line = "status:";
    for (std::size_t i = 0; i < kToolCount; ++i) {
        const auto tool = static_cast<Tool>(i);
        set_owned(tool, results[i]);
        if (results[i] != Owned::Yes && give_of(tool) == Give::Added) set_give(tool, Give::Idle);
        line += std::string(i ? "," : "") + " " + info(tool).name + " " + describe(results[i]);
    }
    if (!reason.empty()) line += " (" + reason + ")";
    if (line != g_last_status_line) {
        g_last_status_line = line;
        note(line);
    }
}

}  // namespace

bool find_player_component(std::uint64_t type_hash, PlayerComponent& out, std::string& why) {
    out = {};
    if (const char* reason = unavailable_reason()) { why = reason; return false; }
    const auto context = main_context();
    if (!context) { why = "no running script context that runs both c3607fd5 and 17ca1d94"; return false; }
    const Player player = current_player();
    if (player.state != PlayerState::Ok) { why = "the player's handle is not available"; return false; }
    Located at;
    if (!may_give(locate(context, player, at, type_hash)) || at.candidates.dropped != 0) {
        why = "no registry-held component. " + detail(at);
        return false;
    }
    out = {at.target, at.target_entity, at.handle, context};
    return true;
}

const char* component_refusal(const PlayerComponent& component) noexcept {
    if (!script_heap::still_there(component.at.object, component.at.record)) return "the component moved";
    const auto now = inspect(game_memory::Reader{}, component.at.object);
    if (now.verdict != Verdict::Accepted || now.handle != component.handle || now.entity != component.entity)
        return "the component no longer has the same entity";
    return nullptr;
}

Display status(Tool tool) noexcept {
    g_asked_ms.store(GetTickCount64(), std::memory_order_release);
    return display(owned_of(tool), give_of(tool));
}

bool busy() noexcept {
    if (g_request.load(std::memory_order_acquire) >= 0) return true;
    for (std::size_t i = 0; i < kToolCount; ++i)
        if (give_of(static_cast<Tool>(i)) == Give::Running) return true;
    return false;
}

bool available() noexcept {
    return script_call::usable() && script_heap::available() && native_invoker::find_handler(kGetPlayerPed) != nullptr &&
           native_invoker::find_handler(kEntityToHandleNative) != nullptr && cheat_features::available();
}

bool request_give(Tool tool) {
    if (!available() || busy() || g_stopping.load(std::memory_order_acquire)) return false;
    set_give(tool, Give::Running);
    g_request.store(static_cast<int>(tool), std::memory_order_release);
    return true;
}

void tick() noexcept {
    if (g_stopping.load(std::memory_order_acquire)) return;
    try {
        if (g_poll.active) {
            advance_give();
            return;
        }
        const int request = g_request.exchange(-1, std::memory_order_acq_rel);
        if (request >= 0 && request < static_cast<int>(kToolCount)) {
            start_give(static_cast<Tool>(request));
            return;
        }
        const std::uint64_t now = GetTickCount64();
        if (status_poll_due(now, g_asked_ms.load(std::memory_order_acquire), g_last_poll_ms)) {
            g_last_poll_ms = now;
            poll_status();
        }
    } catch (...) {
        // A failed allocation must not take the game thread down; the give or check is simply dropped.
        if (g_poll.forced) cheat_features::force_unlock(0);
        g_poll = Poll{};
        for (std::size_t i = 0; i < kToolCount; ++i)
            if (give_of(static_cast<Tool>(i)) == Give::Running) set_give(static_cast<Tool>(i), Give::Failed);
    }
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    if (g_poll.forced) cheat_features::force_unlock(0);
    g_poll = Poll{};
    g_request.store(-1, std::memory_order_release);
    for (std::size_t i = 0; i < kToolCount; ++i) {
        set_owned(static_cast<Tool>(i), Owned::Unknown);
        set_give(static_cast<Tool>(i), Give::Idle);
    }
}

}  // namespace tool_unlocks
