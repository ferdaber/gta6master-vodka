#pragma once

#include <windows.h>
#include <string>

struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE handle = nullptr) : value(handle) {}
    ~Handle() { if (*this) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

inline std::wstring ipc_name(DWORD pid, const wchar_t* suffix) {
    return L"Local\\gta6master.v1." + std::to_wstring(pid) + suffix;
}

// Exists for the life of a runner whose mod loader loaded the trainer (vodka's mods folder)
// instead of gta6master-cli. The loader cannot unload that copy.
inline constexpr wchar_t mod_marker_suffix[] = L".mod";

inline bool loaded_as_mod(DWORD pid) {
    return static_cast<bool>(Handle(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, mod_marker_suffix).c_str())));
}

inline constexpr wchar_t gta6master_window_class[] = L"gta6master.Menu";

enum class Startup : LONG {
    Starting,
    Ready,
    InvalidWindow,
    GraphicsError,
};

struct Session {
    ULONG_PTR game_window;
    volatile LONG startup;
};

struct SessionView {
    Session* data;
    SessionView(HANDLE map, DWORD access)
        : data(static_cast<Session*>(MapViewOfFile(map, access, 0, 0, sizeof(Session)))) {}
    ~SessionView() { if (data) UnmapViewOfFile(data); }
    SessionView(const SessionView&) = delete;
    SessionView& operator=(const SessionView&) = delete;
};
