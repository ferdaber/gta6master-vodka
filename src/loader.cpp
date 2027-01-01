// gta6master-loader.dll. vodka loads every DLL in its mods folder before the game starts. This one
// waits for the game window, loads the trainer build that the settings name, and swaps it for the
// current build file whenever the ".reload" event is set (tools/loader.ps1). A change here only
// takes effect when the game is restarted, so keep it small, and keep src/ipc.hpp compatible with
// loaders that are already installed.

#include "build_select.hpp"
#include "ipc.hpp"
#include "process_windows.hpp"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

constexpr wchar_t settings_key[] = L"Software\\gta6master";
#if defined(GTA6MASTER_TESTING)
constexpr ULONGLONG min_wait_ms = 500;
constexpr ULONGLONG stable_window_ms = 300;
constexpr DWORD window_poll_ms = 100;
#else
constexpr ULONGLONG min_wait_ms = 15000;     // The game image is mapped by then.
constexpr ULONGLONG stable_window_ms = 3000; // Skips a short-lived startup window.
constexpr DWORD window_poll_ms = 500;
#endif
constexpr DWORD start_timeout_ms = 15000;
// The trainer waits up to 20 s for the game to run its cleanup before it leaves (src/app.cpp).
constexpr ULONGLONG stop_timeout_ms = 30000;

std::wstring environment(const wchar_t* name) {
    std::wstring value(32768, L'\0');
    const DWORD size = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
    value.resize(size < value.size() ? size : 0);
    return value;
}

std::wstring setting(const wchar_t* name) {
    wchar_t value[1024]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, name, RRF_RT_REG_SZ, nullptr, value, &size) !=
        ERROR_SUCCESS) return {};
    return value;
}

// %LOCALAPPDATA%\gta6master\logs\loader-<PID>.log, beside the trainer's own log.
void log(const wchar_t* format, ...) {
    wchar_t text[1600]{};
    va_list arguments;
    va_start(arguments, format);
    _vsnwprintf_s(text, _TRUNCATE, format, arguments);
    va_end(arguments);
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t line[1700]{};
    swprintf_s(line, L"[%04u-%02u-%02u %02u:%02u:%02u.%03u] %ls\r\n", time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond, time.wMilliseconds, text);
    char bytes[sizeof(line) / sizeof(line[0]) * 3]{};
    const int size = WideCharToMultiByte(CP_UTF8, 0, line, -1, bytes, sizeof(bytes), nullptr, nullptr);
    if (size <= 1) return;

    const auto root = environment(L"LOCALAPPDATA") + L"\\gta6master";
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW((root + L"\\logs").c_str(), nullptr);
    const auto path = root + L"\\logs\\loader-" + std::to_wstring(GetCurrentProcessId()) + L".log";
    const HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written{};
    WriteFile(file, bytes, static_cast<DWORD>(size - 1), &written, nullptr);
    CloseHandle(file);
}

// The trainer this loader started, and the named objects it shares with it.
struct Trainer {
    std::wstring build; // The build file.
    std::wstring copy;  // The copy of it that is loaded.
    HANDLE map{}, ready{}, stop{};
    Session* session{};
    bool started{}; // Its menu came up.
    // What each trainer leaves for the next one. close() keeps these.
    LONG carried[carried_slots]{};
    LONG menu_open{};
    LONG last_exit{};

    // It holds the names of a session.
    bool open() const { return session != nullptr; }
    bool running() const { return started && loaded() && session->exit == static_cast<LONG>(Exit::Running); }
    bool loaded() const { return !copy.empty() && GetModuleHandleW(copy.c_str()); }

    // Frees the names for the next trainer. Only once this one has left the process.
    void close() {
        if (session) {
            for (std::size_t i = 0; i < carried_slots; ++i) carried[i] |= session->carried[i];
            menu_open = session->menu_open;
            last_exit = session->exit;
            UnmapViewOfFile(session);
        }
        for (const HANDLE handle : {map, ready, stop}) if (handle) CloseHandle(handle);
        build.clear();
        copy.clear();
        map = ready = stop = nullptr;
        session = nullptr;
        started = false;
    }
};

