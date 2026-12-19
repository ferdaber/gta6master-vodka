#include "pad_filter.hpp"

#include "fault_guard.hpp"
#include "logger.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace pad_filter {
namespace {

// Scarlett 1.0.2.1: the function at 0x59258A0 returns the game's IGameInput, creating it on
// first use, and keeps it at 0x9AB15E8 (its `mov rax, [rip + 0x418BD3C]` at 0x59258A5).
constexpr std::uintptr_t kGetGameInput = 0x59258A0;
constexpr std::uintptr_t kGameInputGlobal = 0x9AB15E8;
constexpr std::array<std::uint8_t, 12> kGetGameInputCode{
    0x56, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x05, 0x3C, 0xBD, 0x18, 0x04};

constexpr std::uint32_t kGameInputKindGamepad = 0x40000;
// GameInput v0 tables. The game calls GetCurrentReading at +0x20 with kind 0x40000 and then
// GetGamepadState at +0xB0 of the reading (for example at 0x7A4255).
constexpr std::size_t kGetCurrentReadingSlot = 4;
constexpr std::size_t kReleaseSlot = 2;
constexpr std::size_t kGetGamepadStateSlot = 22;

struct GamepadState {
    std::uint32_t buttons;
    float left_trigger;
    float right_trigger;
    float left_x;
    float left_y;
    float right_x;
    float right_y;
};
static_assert(sizeof(GamepadState) == 28);

using GetGamepadStateFn = bool (*)(void*, GamepadState*);
using GetCurrentReadingFn = long (*)(void*, std::uint32_t, void*, void**);
using ReleaseFn = unsigned long (*)(void*);

enum Mode : int { Pass, Blocked, UntilReleased };

void** g_slot{};
// The table slot points at this stub, never at the DLL: another mod (Kerosene does) may hook the
// same slot after the trainer and call the stub as its "original". On unload the stub's target
// becomes the game's function, so the DLL can always leave. The page is not freed.
struct alignas(16) Stub {
    std::uint8_t code[8];  // jmp [rip + 2]; int3; int3
    void* volatile target;
};
static_assert(offsetof(Stub, target) == 8);
Stub* g_stub{};
std::atomic<GetGamepadStateFn> g_original{};
std::atomic<int> g_mode{Pass};
std::atomic<ULONGLONG> g_release_deadline{};
std::atomic<long> g_in_flight{};
ULONGLONG g_next_probe{};
bool g_gave_up{};
bool g_logged_waiting{};

template <typename T>
bool read(std::uintptr_t address, T& value) noexcept {
    SIZE_T length{};
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        &value, sizeof(value), &length) && length == sizeof(value);
}

bool executable(const void* address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!address || !VirtualQuery(address, &info, sizeof(info)) || info.State != MEM_COMMIT) return false;
    return (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
        PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool write_slot(void** slot, void* value) noexcept {
    DWORD old{};
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored{};
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

std::string hex(std::uintptr_t value) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(value));
    return buffer;
}

