#pragma once

#include <windows.h>
#include <cstddef>
#include <string>

// What the loader (gta6master-loader.dll, src/loader.cpp) and the trainer it loads share. The
// loader only changes with a game restart, so a trainer build must keep working with an older
// loader: add fields to Session at the end, and never change the meaning of an existing one. The
// mapping is session_bytes large and zero-filled, so a field the loader does not know reads as 0.

struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE handle = nullptr) : value(handle) {}
    ~Handle() { if (*this) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

// Named objects of one game process: ".state" (a file mapping holding Session), ".ready" and
// ".stop" belong to the loaded trainer; ".loader" and ".reload" to the loader.
inline std::wstring ipc_name(DWORD pid, const wchar_t* suffix) {
    return L"Local\\gta6master.v1." + std::to_wstring(pid) + suffix;
}

// Set it to make the loader swap the running trainer for the build the settings name.
inline constexpr wchar_t reload_suffix[] = L".reload";

inline constexpr wchar_t gta6master_window_class[] = L"gta6master.Menu";

enum class Startup : LONG {
    Starting,
    Ready,
    InvalidWindow,
    GraphicsError,
};

enum class Exit : LONG {
    Running,
    Unloading, // Everything was put back; the module is about to leave the process.
    Pinned,    // A hook could not be removed, so the module stays until the game closes.
    // The module is about to leave the process, but the game did not run the cleanup in time, so
    // temporary cheats may still be applied.
    Unclean,
};

inline constexpr std::size_t carried_slots = 16;

struct Session {
    ULONG_PTR game_window;
    volatile LONG startup;
    volatile LONG exit;
    // The trainer writes 1 here when it stops with its menu open. The loader hands the value to
    // the next build, which then opens its menu at once.
    volatile LONG menu_open;
    // When a reload leaves this trainer running, the loader writes why to `message` and then
    // counts up `message_serial`.
    volatile LONG message_serial;
    wchar_t message[256];
    // The loader writes the build file this trainer is a copy of.
    wchar_t build_path[520];
    // Facts about the game process that must outlive a trainer build. The loader copies them from
    // each trainer to the next without reading them; the trainer gives each slot its meaning.
    volatile LONG carried[carried_slots];
};

// The loader creates the mapping this large and zero-filled, so a trainer build can add fields at
// the end of Session. A field the running loader does not know reads as 0, so 0 must mean "not
// provided".
inline constexpr DWORD session_bytes = 0x10000;
static_assert(sizeof(Session) <= session_bytes);

// Slots of Session::carried.
enum class Carried : std::size_t {
    ScriptCallSuspect,     // A script call faulted or could not be cleaned up: script_call stays off.
    PersonSpawnFaulted,    // Creating or deleting a Ped faulted: person spawning stays off.
    PaySprayUnlockFaulted, // Unlocking a Pay 'n' Spray job faulted: no further unlock calls.
    CheatCodeWritesOff,    // The built-in cheats could not restore a page protection: no more writes.
    ScooterCodeWritesOff,  // The same for Scooter delivery.
    GroupListFaulted,      // Reading a ped's companions faulted (Drunk): never asked again.
    BankFaulted,           // The game's bank transaction code faulted (BuckMe): no further calls.
    BretCooldownFaulted,   // A Native of No Bret pickup cooldown faulted: the option stays off.
    BretPaymentOff,        // Bret's early payment failed halfway: he pays when you walk away.
    BretCodeWritesOff,     // The same as CheatCodeWritesOff for Bret pickups as Lucia.
    TeleportSceneFaulted,  // Starting a scene load before a teleport faulted: teleports only wait for the ground.
    Count,
};
static_assert(static_cast<std::size_t>(Carried::Count) <= carried_slots);

struct SessionView {
    Session* data;
    SessionView(HANDLE map, DWORD access)
        : data(static_cast<Session*>(MapViewOfFile(map, access, 0, 0, sizeof(Session)))) {}
    ~SessionView() { if (data) UnmapViewOfFile(data); }
    SessionView(const SessionView&) = delete;
    SessionView& operator=(const SessionView&) = delete;
};