// Logs a reload that did not happen, and writes the same text to the running trainer's
// Session::message.
void refuse(const Trainer& trainer, const wchar_t* format, ...) {
    wchar_t text[1600]{};
    va_list arguments;
    va_start(arguments, format);
    _vsnwprintf_s(text, _TRUNCATE, format, arguments);
    va_end(arguments);
    log(L"%ls", text);
    if (!trainer.session) return;
    wcsncpy_s(trainer.session->message, text, _TRUNCATE);
    InterlockedIncrement(&trainer.session->message_serial);
}

std::wstring build_time(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    FILETIME local{};
    SYSTEMTIME time{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) ||
        !FileTimeToLocalFileTime(&data.ftLastWriteTime, &local) || !FileTimeToSystemTime(&local, &time)) return L"?";
    wchar_t text[32]{};
    swprintf_s(text, L"%04u-%02u-%02u %02u:%02u:%02u", time.wYear, time.wMonth, time.wDay, time.wHour,
        time.wMinute, time.wSecond);
    return text;
}

// A 64-bit DLL, as far as its headers say. Catches a wrong path and a truncated file.
bool is_trainer_image(const std::wstring& path) {
    const Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!file) return false;
    BYTE bytes[1024]{};
    DWORD read{};
    if (!ReadFile(file.value, bytes, sizeof(bytes), &read, nullptr) || read < sizeof(IMAGE_DOS_HEADER)) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        dos->e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > read) return false;
    if (*reinterpret_cast<const DWORD*>(bytes + dos->e_lfanew) != IMAGE_NT_SIGNATURE) return false;
    const auto* header = reinterpret_cast<const IMAGE_FILE_HEADER*>(bytes + dos->e_lfanew + sizeof(DWORD));
    return header->Machine == IMAGE_FILE_MACHINE_AMD64 && (header->Characteristics & IMAGE_FILE_DLL);
}

