#pragma once

#include <windows.h>

// Whether a key is held right now, like GetAsyncKeyState(vk) & 0x8000.
//
// Other mods hook user32!GetAsyncKeyState inside the runner: Kerosene's ViceHook.dll returns 0
// for every key for 500 ms after any pad input, so with a controller connected (its sticks are
// never perfectly still) the menu hotkeys never reached the trainer. win32u!NtUserGetAsyncKeyState
// is the system call user32 forwards to, below such hooks. Falls back to user32 where win32u
// does not export it.
inline bool key_down(int vk) noexcept {
    using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);
    static const GetAsyncKeyStateFn get = [] {
        if (const HMODULE win32u = GetModuleHandleW(L"win32u.dll")) {
            if (const auto address = GetProcAddress(win32u, "NtUserGetAsyncKeyState"))
                return reinterpret_cast<GetAsyncKeyStateFn>(reinterpret_cast<void*>(address));
        }
        return &GetAsyncKeyState;
    }();
    return (get(vk) & 0x8000) != 0;
}