// GameInputGamepadButtons to XInput buttons.
constexpr std::pair<std::uint32_t, WORD> kButtonMap[]{
    {0x0001, XINPUT_GAMEPAD_START}, {0x0002, XINPUT_GAMEPAD_BACK},
    {0x0004, XINPUT_GAMEPAD_A}, {0x0008, XINPUT_GAMEPAD_B},
    {0x0010, XINPUT_GAMEPAD_X}, {0x0020, XINPUT_GAMEPAD_Y},
    {0x0040, XINPUT_GAMEPAD_DPAD_UP}, {0x0080, XINPUT_GAMEPAD_DPAD_DOWN},
    {0x0100, XINPUT_GAMEPAD_DPAD_LEFT}, {0x0200, XINPUT_GAMEPAD_DPAD_RIGHT},
    {0x0400, XINPUT_GAMEPAD_LEFT_SHOULDER}, {0x0800, XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {0x1000, XINPUT_GAMEPAD_LEFT_THUMB}, {0x2000, XINPUT_GAMEPAD_RIGHT_THUMB},
};

SHORT to_axis(float value) noexcept {
    if (!(value == value)) return 0;  // NaN
    return static_cast<SHORT>(std::lround(std::clamp(value, -1.0f, 1.0f) * 32767.0f));
}

BYTE to_trigger(float value) noexcept {
    if (!(value == value)) return 0;
    return static_cast<BYTE>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

XINPUT_GAMEPAD to_xinput(const GamepadState& state) noexcept {
    XINPUT_GAMEPAD pad{};
    for (const auto& [from, to] : kButtonMap)
        if (state.buttons & from) pad.wButtons |= to;
    pad.bLeftTrigger = to_trigger(state.left_trigger);
    pad.bRightTrigger = to_trigger(state.right_trigger);
    pad.sThumbLX = to_axis(state.left_x);
    pad.sThumbLY = to_axis(state.left_y);
    pad.sThumbRX = to_axis(state.right_x);
    pad.sThumbRY = to_axis(state.right_y);
    return pad;
}

struct Sample {
    ULONGLONG tick;
    XINPUT_GAMEPAD pad;
};
constexpr std::size_t kSampleCount = 64;
// Buttons are merged over a frame or two (the game may read more than one reading a frame); a
// longer window made a short tap last long enough for a repeat. The pad counts as present while
// the game read it within the last second (it reads irregularly while loading).
constexpr ULONGLONG kSampleWindowMs = 50;
constexpr ULONGLONG kPresentWindowMs = 1000;
SRWLOCK g_samples_lock = SRWLOCK_INIT;
Sample g_samples[kSampleCount]{};
std::size_t g_next_sample{};
std::atomic<bool> g_logged_first_press{};

void record(const GamepadState& state) noexcept {
    const Sample sample{GetTickCount64(), to_xinput(state)};
    AcquireSRWLockExclusive(&g_samples_lock);
    g_samples[g_next_sample] = sample;
    g_next_sample = (g_next_sample + 1) % kSampleCount;
    ReleaseSRWLockExclusive(&g_samples_lock);
    if (sample.pad.wButtons && !g_logged_first_press.exchange(true, std::memory_order_relaxed)) {
        // Off the game thread's hot path only once; the logger is asynchronous.
        gta6master_log::write("Game pad filter: first pad buttons from the game " +
            hex(state.buttons) + " (GameInput), menu controls follow this pad.");
    }
}

bool get_gamepad_state_hook(void* reading, GamepadState* state) {
    g_in_flight.fetch_add(1, std::memory_order_acq_rel);
    const auto original = g_original.load(std::memory_order_acquire);
    bool result = original && original(reading, state);
    if (result && state) record(*state);
    const int mode = g_mode.load(std::memory_order_acquire);
    if (result && state && mode != Pass) {
        if (mode == UntilReleased &&
            (state->buttons == 0 || GetTickCount64() >= g_release_deadline.load(std::memory_order_relaxed))) {
            int expected = UntilReleased;
            g_mode.compare_exchange_strong(expected, Pass, std::memory_order_acq_rel);
        } else {
            *state = GamepadState{};
        }
    }
    g_in_flight.fetch_sub(1, std::memory_order_acq_rel);
    return result;
}

} // namespace

bool installed() noexcept { return g_slot != nullptr; }

bool install(std::uintptr_t image_base) {
    if (g_slot) return true;
    if (g_gave_up || !image_base) return false;
    const auto now = GetTickCount64();
    if (now < g_next_probe) return false;
    g_next_probe = now + 2000;

    std::array<std::uint8_t, kGetGameInputCode.size()> code{};
    if (!read(image_base + kGetGameInput, code) || code != kGetGameInputCode) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: unexpected GameInput code; the game keeps reading the controller while the menu is open.");
        return false;
    }
    std::uintptr_t game_input{};
    if (!read(image_base + kGameInputGlobal, game_input) || !game_input) return false;  // Not created yet.
    std::uintptr_t input_table{};
    GetCurrentReadingFn get_current_reading{};
    if (!read(game_input, input_table) ||
        !read(input_table + kGetCurrentReadingSlot * sizeof(void*), get_current_reading) ||
        !executable(reinterpret_cast<const void*>(get_current_reading))) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: the game's GameInput object is not readable.");
        return false;
    }

    void* reading{};
    long hr{};
    std::uint32_t fault{};
    if (!fault_guard::guarded([&] {
            hr = get_current_reading(reinterpret_cast<void*>(game_input), kGameInputKindGamepad, nullptr, &reading);
        }, &fault)) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: GetCurrentReading faulted (" + hex(fault) + ").");
        return false;
    }
    if (hr < 0 || !reading) {
        if (!g_logged_waiting) {
            g_logged_waiting = true;
            gta6master_log::write("Game pad filter: waiting for the first gamepad reading.");
        }
        return false;
    }

    std::uintptr_t reading_table{};
    GetGamepadStateFn original{};
    ReleaseFn release{};
    const bool readable = read(reinterpret_cast<std::uintptr_t>(reading), reading_table) &&
        read(reading_table + kGetGamepadStateSlot * sizeof(void*), original) &&
        read(reading_table + kReleaseSlot * sizeof(void*), release) &&
        executable(reinterpret_cast<const void*>(original)) && executable(reinterpret_cast<const void*>(release));
    if (release && executable(reinterpret_cast<const void*>(release)))
        fault_guard::guarded([&] { release(reading); });
    if (!readable) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: the gamepad reading table is not readable.");
        return false;
    }

    auto* slot = reinterpret_cast<void**>(reading_table + kGetGamepadStateSlot * sizeof(void*));
    g_original.store(original, std::memory_order_release);
    if (!g_stub) {
        g_stub = static_cast<Stub*>(VirtualAlloc(nullptr, sizeof(Stub), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_stub) {
            g_gave_up = true;
            gta6master_log::write("Game pad filter: could not allocate the hook stub.");
            return false;
        }
        constexpr std::uint8_t code[8]{0xFF, 0x25, 0x02, 0x00, 0x00, 0x00, 0xCC, 0xCC};
        std::memcpy(g_stub->code, code, sizeof(code));
    }
    g_stub->target = reinterpret_cast<void*>(&get_gamepad_state_hook);
    FlushInstructionCache(GetCurrentProcess(), g_stub, sizeof(Stub));
    if (!write_slot(slot, g_stub)) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: could not patch the gamepad reading table.");
        return false;
    }
    g_slot = slot;
    gta6master_log::write("Game pad filter: GameInput gamepad reading table " + hex(reading_table) +
        " hooked; the game reads a neutral pad while the menu has focus.");
    return true;
}