// Copies the build beside itself and returns the copy's path, or an empty string. Copies left by
// earlier loads are removed first. The running trainer's copy stays, because it is what comes back
// if the new build does not start.
std::wstring stage(const Trainer& running, const std::wstring& build) {
    const auto folder = build_select::folder_of(build);
    WIN32_FIND_DATAW found{};
    const auto pattern = folder + L"\\" + std::wstring(build_select::copy_prefix) + L"*";
    if (const HANDLE find = FindFirstFileW(pattern.c_str(), &found); find != INVALID_HANDLE_VALUE) {
        do {
            const auto path = folder + L"\\" + found.cFileName;
            if (build_select::is_copy_name(found.cFileName) && path != running.copy) DeleteFileW(path.c_str());
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    const auto copy = folder + L"\\" + build_select::copy_name(GetCurrentProcessId(), GetTickCount64());
    if (!CopyFileW(build.c_str(), copy.c_str(), TRUE)) {
        const auto code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            refuse(running, L"Nothing to load: %ls does not exist. Build it, then reload.", build.c_str());
        else refuse(running, L"Cannot copy %ls (Win32 %lu). If it is being built, reload when the build is done.",
            build.c_str(), code);
        return {};
    }
    if (!is_trainer_image(copy)) {
        DeleteFileW(copy.c_str());
        refuse(running, L"%ls is not a 64-bit DLL.", build.c_str());
        return {};
    }
    return copy;
}

enum class Stop { Stopped, Pinned, TimedOut };

Stop stop(const Trainer& trainer) {
    if (!trainer.loaded()) return Stop::Stopped;
    SetEvent(trainer.stop);
    const auto started = GetTickCount64();
    while (GetTickCount64() - started < stop_timeout_ms) {
        if (!trainer.loaded()) return Stop::Stopped;
        if (trainer.session->exit == static_cast<LONG>(Exit::Pinned)) return Stop::Pinned;
        Sleep(20);
    }
    return Stop::TimedOut;
}

// Loads `copy` and waits for its menu. `trainer` must be closed. On failure nothing stays loaded.
bool start(Trainer& trainer, const std::wstring& build, const std::wstring& copy, HWND game) {
    const auto pid = GetCurrentProcessId();
    bool taken = false;
    trainer.map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, session_bytes,
        ipc_name(pid, L".state").c_str());
    taken |= GetLastError() == ERROR_ALREADY_EXISTS;
    trainer.ready = CreateEventW(nullptr, TRUE, FALSE, ipc_name(pid, L".ready").c_str());
    taken |= GetLastError() == ERROR_ALREADY_EXISTS;
    trainer.stop = CreateEventW(nullptr, TRUE, FALSE, ipc_name(pid, L".stop").c_str());
    taken |= GetLastError() == ERROR_ALREADY_EXISTS;
    if (trainer.map) trainer.session = static_cast<Session*>(MapViewOfFile(trainer.map, FILE_MAP_WRITE, 0, 0, session_bytes));
    if (taken || !trainer.session || !trainer.ready || !trainer.stop) {
        log(taken ? L"Another loader already started a trainer in this game. Close the old gta6master.exe." :
            L"Cannot create the trainer session (Win32 %lu).", GetLastError());
        // close() must not take anything from this view: it is empty or another loader's.
        if (trainer.session) UnmapViewOfFile(trainer.session);
        trainer.session = nullptr;
        trainer.close();
        return false;
    }
    ZeroMemory(trainer.session, session_bytes);
    trainer.session->game_window = reinterpret_cast<ULONG_PTR>(game);
    trainer.session->menu_open = trainer.menu_open;
    for (std::size_t i = 0; i < carried_slots; ++i) trainer.session->carried[i] = trainer.carried[i];
    wcsncpy_s(trainer.session->build_path, build.c_str(), _TRUNCATE);

    // The trainer frees this reference itself when its session ends (FreeLibraryAndExitThread).
    if (!LoadLibraryW(copy.c_str())) {
        log(L"Cannot load %ls (Win32 %lu).", copy.c_str(), GetLastError());
        trainer.close();
        return false;
    }
    trainer.build = build;
    trainer.copy = copy;
    const bool answered = WaitForSingleObject(trainer.ready, start_timeout_ms) == WAIT_OBJECT_0;
    const auto startup = static_cast<Startup>(trainer.session->startup);
    if (answered && startup == Startup::Ready) {
        trainer.started = true;
        return true;
    }
    log(!answered ? L"The build did not start its menu in time." :
        startup == Startup::InvalidWindow ? L"The build did not accept the game window." :
        L"The build could not create its menu renderer.");
    if (stop(trainer) != Stop::Stopped) {
        // Its names stay taken, so nothing else can be loaded.
        log(L"The build that failed to start could not be unloaded. Restart the game.");
        return false;
    }
    trainer.close();
    return false;
}

void reload(Trainer& trainer, HWND& game) {
    const auto pid = GetCurrentProcessId();
    // A trainer build from before the loader, started by vodka from the mods folder.
    if (Handle(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, L".mod").c_str()))) {
        log(L"An older gta6master.dll in vodka's mods folder is already running. Remove it and restart the game.");
        return;
    }
    const auto build = build_select::choose(environment(L"GTA6MASTER_BUILD"), setting(L"Build"), setting(L"BuildRoot"));
    if (build.empty()) {
        refuse(trainer, L"No build is set up. Run tools\\loader.ps1 install in the trainer's checkout.");
        return;
    }
    if (!build_select::is_full_path(build)) {
        refuse(trainer, L"%ls is not a full path. Choose the build with tools\\loader.ps1 use.", build.c_str());
        return;
    }
    const auto copy = stage(trainer, build);
    if (copy.empty()) return;

    const auto stopped = stop(trainer);
    if (stopped != Stop::Stopped) {
        DeleteFileW(copy.c_str());
        refuse(trainer, stopped == Stop::Pinned ?
            L"The running build could not remove its hooks, so it cannot be replaced. Restart the game." :
            L"The running build did not unload in time. Reload again, or restart the game.");
        return;
    }
    const bool had_trainer = trainer.open();
    const bool worked = trainer.started;
    const auto old_build = trainer.build;
    auto old_copy = trainer.copy;
    trainer.close();
    if (!worked && !old_copy.empty()) {
        // A build whose menu never came up is not one to go back to.
        DeleteFileW(old_copy.c_str());
        old_copy.clear();
    }
    if (!IsWindow(game)) game = process_windows::find_window(pid);
    if (had_trainer && trainer.last_exit == static_cast<LONG>(Exit::Unclean))
        log(L"The previous build could not put everything back: the game did not run its cleanup in time. "
            L"Cheats that were on may still be applied until the game is restarted.");

    if (start(trainer, build, copy, game)) {
        log(L"Loaded %ls, built %ls.", build.c_str(), build_time(copy).c_str());
        if (!old_copy.empty()) DeleteFileW(old_copy.c_str());
        return;
    }
    if (trainer.open()) return;
    DeleteFileW(copy.c_str());
    if (old_copy.empty()) return;
    if (start(trainer, old_build, old_copy, game)) {
        refuse(trainer, L"%ls did not start, so the previous build is back.", build.c_str());
    } else if (!trainer.open()) {
        DeleteFileW(old_copy.c_str());
        log(L"The previous build did not come back either. No trainer is running; fix the build and reload.");
    }
}

