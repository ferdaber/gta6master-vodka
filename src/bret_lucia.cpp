#include "bret_lucia.hpp"

#include "bret_script.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "script_call.hpp"
#include "script_patcher.hpp"

#include <Windows.h>

#include <atomic>
#include <string>

namespace bret_lucia {
namespace {

// What the script's own check calls: PLAYER_PED_ID, then the ped's model. Plain getters.
constexpr std::uint64_t kPlayerPedId = 0x6471F11FF69D8A77;
constexpr std::uint64_t kGetModelHandle = 0xC2AFEF69CD5E1C47;  // (ped) -> handle
constexpr std::uint64_t kGetModelHash = 0xE14D40F7F7B2B95D;    // (handle) -> hash
constexpr ULONGLONG kPollMs = 250;

enum class Refresh : std::uint8_t { None, Patched, Original };  // what the code became

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};

// Game-script-thread-only state.
script_patch::Patcher<Patches> g_patcher{"Bret pickup", Carried::BretCodeWritesOff};
ULONGLONG g_last_poll{};
Refresh g_refresh{Refresh::None};
scan_backoff::State g_scan;
const char* g_waiting{};  // the last reason logged for a refresh that waits

constexpr auto kRead = [](std::uintptr_t address, auto& value) noexcept { return game_memory::read(address, value); };

void want_refresh(Refresh refresh) noexcept {
    g_refresh = refresh;
    g_scan = {};
    g_waiting = nullptr;
}

void wait_for(const char* reason) {
    if (reason == g_waiting) return;
    g_waiting = reason;
    g_patcher.note(std::string("the refresh waits: ") + reason + ".");
}

bool playing_lucia() noexcept {
    const auto ped = native_invoker::invoke<native_invoker::Ped>(kPlayerPedId);
    if (!ped.IsValid()) return false;
    const auto model = native_invoker::invoke<native_invoker::scrGuid>(kGetModelHandle, ped);
    return model.IsValid() && native_invoker::invoke<std::uint32_t>(kGetModelHash, model) == kLuciaModel;
}

// Runs the script's own switch handler once, when nothing of it is in progress.
void refresh(std::uintptr_t context, ULONGLONG now) {
    const auto* found = bret_script::find_main(now, g_scan);
    if (!found) {
        if (g_scan.misses >= kMaxMisses) {
            g_patcher.note("nothing to refresh: the script has no live pick-up object.");
            g_refresh = Refresh::None;
        }
        return;
    }
    const bool patched = g_refresh == Refresh::Patched;
    const auto main = *found;
    Main before, after;
    if (!bret_script::read_main(kRead, main.object, before)) {
        bret_script::forget_main();
        return;
    }
    auto step = refresh_step(before, patched);
    // The original check changes nothing for anyone else.
    if (step == Step::Call && !patched && !playing_lucia()) step = Step::None;
    if (step == Step::Call) {
        bool after_read = false, moved = false;
        // Looked at again inside the VM lock, where the GC cannot move the object.
        auto fill = [&](script_call::CallSpec& spec) noexcept {
            if (!bret_script::running()) {
                spec.refusal = "the script is ending";
                return false;
            }
            if (!script_heap::still_there(main.object, main.record) || !bret_script::read_main(kRead, main.object, before)) {
                spec.refusal = "the object moved";
                return false;
            }
            step = refresh_step(before, patched);
            if (step != Step::Call) {
                spec.refusal = "no longer idle";
                return false;
            }
            spec.code_offset = kSwitchHandler;
            spec.program = main.program;
            spec.argc = 1;
            spec.args[0] = main.object;
            return true;
        };
        // The call may have let the GC move the object.
        auto read_after = [&](bool) noexcept {
            moved = !script_heap::still_there(main.object, main.record);
            after_read = !moved && bret_script::read_main(kRead, main.object, after);
        };
        const auto result = script_call::invoke(context, "Bret pickup", fill, read_after);
        if (result == script_call::Result::Refused) return;
        const bool flag = (after.flags & kLuciaFlag) != 0;
        if (result == script_call::Result::Ok && moved)
            g_patcher.note("refreshed; the result can't be read because the object moved.");
        else if (result != script_call::Result::Ok || !after_read || (patched && flag))
            g_patcher.note(std::string("refresh failed (") + script_call::describe(result) +
                           "); the change applies after the next character switch.");
        else
            g_patcher.note(flag ? "refreshed: pick-ups are off while Lucia is played."
                                : "refreshed: pick-ups are on for the current character.");
        g_refresh = Refresh::None;
    } else if (step == Step::None) {
        g_patcher.note("no refresh needed: the script's Lucia flag is already right.");
        g_refresh = Refresh::None;
    } else {
        wait_for(step == Step::Camera    ? "the photo camera is in use"
                 : step == Step::Pending ? "Bret has not paid for the last animal yet"
                                         : "the script tracks as many animals as it can");
    }
}

void restore(ULONGLONG now) {
    const auto runs = [now](std::uintptr_t program) {
        const auto* script = bret_script::locate(now);
        return script && script->program == program;
    };
    if (g_patcher.restore(now, runs)) want_refresh(Refresh::Original);
    else if (!g_patcher.holds_patch()) g_refresh = Refresh::None;
}

void reset() noexcept {
    g_patcher.forget();
    g_last_poll = 0;
    g_refresh = Refresh::None;
}

}  // namespace

bool available() noexcept { return script_call::usable() && script_heap::available(); }

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(value ? "Bret pickup: pickups as Lucia on." : "Bret pickup: pickups as Lucia off.");
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    const bool on = enabled();
    if (!on && !g_patcher.holds_patch() && g_refresh == Refresh::None) {
        if (g_last_poll) reset();
        return;
    }
    const auto now = GetTickCount64();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    if (!on && g_patcher.holds_patch()) restore(now);
    const auto* script = bret_script::locate(now);
    if (!script) {
        // A script that starts again checks the character itself.
        if (on) g_patcher.problem("waiting: Bret's pick-up script is not running (not in story mode yet?).");
        else g_refresh = Refresh::None;
        return;
    }
    if (on) {
        switch (g_patcher.apply(script->program, now)) {
        case script_patch::Patcher<Patches>::Applied::No: return;
        case script_patch::Patcher<Patches>::Applied::Newly: want_refresh(Refresh::Patched); break;
        case script_patch::Patcher<Patches>::Applied::Already: break;
        }
    } else if (g_patcher.holds_patch()) {
        return;
    }
    if (g_refresh != Refresh::None && script_call::usable()) refresh(script->context, now);
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    try {
        const auto now = GetTickCount64();
        if (g_patcher.holds_patch()) {
            g_patcher.retry_now();
            restore(now);
            if (g_patcher.holds_patch())
                g_patcher.note("WARNING: not restored at close; the patches stay until the game reloads its scripts.");
        }
        // One try: if the script is busy now, the next character switch does the same.
        const auto* script = g_refresh == Refresh::Original ? bret_script::locate(now) : nullptr;
        if (script && script_call::usable()) refresh(script->context, now);
    } catch (...) {
    }
    reset();
}

}  // namespace bret_lucia
