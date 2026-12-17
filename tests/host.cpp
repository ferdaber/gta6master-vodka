#include <windows.h>
#include <shellapi.h>

#include <string_view>

extern "C" __declspec(dllexport) unsigned char gta6master_memory_fixture[] = {
    0xE2, 0x10, 0x58, 0xD5, 0x49, 0x60, 0xCA, 0x1B,
    0x3E, 0x14, 0xA7, 0x90, 0x56, 0x8F, 0xAB, 0x2D,
    0x11, 0x22, 0x33, 0x44
};

namespace {

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace

// --mod <dll>   load the DLL before the window exists, like vodka's mods folder (repeatable)
// --no-window   exit cleanly without ever opening a window, like vodka's shader preparation
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argument_count{};
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
    bool mods = false;
    bool no_window = false;
    for (int i = 1; arguments && i < argument_count; ++i) {
        const std::wstring_view argument = arguments[i];
        if (argument == L"--no-window") no_window = true;
        if (argument == L"--mod" && i + 1 < argument_count) {
            if (!LoadLibraryW(arguments[++i])) return 2;
            mods = true;
        }
    }
    LocalFree(arguments);
    if (mods) Sleep(1500);
    if (no_window) return 0;
    WNDCLASSW cls{};
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"VictoryGta6masterTestHost";
    if (!RegisterClassW(&cls)) return 1;
    const HWND window = CreateWindowW(cls.lpszClassName, L"Americas | VIctory test host",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 800, 520,
        nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    SetForegroundWindow(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