DWORD WINAPI loader_thread(void*) {
    // vodka owns the reference to this module; the thread must outlive any FreeLibrary.
    HMODULE pinned{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&loader_thread), &pinned);
    const auto pid = GetCurrentProcessId();
    // Never closed: both last as long as the process.
    const HANDLE marker = CreateEventW(nullptr, TRUE, FALSE, ipc_name(pid, L".loader").c_str());
    if (!marker || GetLastError() == ERROR_ALREADY_EXISTS) {
        log(L"Another copy of the loader is already in this process; this one stays idle.");
        return 0;
    }
    const HANDLE reload_requested = CreateEventW(nullptr, FALSE, FALSE, ipc_name(pid, reload_suffix).c_str());
    if (!reload_requested) {
        log(L"Cannot create the reload event (Win32 %lu); the loader stays idle.", GetLastError());
        return 0;
    }
    log(L"Loader started in runner PID %lu. Waiting for the game window.", pid);

    // No time limit: vodka can prepare shaders for an hour without a window, or exit without one.
    const auto started = GetTickCount64();
    HWND game{};
    ULONGLONG seen_since{};
    while (true) {
        const HWND found = process_windows::find_window(pid);
        const auto now = GetTickCount64();
        if (found != game) {
            game = found;
            seen_since = now;
        }
        if (game && now - seen_since >= stable_window_ms && now - started >= min_wait_ms) break;
        Sleep(window_poll_ms);
    }
    // The first load reads the current settings, so an earlier request is already served. Reset
    // before the log line: tools/loader.ps1 waits for an answer to requests made after that line.
    ResetEvent(reload_requested);
    log(L"Game window found.");

    Trainer trainer;
    while (true) {
        reload(trainer, game);
        // tools/loader.ps1 reads the log up to this line.
        if (trainer.running()) log(L"Reload finished: %ls is running.", trainer.build.c_str());
        else log(L"Reload finished: no trainer is running.");
        if (WaitForSingleObject(reload_requested, INFINITE) != WAIT_OBJECT_0) return 0;
        log(L"Reload requested.");
    }
}

} // namespace

BOOL APIENTRY DllMain(HINSTANCE, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        // The thread only runs after DLL_PROCESS_ATTACH returns, outside the loader lock.
        const HANDLE thread = CreateThread(nullptr, 0, loader_thread, nullptr, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