bool latest(XINPUT_GAMEPAD& pad) noexcept {
    pad = XINPUT_GAMEPAD{};
    if (!g_slot) return false;
    const auto now = GetTickCount64();
    bool present = false;
    const auto keep_larger = [](SHORT& merged, SHORT value) {
        if (std::abs(static_cast<int>(value)) > std::abs(static_cast<int>(merged))) merged = value;
    };
    AcquireSRWLockShared(&g_samples_lock);
    for (const auto& sample : g_samples) {
        if (!sample.tick || now - sample.tick > kPresentWindowMs) continue;
        present = true;
        if (now - sample.tick > kSampleWindowMs) continue;
        pad.wButtons |= sample.pad.wButtons;
        pad.bLeftTrigger = std::max(pad.bLeftTrigger, sample.pad.bLeftTrigger);
        pad.bRightTrigger = std::max(pad.bRightTrigger, sample.pad.bRightTrigger);
        keep_larger(pad.sThumbLX, sample.pad.sThumbLX);
        keep_larger(pad.sThumbLY, sample.pad.sThumbLY);
        keep_larger(pad.sThumbRX, sample.pad.sThumbRX);
        keep_larger(pad.sThumbRY, sample.pad.sThumbRY);
    }
    ReleaseSRWLockShared(&g_samples_lock);
    return present;
}

void set_blocked(bool blocked) noexcept {
    if (blocked) {
        g_mode.store(Blocked, std::memory_order_release);
        return;
    }
    if (g_mode.load(std::memory_order_acquire) != Blocked) return;
    g_release_deadline.store(GetTickCount64() + 2000, std::memory_order_relaxed);
    int expected = Blocked;
    g_mode.compare_exchange_strong(expected, UntilReleased, std::memory_order_acq_rel);
}

bool uninstall() {
    g_mode.store(Pass, std::memory_order_release);
    if (!g_slot) return true;
    auto* const original = reinterpret_cast<void*>(g_original.load(std::memory_order_acquire));
    // Whoever still calls the stub (the table, or a mod that hooked after the trainer) now goes
    // straight to the function the trainer found in the slot.
    InterlockedExchangePointer(const_cast<void**>(&g_stub->target), original);
    if (*g_slot == g_stub) {
        if (!write_slot(g_slot, original))
            gta6master_log::write("Game pad filter: the table slot could not be restored; the stub passes calls through.");
    } else {
        gta6master_log::write("Game pad filter: another mod hooked the pad after the trainer; its calls now pass straight to the game.");
    }
    g_slot = nullptr;
    // A game thread may have read the slot just before it was restored.
    for (int i = 0; i < 100 && g_in_flight.load(std::memory_order_acquire) != 0; ++i) Sleep(10);
    Sleep(50);
    gta6master_log::write("Game pad filter: removed.");
    return g_in_flight.load(std::memory_order_acquire) == 0;
}

} // namespace pad_filter
