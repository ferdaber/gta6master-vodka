#include "i18n.hpp"
#include "hotkeys.hpp"
#include "ipc.hpp"
#include "mods_copy.hpp"
#include "process_windows.hpp"
#include "updater.hpp"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using i18n::Language;
using i18n::Preference;
using i18n::Text;

constexpr int ID_TARGETS = 100;
constexpr int ID_REFRESH = 101;
constexpr int ID_ATTACH = 102;
constexpr int ID_DETACH = 103;
constexpr int ID_STATUS = 104;
constexpr int ID_LOG = 105;
constexpr int ID_QQ_GROUP = 106;
constexpr int ID_LANGUAGE_SYSTEM = 107;
constexpr int ID_AUTO_ATTACH = 110;
constexpr int ID_AUTO_PAUSE = 111;
constexpr int ID_CHECK_UPDATES = 112;
constexpr int ID_AUTO_UPDATE = 113;
constexpr int ID_AUTO_MINIMIZE = 114;
constexpr int ID_MODS_COPY = 115;
// One menu item per i18n::Language, in enum order.
constexpr int ID_LANGUAGE_FIRST = 200;
constexpr int ID_LANGUAGE_LAST = ID_LANGUAGE_FIRST + static_cast<int>(i18n::language_count) - 1;
constexpr UINT TIMER_REFRESH = 1;
constexpr UINT TIMER_HINT = 2;
constexpr UINT hint_duration_ms = 8000;
constexpr UINT WM_OPERATION_COMPLETE = WM_APP + 2;
constexpr UINT WM_SHOW_HINT = WM_APP + 3;
constexpr UINT WM_UPDATE_CHECKED = WM_APP + 4;
constexpr UINT WM_UPDATE_DOWNLOADED = WM_APP + 5;
constexpr UINT WM_TRAY_ICON = WM_APP + 6;
constexpr UINT TRAY_ICON_ID = 1;
constexpr UINT ID_TRAY_SHOW = 300;
constexpr UINT ID_TRAY_CLOSE = 301;

HWND main_window{};
HWND target_list{};
HWND refresh_button{};
HWND attach_button{};
HWND detach_button{};
HWND status_text{};
HWND qq_group_text{};
HWND log_text{};
HWND hint_tooltip{};
std::wstring hint_text;
// An injection succeeded while the loader was in the background: show the hint once it is activated.
bool hint_pending{};
HMENU language_menu{};
HMENU options_menu{};
HFONT ui_font{};
UINT dpi = USER_DEFAULT_SCREEN_DPI;
Preference preference = Preference::System;
Language language = Language::English;
bool busy{};
bool auto_attach_enabled = true;
// GTA6MASTER_NO_AUTO_ATTACH=1 (set by tests/gui_smoke.ps1): never auto-inject in this run, so a test
// never touches a game the user is playing. The saved preference is left as it is.
bool auto_attach_blocked{};
// Read by the DLL each time the trainer opens: press Esc in the game first so it pauses.
bool auto_pause_enabled{};
// Hide the loader in the notification area (system tray) after each successful injection.
bool auto_minimize_enabled = true;
// The window is hidden and only its notification area icon is shown.
bool in_tray{};
// Sent to top-level windows when Explorer restarts; the tray icon must then be added again.
UINT taskbar_created_message{};
HICON tray_icon{};
// Keep a copy of the DLL in vodka's mods folder (src/mods_copy.hpp), updated when the loader starts.
bool mods_copy_enabled{};
std::filesystem::path mods_copy_folder;
// vodka.exe must have been running this long before auto-injection, so the game image is mapped.
constexpr ULONGLONG auto_attach_min_age_ms = 15000;
// Windows already auto-injected (or found loaded). A manual unload is never undone, but a new
// game window in the same process (e.g. after the runner restarts the game) is injected again.
std::map<DWORD, HWND> auto_attach_handled;
// Processes this loader injected successfully. Closing the loader unloads the trainer from them.
std::set<DWORD> injected_pids;
bool attaching{};
std::atomic<bool> closing{};
std::atomic<bool> operation_finished{};
std::thread operation_thread;

struct OperationResult {
    bool attach{};
    bool succeeded{};
    DWORD pid{};
    std::wstring details;
};

// Self-update (src/updater.hpp). One check or download runs at a time on update_thread; the
// results below are written by that thread and read on the UI thread after joining it.
enum class UpdateStage { Idle, Checking, Downloading, Installing };
UpdateStage update_stage = UpdateStage::Idle;
bool update_manual{};
bool auto_update_enabled = true;
std::thread update_thread;
std::optional<updater::Release> update_release;
std::optional<std::filesystem::path> update_package;
std::wstring update_error;

// No inject or unload may start while an update replaces the files.
bool locked() {
    return busy || update_stage == UpdateStage::Downloading || update_stage == UpdateStage::Installing;
}

// What the startup and the mods folder option reported. update_log() keeps these lines in the log box.
std::wstring log_notices;

OperationResult completed_operation;
OperationResult last_operation;
std::mutex operation_mutex;

int scale(int value);

// Starts an inject (attach) or unload on a worker thread; pid 0 means the selected row.
void begin_operation(bool attach, DWORD pid = 0);

const wchar_t* text(Text key) {
    return i18n::wide(language, key);
}

std::wstring pid_message(Text key, DWORD pid) {
    return std::vformat(text(key), std::make_wformat_args(pid));
}

// The trainer's menu key, as saved by the DLL's Settings tab (Insert by default).
std::wstring menu_hotkey_name() {
    DWORD stored{};
    DWORD size = sizeof(stored);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"MenuHotkeyPrimary",
            RRF_RT_REG_DWORD, nullptr, &stored, &size) == ERROR_SUCCESS && stored != hotkeys::kNone) {
        for (std::size_t i = 0; i < std::size(hotkeys::key_options); ++i) {
            if (hotkeys::key_options[i] != stored) continue;
            // Key names are plain ASCII.
            const std::string_view name = hotkeys::key_names[i];
            return std::wstring(name.begin(), name.end());
        }
    }
    return L"Insert";
}

std::wstring injected_hint() {
    const std::wstring key = menu_hotkey_name();
    return std::vformat(text(Text::InjectedHint), std::make_wformat_args(key));
}

void hide_injected_hint() {
    if (!hint_tooltip) return;
    KillTimer(main_window, TIMER_HINT);
    TTTOOLINFOW tool{};
    tool.cbSize = sizeof(tool);
    tool.hwnd = main_window;
    tool.uId = reinterpret_cast<UINT_PTR>(main_window);
    SendMessageW(hint_tooltip, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&tool));
}

// A short balloon under the inject button telling the user which key opens the trainer in game.
void show_injected_hint() {
    if (!IsWindowVisible(main_window) || IsIconic(main_window) || GetForegroundWindow() != main_window) return;
    hint_pending = false;
    TTTOOLINFOW tool{};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_TRACK | TTF_ABSOLUTE | TTF_IDISHWND;
    tool.hwnd = main_window;
    tool.uId = reinterpret_cast<UINT_PTR>(main_window);
    if (!hint_tooltip) {
        hint_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP | TTS_BALLOON, CW_USEDEFAULT, CW_USEDEFAULT,
            CW_USEDEFAULT, CW_USEDEFAULT, main_window, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hint_tooltip) return;
        tool.lpszText = const_cast<wchar_t*>(L"");
        SendMessageW(hint_tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    hide_injected_hint();
    hint_text = injected_hint();
    tool.lpszText = hint_text.data();
    SendMessageW(hint_tooltip, TTM_SETMAXTIPWIDTH, 0, scale(360));
    SendMessageW(hint_tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
    SendMessageW(hint_tooltip, TTM_SETTITLEW, TTI_INFO, reinterpret_cast<LPARAM>(text(Text::InjectedHintTitle)));
    RECT button{};
    GetWindowRect(attach_button, &button);
    SendMessageW(hint_tooltip, TTM_TRACKPOSITION, 0,
        MAKELPARAM((button.left + button.right) / 2, button.bottom));
    SendMessageW(hint_tooltip, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&tool));
    SetTimer(main_window, TIMER_HINT, hint_duration_ms, nullptr);
}

std::wstring module_path() {
    std::wstring path(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (size == 0 || size == path.size()) return {};
    path.resize(size);
    return path;
}

bool gta6master_loaded(DWORD pid) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 8; ++attempt) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (snapshot == INVALID_HANDLE_VALUE) return false;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool loaded = false;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            if (CompareStringOrdinal(entry.szModule, -1, L"gta6master.dll", -1, TRUE) == CSTR_EQUAL) {
                loaded = true;
                break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return loaded;
}

std::wstring decode_output(const std::string& bytes) {
    if (bytes.empty()) return {};
    UINT code_page = CP_UTF8;
    int size = MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, bytes.data(),
        static_cast<int>(bytes.size()), nullptr, 0);
    if (!size) {
        code_page = CP_ACP;
        size = MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    }
    if (!size) return L"(The helper returned text in an unknown encoding.)";
    std::wstring result(size, L'\0');
    MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()),
        result.data(), size);
    return result;
}

bool run_helper(bool attach, DWORD pid, std::wstring& details, DWORD& exit_code) {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE read_pipe{};
    HANDLE write_pipe{};
    if (!CreatePipe(&read_pipe, &write_pipe, &security, 0)) {
        details = L"Cannot create a private helper pipe.";
        return false;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (null_input == INVALID_HANDLE_VALUE) {
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        details = L"Cannot open the null input stream.";
        return false;
    }

    const auto cli = std::filesystem::path(module_path()).parent_path() / L"gta6master-cli.exe";
    std::wstring command = L"\"" + cli.wstring() + L"\" " +
        (attach ? L"attach " : L"detach ") + std::to_wstring(pid);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = null_input;
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(cli.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, cli.parent_path().c_str(), &startup, &process);
    CloseHandle(null_input);
    CloseHandle(write_pipe);
    if (!created) {
        const DWORD error = GetLastError();
        CloseHandle(read_pipe);
        details = L"Cannot start gta6master-cli.exe. Win32 error " + std::to_wstring(error) + L'.';
        return false;
    }

    std::string output;
    char buffer[1024];
    DWORD bytes_read{};
    while (ReadFile(read_pipe, buffer, sizeof(buffer), &bytes_read, nullptr) && bytes_read) {
        if (output.size() < 64000) output.append(buffer, bytes_read);
    }
    CloseHandle(read_pipe);
    WaitForSingleObject(process.hProcess, INFINITE);
    const BOOL has_exit_code = GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    details = decode_output(output);
    return has_exit_code && exit_code == 0;
}

DWORD selected_pid() {
    const int row = ListView_GetNextItem(target_list, -1, LVNI_SELECTED);
    if (row < 0) return 0;
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = row;
    if (!ListView_GetItem(target_list, &item)) return 0;
    return static_cast<DWORD>(item.lParam);
}

void update_selection() {
    const DWORD pid = selected_pid();
    const bool loaded = pid && gta6master_loaded(pid);
    EnableWindow(attach_button, pid && !loaded && !locked());
    // A copy from the game's mods folder stays until the game closes.
    const bool as_mod = loaded && loaded_as_mod(pid);
    EnableWindow(detach_button, pid && loaded && !as_mod && !locked());
    if (locked()) return;
    if (!pid) {
        SetWindowTextW(status_text, text(Text::SelectTarget));
    } else {
        SetWindowTextW(status_text,
            pid_message(as_mod ? Text::SelectedLoadedAsMod :
                loaded ? Text::SelectedLoaded : Text::SelectedNotLoaded, pid).c_str());
    }
}

constexpr wchar_t settings_key[] = L"Software\\gta6master";
constexpr wchar_t auto_attach_value[] = L"AutoAttachVodka";
constexpr wchar_t auto_pause_value[] = L"AutoPauseGame";
constexpr wchar_t auto_minimize_value[] = L"AutoMinimizeLoader";
constexpr wchar_t auto_update_value[] = L"AutoUpdateCheck";
// A release tag that automatic update checks no longer offer (declined, or already installed).
constexpr wchar_t skipped_update_value[] = L"SkippedUpdate";

bool load_flag(const wchar_t* name, bool fallback) {
    DWORD value{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, name, RRF_RT_REG_DWORD,
            nullptr, &value, &size) != ERROR_SUCCESS)
        return fallback;
    return value != 0;
}

void save_flag(const wchar_t* name, bool enabled) {
    const DWORD value = enabled ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, settings_key, name, REG_DWORD, &value, sizeof(value));
}

std::wstring load_string(const wchar_t* name) {
    wchar_t value[64]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return {};
    return value;
}

void save_string(const wchar_t* name, const std::wstring& value) {
    RegSetKeyValueW(HKEY_CURRENT_USER, settings_key, name, REG_SZ, value.c_str(),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

// The mods folder copy: on or off, the mods folder, and the folder of the loader that keeps it. Every
// build shares these settings, so a loader in another folder must leave the copy alone.
constexpr wchar_t mods_copy_value[] = L"ModsCopy";
constexpr wchar_t mods_copy_folder_value[] = L"ModsCopyFolder";
constexpr wchar_t mods_copy_owner_value[] = L"ModsCopyOwner";

std::filesystem::path load_path(const wchar_t* name) {
    std::wstring value(32768, L'\0');
    DWORD size = static_cast<DWORD>(value.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS)
        return {};
    value.resize(wcslen(value.c_str()));
    return value;
}

// Milliseconds since the process started, or 0 when it cannot be read.
ULONGLONG process_age_ms(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    const BOOL ok = GetProcessTimes(process, &created, &exited, &kernel, &user);
    CloseHandle(process);
    if (!ok) return 0;
    FILETIME now_time{};
    GetSystemTimeAsFileTime(&now_time);
    const auto to_u64 = [](FILETIME time) {
        return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    const auto start = to_u64(created);
    const auto now = to_u64(now_time);
    return now > start ? (now - start) / 10000 : 0;
}

// Returns the row to select and inject, or -1.
int find_auto_attach_row(const std::vector<process_windows::Target>& targets,
                         const std::vector<bool>& loaded) {
    for (auto it = auto_attach_handled.begin(); it != auto_attach_handled.end();) {
        const bool alive = std::any_of(targets.begin(), targets.end(),
            [&](const auto& target) { return target.pid == it->first; });
        it = alive ? std::next(it) : auto_attach_handled.erase(it);
    }
    for (std::size_t row = 0; row < targets.size(); ++row) {
        const auto& target = targets[row];
        if (CompareStringOrdinal(target.process_name.c_str(), -1, L"vodka.exe", -1, TRUE) != CSTR_EQUAL)
            continue;
        const auto handled = auto_attach_handled.find(target.pid);
        if (loaded[row]) {
            auto_attach_handled[target.pid] = target.window;
            continue;
        }
        if (handled != auto_attach_handled.end() && handled->second == target.window) continue;
        if (!auto_attach_enabled || process_age_ms(target.pid) < auto_attach_min_age_ms) continue;
        auto_attach_handled[target.pid] = target.window;
        return static_cast<int>(row);
    }
    return -1;
}

void refresh_targets() {
    if (!target_list || busy) return;
    const DWORD previous_pid = selected_pid();
    ListView_DeleteAllItems(target_list);
    const auto targets = process_windows::find_targets();
    std::vector<bool> loaded;
    loaded.reserve(targets.size());
    for (const auto& target : targets) loaded.push_back(gta6master_loaded(target.pid));
    int row = 0;
    int restore_selection = -1;
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto& target = targets[index];
        const auto pid_text = std::to_wstring(target.pid);
        const auto state_text = text(loaded[index] ? Text::Loaded : Text::NotLoaded);
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(pid_text.c_str());
        item.lParam = static_cast<LPARAM>(target.pid);
        if (ListView_InsertItem(target_list, &item) < 0) continue;
        ListView_SetItemText(target_list, row, 1, const_cast<wchar_t*>(target.process_name.c_str()));
        ListView_SetItemText(target_list, row, 2, const_cast<wchar_t*>(target.title.c_str()));
        ListView_SetItemText(target_list, row, 3, const_cast<wchar_t*>(state_text));
        if (target.pid == previous_pid) restore_selection = row;
        ++row;
    }
    const int auto_attach_row = row == static_cast<int>(targets.size()) ?
        find_auto_attach_row(targets, loaded) : -1;
    if (auto_attach_row >= 0) restore_selection = auto_attach_row;
    if (restore_selection < 0 && row > 0) restore_selection = 0;
    if (restore_selection >= 0) {
        ListView_SetItemState(target_list, restore_selection, LVIS_SELECTED | LVIS_FOCUSED,
            LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(target_list, restore_selection, FALSE);
    }
    update_selection();
    if (targets.empty()) SetWindowTextW(status_text, text(Text::NoTargets));
    if (auto_attach_row >= 0) begin_operation(true, targets[auto_attach_row].pid);
}

void begin_operation(bool attach, DWORD pid) {
    if (locked() || operation_thread.joinable()) return;
    if (!pid) pid = selected_pid();
    if (!pid) return;
    busy = true;
    attaching = attach;
    operation_finished.store(false);
    EnableWindow(refresh_button, FALSE);
    EnableWindow(attach_button, FALSE);
    EnableWindow(detach_button, FALSE);
    SetWindowTextW(status_text, text(attach ? Text::Attaching : Text::Detaching));
    operation_thread = std::thread([=] {
        OperationResult result{};
        result.attach = attach;
        result.pid = pid;
        DWORD exit_code{};
        result.succeeded = run_helper(attach, pid, result.details, exit_code);
        {
            std::lock_guard lock(operation_mutex);
            completed_operation = std::move(result);
        }
        operation_finished.store(true);
        if (!closing.load()) PostMessageW(main_window, WM_OPERATION_COMPLETE, 0, 0);
    });
}

// Returns the message of the last operation, without the notices.
std::wstring update_log() {
    const std::wstring notices = log_notices.empty() ? L"" : L"\r\n" + log_notices;
    if (!last_operation.pid) {
        SetWindowTextW(log_text, (text(Text::AttachPrompt) + notices).c_str());
        return {};
    }
    const auto heading = last_operation.attach
        ? (last_operation.succeeded ? Text::AttachSucceeded : Text::AttachFailed)
        : (last_operation.succeeded ? Text::DetachSucceeded : Text::DetachFailed);
    auto message = pid_message(heading, last_operation.pid);
    if (last_operation.attach && last_operation.succeeded) message += L"\r\n" + injected_hint();
    if (!last_operation.details.empty()) message += L"\r\n" + last_operation.details;
    SetWindowTextW(log_text, (message + notices).c_str());
    return message;
}

void track_operation(const OperationResult& result) {
    if (!result.succeeded) return;
    if (result.attach) injected_pids.insert(result.pid);
    else injected_pids.erase(result.pid);
}

// Runs on close, after the window is hidden. Each unload waits for the DLL to confirm (about 5 s at most).
void unload_injected() {
    for (const DWORD pid : injected_pids) {
        if (!gta6master_loaded(pid)) continue;
        std::wstring details;
        DWORD exit_code{};
        run_helper(false, pid, details, exit_code);
    }
    injected_pids.clear();
}

NOTIFYICONDATAW tray_data() {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = main_window;
    data.uID = TRAY_ICON_ID;
    return data;
}

bool add_tray_icon() {
    if (!tray_icon) {
        tray_icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR)); // src/app_icon.rc
    }
    auto data = tray_data();
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = WM_TRAY_ICON;
    data.hIcon = tray_icon;
    GetWindowTextW(main_window, data.szTip, static_cast<int>(std::size(data.szTip)));
    return Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
}

void remove_tray_icon() {
    auto data = tray_data();
    Shell_NotifyIconW(NIM_DELETE, &data);
}

// Brings the loader back from the notification area. Showing it activates it, which shows the
// injected hint if one is pending (WM_ACTIVATE).
void restore_from_tray() {
    if (!in_tray) return;
    in_tray = false;
    remove_tray_icon();
    ShowWindow(main_window, IsIconic(main_window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(main_window);
}

// Right-click menu of the tray icon.
void show_tray_menu() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, text(Text::TrayShowLoader));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_CLOSE, text(Text::TrayCloseLoader));
    SetMenuDefaultItem(menu, ID_TRAY_SHOW, FALSE);
    POINT cursor{};
    GetCursorPos(&cursor);
    // Without this the menu does not close when the user clicks elsewhere.
    SetForegroundWindow(main_window);
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN;
    flags |= GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    const UINT command = static_cast<UINT>(TrackPopupMenu(menu, flags, cursor.x, cursor.y, 0, main_window, nullptr));
    PostMessageW(main_window, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (command == ID_TRAY_SHOW) restore_from_tray();
    else if (command == ID_TRAY_CLOSE) PostMessageW(main_window, WM_CLOSE, 0, 0);
}

// Gets the loader out of the way once the trainer is in the game: hides it in the notification area.
void minimize_after_injection() {
    // A disabled window has an open message box, and hiding would hide that box with it.
    // An update in progress is about to report its result or restart the loader.
    if (!auto_minimize_enabled || locked() || in_tray || !IsWindowEnabled(main_window)) return;
    if (!add_tray_icon()) {
        // No notification area (Explorer not running): minimize to the taskbar instead.
        if (IsIconic(main_window)) return;
        // SW_MINIMIZE hands the focus to the next window. In the background the game usually has it already.
        ShowWindow(main_window, GetForegroundWindow() == main_window ? SW_MINIMIZE : SW_SHOWMINNOACTIVE);
        return;
    }
    hide_injected_hint();
    in_tray = true;
    ShowWindow(main_window, SW_HIDE);
}

void finish_operation() {
    if (!busy || !operation_thread.joinable()) return;
    if (operation_thread.joinable()) operation_thread.join();
    operation_finished.store(false);
    {
        std::lock_guard lock(operation_mutex);
        last_operation = std::move(completed_operation);
    }
    track_operation(last_operation);
    busy = false;
    EnableWindow(refresh_button, TRUE);
    const auto message = update_log();
    refresh_targets();
    SetWindowTextW(status_text, message.c_str());
    hide_injected_hint();
    hint_pending = last_operation.attach && last_operation.succeeded;
    if (!hint_pending) return;
    minimize_after_injection();
    if (in_tray) return; // The hint shows when the loader is brought back from the tray.
    if (GetForegroundWindow() == main_window && !IsIconic(main_window)) {
        show_injected_hint();
    } else {
        // The loader was minimized, or the game is in front: flash the taskbar button
        // until the loader is activated, then show the hint.
        FLASHWINFO flash{sizeof(flash), main_window, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0};
        FlashWindowEx(&flash);
    }
}

int message_box(const std::wstring& body, UINT flags) {
    restore_from_tray(); // A message box owned by a hidden window would be easy to miss.
    if (language == Language::Arabic) flags |= MB_RTLREADING | MB_RIGHT;
    return MessageBoxW(main_window, body.c_str(), text(Text::AppTitle), flags);
}

std::wstring tag_message(Text key, const std::wstring& tag) {
    return std::vformat(text(key), std::make_wformat_args(tag));
}

std::wstring path_message(Text key, const std::filesystem::path& path) {
    const std::wstring name = path.wstring();
    return std::vformat(text(key), std::make_wformat_args(name));
}

void append_log(const std::wstring& line) {
    if (!log_notices.empty()) log_notices += L"\r\n";
    log_notices += line;
    std::wstring log(static_cast<std::size_t>(GetWindowTextLengthW(log_text)) + 1, L'\0');
    log.resize(GetWindowTextW(log_text, log.data(), static_cast<int>(log.size())));
    if (!log.empty()) log += L"\r\n";
    log += line;
    SetWindowTextW(log_text, log.c_str());
    // Setting the text scrolls to the top, so show the new line.
    SendMessageW(log_text, EM_SETSEL, log.size(), static_cast<LPARAM>(log.size()));
    SendMessageW(log_text, EM_SCROLLCARET, 0, 0);
}

// The mods folder of the vodka that is running (the game or its launcher), or empty.
std::optional<std::filesystem::path> running_mods_folder() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return std::nullopt;
    std::optional<std::filesystem::path> folder;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !folder; more = Process32NextW(snapshot, &entry)) {
        if (CompareStringOrdinal(entry.szExeFile, -1, L"vodka.exe", -1, TRUE) != CSTR_EQUAL &&
            CompareStringOrdinal(entry.szExeFile, -1, L"vodka-launcher.exe", -1, TRUE) != CSTR_EQUAL)
            continue;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) continue;
        const std::filesystem::path path = process_windows::process_path(process);
        CloseHandle(process);
        if (!path.empty()) folder = mods_copy::mods_folder(path.parent_path());
    }
    CloseHandle(snapshot);
    return folder;
}

// Asks for vodka's folder. Empty when the user cancels or the folder has no vodka.exe.
std::optional<std::filesystem::path> pick_mods_folder() {
    IFileOpenDialog* dialog{};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return std::nullopt;
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(text(Text::ModsCopyPick));
    std::filesystem::path chosen;
    IShellItem* item{};
    if (SUCCEEDED(dialog->Show(main_window)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR name{};
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            chosen = name;
            CoTaskMemFree(name);
        }
        item->Release();
    }
    dialog->Release();
    if (chosen.empty()) return std::nullopt;
    auto folder = mods_copy::mods_folder(chosen);
    if (!folder) message_box(text(Text::ModsCopyBadFolder), MB_OK | MB_ICONWARNING);
    return folder;
}

void toggle_mods_copy() {
    std::wstring error;
    if (mods_copy_enabled) {
        const bool removed = mods_copy::remove(mods_copy_folder, error);
        if (removed) {
            mods_copy::remove_leftovers(mods_copy_folder);
        } else if (message_box(path_message(Text::ModsCopyFailed, mods_copy_folder) + L"\n\n" + error + L"\n\n" +
                       text(Text::ModsCopyForceOff), MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) {
            return; // Without the question, a vodka folder that was moved or deleted would leave the option stuck on.
        }
        mods_copy_enabled = false;
        save_flag(mods_copy_value, false);
        append_log(path_message(removed ? Text::ModsCopyRemoved : Text::ModsCopyForcedOff, mods_copy_folder));
        return;
    }
    auto folder = running_mods_folder();
    if (!folder) folder = pick_mods_folder();
    if (!folder) return;
    const auto install_dir = std::filesystem::path(module_path()).parent_path();
    const auto result = mods_copy::write(install_dir / L"gta6master.dll", *folder, true, error);
    if (result == mods_copy::Result::Duplicate) {
        message_box(path_message(Text::ModsCopyDuplicate, *folder), MB_OK | MB_ICONWARNING);
        return;
    }
    if (result == mods_copy::Result::Failed) {
        message_box(path_message(Text::ModsCopyFailed, *folder) + L"\n\n" + error, MB_OK | MB_ICONWARNING);
        return;
    }
    mods_copy::remove_leftovers(*folder);
    mods_copy_folder = *folder;
    mods_copy_enabled = true;
    save_string(mods_copy_folder_value, mods_copy_folder.wstring());
    save_string(mods_copy_owner_value, install_dir.wstring());
    save_flag(mods_copy_value, true);
    if (mods_copy::find(mods_copy_folder) == mods_copy::Found::Disabled) {
        append_log(text(Text::ModsCopyDisabled));
        message_box(text(Text::ModsCopyDisabled), MB_OK | MB_ICONINFORMATION);
    } else {
        append_log(path_message(Text::ModsCopyAdded, mods_copy_folder));
    }
}

// At startup, which is also right after an update. Problems only go to the log: they must not get in
// the way of using the loader.
void refresh_mods_copy(const std::filesystem::path& install_dir) {
    if (!mods_copy_enabled) return;
    std::wstring error;
    switch (mods_copy::write(install_dir / L"gta6master.dll", mods_copy_folder, false, error)) {
        case mods_copy::Result::Current: break;
        case mods_copy::Result::Updated:
            append_log(mods_copy::find(mods_copy_folder) == mods_copy::Found::Disabled ? text(Text::ModsCopyDisabled) :
                path_message(Text::ModsCopyUpdated, mods_copy_folder));
            break;
        case mods_copy::Result::Missing:
            mods_copy_enabled = false;
            save_flag(mods_copy_value, false);
            append_log(path_message(Text::ModsCopyMissing, mods_copy_folder));
            break;
        case mods_copy::Result::Duplicate:
            append_log(path_message(Text::ModsCopyDuplicate, mods_copy_folder));
            break;
        case mods_copy::Result::Failed:
            append_log(path_message(Text::ModsCopyFailed, mods_copy_folder) + L"\r\n" + error);
            break;
    }
}

void start_update_check(bool manual) {
    if (update_stage == UpdateStage::Checking) update_manual = update_manual || manual;
    if (update_stage != UpdateStage::Idle || update_thread.joinable()) return;
    update_stage = UpdateStage::Checking;
    update_manual = manual;
    update_release.reset();
    update_error.clear();
    if (manual) SetWindowTextW(status_text, text(Text::UpdateChecking));
    update_thread = std::thread([] {
        std::wstring error;
        update_release = updater::fetch_latest(error);
        update_error = std::move(error);
        if (!closing.load()) PostMessageW(main_window, WM_UPDATE_CHECKED, 0, 0);
    });
}

void update_failed(Text key) {
    update_stage = UpdateStage::Idle;
    update_selection();
    message_box(std::wstring(text(key)) + L"\n\n" + update_error, MB_OK | MB_ICONWARNING);
}

void start_update_download() {
    update_stage = UpdateStage::Downloading;
    update_package.reset();
    update_error.clear();
    update_selection();
    SetWindowTextW(status_text, tag_message(Text::UpdateDownloading, update_release->tag).c_str());
    update_thread = std::thread([release = *update_release] {
        std::wstring error;
        update_package = updater::download(release, error);
        update_error = std::move(error);
        if (!closing.load()) PostMessageW(main_window, WM_UPDATE_DOWNLOADED, 0, 0);
    });
}

void finish_update_check() {
    if (!update_thread.joinable()) return;
    update_thread.join();
    update_stage = UpdateStage::Idle;
    const bool manual = update_manual;
    update_selection();
    if (!update_release) {
        if (manual) update_failed(Text::UpdateCheckFailed);
        return;
    }
    const std::wstring tag = update_release->tag;
    const std::wstring installed = updater::current_version;
    if (!updater::is_newer(tag, installed)) {
        if (manual) message_box(tag_message(Text::UpToDate, installed), MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!manual && load_string(skipped_update_value) == tag) return;
    auto prompt = std::vformat(text(Text::UpdateAvailable), std::make_wformat_args(tag, installed)) + L"\n\n";
    // The release notes are in English; their "What's new" bullets are shown as they are.
    if (!update_release->highlights.empty()) {
        prompt += text(Text::UpdateWhatsNew);
        prompt += L"\n";
        for (const auto& line : update_release->highlights) prompt += L"\u2022 " + line + L"\n";
        prompt += L"\n";
    }
    prompt += text(Text::UpdateAvailableQuestion);
    const int answer = message_box(prompt, MB_YESNO | MB_ICONQUESTION);
    if (closing.load()) return;
    if (answer != IDYES) {
        save_string(skipped_update_value, tag); // Automatic checks stop offering this version.
        return;
    }
    start_update_download();
}

// Unloads the old DLL, swaps the files, starts the new loader and closes this one.
void finish_update_download() {
    if (!update_thread.joinable()) return;
    update_thread.join();
    if (!update_package) {
        update_failed(Text::UpdateFailed);
        return;
    }
    update_stage = UpdateStage::Installing;
    const std::wstring tag = update_release->tag;
    SetWindowTextW(status_text, tag_message(Text::UpdateInstalling, tag).c_str());
    UpdateWindow(main_window);
    hide_injected_hint();
    hint_pending = false;
    if (operation_thread.joinable()) {
        operation_thread.join();
        std::lock_guard lock(operation_mutex);
        track_operation(completed_operation);
        operation_finished.store(false);
        busy = false;
    }
    unload_injected();
    const std::filesystem::path exe = module_path();
    std::wstring error;
    if (!updater::install(*update_package, exe.parent_path(), error)) {
        update_error = error;
        update_failed(Text::UpdateFailed);
        refresh_targets();
        return;
    }
    std::error_code ignored;
    std::filesystem::remove_all(updater::work_directory(), ignored);
    std::wstring command = L"\"" + exe.wstring() + L"\" --updated " + tag;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto folder = exe.parent_path().wstring();
    if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(),
            &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        message_box(tag_message(Text::UpdateRestartFailed, tag), MB_OK | MB_ICONINFORMATION);
    }
    PostMessageW(main_window, WM_CLOSE, 0, 0);
}

void set_menu_label(HMENU menu, UINT item, bool by_position, Text key) {
    MENUITEMINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = MIIM_STRING;
    info.dwTypeData = const_cast<wchar_t*>(text(key));
    SetMenuItemInfoW(menu, item, by_position, &info);
}

// Menu bar positions.
constexpr UINT options_menu_position = 0;
constexpr UINT language_menu_position = 1;

void update_options_menu() {
    CheckMenuItem(options_menu, ID_AUTO_ATTACH, MF_BYCOMMAND | (auto_attach_enabled ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(options_menu, ID_AUTO_PAUSE, MF_BYCOMMAND | (auto_pause_enabled ? MF_CHECKED : MF_UNCHECKED));
    set_menu_label(GetMenu(main_window), options_menu_position, true, Text::OptionsMenu);
    set_menu_label(options_menu, ID_AUTO_ATTACH, false, Text::AutoAttachVodka);
    EnableMenuItem(options_menu, ID_AUTO_ATTACH, MF_BYCOMMAND | (auto_attach_blocked ? MF_GRAYED : MF_ENABLED));
    set_menu_label(options_menu, ID_AUTO_PAUSE, false, Text::AutoPauseGame);
    CheckMenuItem(options_menu, ID_AUTO_MINIMIZE, MF_BYCOMMAND | (auto_minimize_enabled ? MF_CHECKED : MF_UNCHECKED));
    set_menu_label(options_menu, ID_AUTO_MINIMIZE, false, Text::AutoMinimizeLoader);
    CheckMenuItem(options_menu, ID_MODS_COPY, MF_BYCOMMAND | (mods_copy_enabled ? MF_CHECKED : MF_UNCHECKED));
    set_menu_label(options_menu, ID_MODS_COPY, false, Text::ModsCopyOption);
    CheckMenuItem(options_menu, ID_AUTO_UPDATE, MF_BYCOMMAND | (auto_update_enabled ? MF_CHECKED : MF_UNCHECKED));
    set_menu_label(options_menu, ID_AUTO_UPDATE, false, Text::AutoUpdateCheck);
    set_menu_label(options_menu, ID_CHECK_UPDATES, false, Text::CheckUpdatesNow);
    DrawMenuBar(main_window);
}

void update_language_menu() {
    // Positions: 0 System default, 1 separator, 2.. one item per Language. Preference is
    // Language + 1, so the item for a pinned language sits at position preference + 1.
    const UINT last = static_cast<UINT>(i18n::language_count) + 1;
    const UINT checked = preference == Preference::System ? 0 : static_cast<UINT>(preference) + 1;
    CheckMenuRadioItem(language_menu, 0, last, checked, MF_BYPOSITION);
    set_menu_label(GetMenu(main_window), language_menu_position, true, Text::LanguageMenu);
    set_menu_label(language_menu, ID_LANGUAGE_SYSTEM, false, Text::FollowSystem);
    DrawMenuBar(main_window);
}

// Language names are shown in their own language and never translated.
bool append_language_items() {
    for (std::size_t index = 0; index < i18n::language_count; ++index) {
        if (!AppendMenuW(language_menu, MF_STRING, ID_LANGUAGE_FIRST + static_cast<UINT_PTR>(index),
                i18n::native_name(static_cast<Language>(index)))) {
            return false;
        }
    }
    return true;
}

void change_language(Preference selected) {
    if (!i18n::save_preference(selected)) {
        MessageBoxW(main_window, text(Text::LanguageSaveFailed), text(Text::AppTitle), MB_OK | MB_ICONWARNING);
        return;
    }
    preference = selected;
    language = i18n::resolve(preference);
    update_language_menu();
    update_options_menu();
    SetWindowTextW(refresh_button, text(Text::Refresh));
    SetWindowTextW(attach_button, text(Text::Attach));
    SetWindowTextW(detach_button, text(Text::Detach));
    SetWindowTextW(qq_group_text, text(Text::QqGroup));
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT;
    column.pszText = const_cast<wchar_t*>(text(Text::TargetProcess));
    ListView_SetColumn(target_list, 1, &column);
    column.pszText = const_cast<wchar_t*>(text(Text::TargetWindow));
    ListView_SetColumn(target_list, 2, &column);
    column.pszText = const_cast<wchar_t*>(text(Text::TargetState));
    ListView_SetColumn(target_list, 3, &column);
    update_log();
    if (busy) {
        SetWindowTextW(status_text, text(attaching ? Text::Attaching : Text::Detaching));
    } else {
        refresh_targets();
    }
}

// Layout sizes are in 96-DPI units; scale() converts them to pixels for the window's monitor.
int scale(int value) {
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

void layout(int width, int height) {
    const int margin = scale(16);
    const int button_height = scale(34);
    const int row_gap = scale(10);
    const int content_width = std::max(scale(300), width - margin * 2);
    const int list_height = std::max(scale(150), height * 53 / 100);
    MoveWindow(target_list, margin, margin, content_width, list_height, TRUE);
    const int button_y = margin + list_height + row_gap;
    MoveWindow(refresh_button, margin, button_y, scale(110), button_height, TRUE);
    MoveWindow(attach_button, margin + scale(120), button_y, scale(130), button_height, TRUE);
    MoveWindow(detach_button, margin + scale(260), button_y, scale(130), button_height, TRUE);
    MoveWindow(status_text, margin, button_y + button_height + scale(10),
        content_width, scale(26), TRUE);
    MoveWindow(qq_group_text, margin, button_y + button_height + scale(36),
        content_width, scale(22), TRUE);
    const int log_y = button_y + button_height + scale(64);
    MoveWindow(log_text, margin, log_y, content_width,
        std::max(scale(45), height - log_y - margin), TRUE);
}

// The stock DEFAULT_GUI_FONT is fixed at the system DPI from sign-in, so build the message
// font for the window's current DPI instead and swap it into every child control.
void apply_font() {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    HFONT font{};
    if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi)) {
        font = CreateFontIndirectW(&metrics.lfMessageFont);
    }
    if (!font) return;
    for (HWND child : {target_list, refresh_button, attach_button, detach_button,
             status_text, qq_group_text, log_text}) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    if (ui_font) DeleteObject(ui_font);
    ui_font = font;
}

void change_dpi(UINT new_dpi, const RECT& suggested) {
    const UINT old_dpi = dpi;
    dpi = new_dpi;
    apply_font();
    // Keep any column widths the user dragged, just rescaled for the new monitor.
    for (int i = 0; i < 4; ++i) {
        const int width = ListView_GetColumnWidth(target_list, i);
        ListView_SetColumnWidth(target_list, i,
            MulDiv(width, static_cast<int>(new_dpi), static_cast<int>(old_dpi)));
    }
    SetWindowPos(main_window, nullptr, suggested.left, suggested.top,
        suggested.right - suggested.left, suggested.bottom - suggested.top,
        SWP_NOZORDER | SWP_NOACTIVATE);
}

HWND control(DWORD ex_style, const wchar_t* class_name, const wchar_t* text,
             DWORD style, int id) {
    return CreateWindowExW(ex_style, class_name, text, style, 0, 0, 0, 0,
        main_window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE: {
            main_window = window;
            dpi = GetDpiForWindow(window);
            target_list = control(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, ID_TARGETS);
            ListView_SetExtendedListViewStyle(target_list,
                LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
            const wchar_t* headers[]{L"PID", text(Text::TargetProcess), text(Text::TargetWindow), text(Text::TargetState)};
            const int widths[]{90, 180, 390, 110};
            for (int i = 0; i < 4; ++i) {
                LVCOLUMNW column{};
                column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
                column.pszText = const_cast<wchar_t*>(headers[i]);
                column.cx = scale(widths[i]);
                column.iSubItem = i;
                ListView_InsertColumn(target_list, i, &column);
            }
            refresh_button = control(0, L"BUTTON", text(Text::Refresh), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_REFRESH);
            attach_button = control(0, L"BUTTON", text(Text::Attach), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_ATTACH);
            detach_button = control(0, L"BUTTON", text(Text::Detach), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, ID_DETACH);
            status_text = control(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, ID_STATUS);
            qq_group_text = control(0, L"STATIC", text(Text::QqGroup), WS_CHILD | WS_VISIBLE | SS_LEFT, ID_QQ_GROUP);
            log_text = control(WS_EX_CLIENTEDGE, L"EDIT", text(Text::AttachPrompt),
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                ID_LOG);
            apply_font();
            update_language_menu();
            update_options_menu();
            SetTimer(window, TIMER_REFRESH, 2500, nullptr);
            refresh_targets();
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wparam) == WA_INACTIVE) hide_injected_hint();
            else if (hint_pending) PostMessageW(window, WM_SHOW_HINT, 0, 0);
            break;
        case WM_SHOW_HINT:
            if (hint_pending) show_injected_hint();
            return 0;
        case WM_MOVE:
            hide_injected_hint();
            break;
        case WM_SIZE:
            hide_injected_hint();
            if (hint_pending && wparam != SIZE_MINIMIZED) PostMessageW(window, WM_SHOW_HINT, 0, 0);
            if (target_list) layout(LOWORD(lparam), HIWORD(lparam));
            return 0;
        case WM_GETMINMAXINFO: {
            // Can arrive before WM_CREATE, so ask the window for its DPI directly.
            const int window_dpi = static_cast<int>(GetDpiForWindow(window));
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = MulDiv(620, window_dpi, USER_DEFAULT_SCREEN_DPI);
            info->ptMinTrackSize.y = MulDiv(410, window_dpi, USER_DEFAULT_SCREEN_DPI);
            return 0;
        }
        case WM_DPICHANGED:
            if (target_list) change_dpi(HIWORD(wparam), *reinterpret_cast<const RECT*>(lparam));
            return 0;
        case WM_TIMER:
            if (wparam == TIMER_HINT) {
                hide_injected_hint();
            } else if (wparam == TIMER_REFRESH) {
                if (operation_finished.load()) finish_operation();
                else refresh_targets();
            }
            return 0;
        case WM_NOTIFY: {
            const auto* notification = reinterpret_cast<NMHDR*>(lparam);
            if (notification->hwndFrom == target_list &&
                (notification->code == LVN_ITEMCHANGED || notification->code == NM_DBLCLK)) {
                if (notification->code == LVN_ITEMCHANGED) update_selection();
                else if (selected_pid() && !gta6master_loaded(selected_pid())) begin_operation(true);
            }
            return 0;
        }
        case WM_COMMAND:
            if (HIWORD(wparam) == BN_CLICKED) {
                switch (LOWORD(wparam)) {
                    case ID_REFRESH: refresh_targets(); return 0;
                    case ID_ATTACH: begin_operation(true); return 0;
                    case ID_DETACH: begin_operation(false); return 0;
                    case ID_AUTO_ATTACH:
                        if (auto_attach_blocked) return 0;
                        auto_attach_enabled = !auto_attach_enabled;
                        save_flag(auto_attach_value, auto_attach_enabled);
                        update_options_menu();
                        if (auto_attach_enabled) refresh_targets();
                        return 0;
                    case ID_AUTO_PAUSE:
                        auto_pause_enabled = !auto_pause_enabled;
                        save_flag(auto_pause_value, auto_pause_enabled);
                        update_options_menu();
                        return 0;
                    case ID_AUTO_MINIMIZE:
                        auto_minimize_enabled = !auto_minimize_enabled;
                        save_flag(auto_minimize_value, auto_minimize_enabled);
                        update_options_menu();
                        return 0;
                    case ID_MODS_COPY:
                        toggle_mods_copy();
                        update_options_menu();
                        return 0;
                    case ID_AUTO_UPDATE:
                        auto_update_enabled = !auto_update_enabled;
                        save_flag(auto_update_value, auto_update_enabled);
                        update_options_menu();
                        return 0;
                    case ID_CHECK_UPDATES: start_update_check(true); return 0;
                    case ID_LANGUAGE_SYSTEM: change_language(Preference::System); return 0;
                }
                if (LOWORD(wparam) >= ID_LANGUAGE_FIRST && LOWORD(wparam) <= ID_LANGUAGE_LAST) {
                    change_language(i18n::preference_for(static_cast<Language>(LOWORD(wparam) - ID_LANGUAGE_FIRST)));
                    return 0;
                }
            }
            return 0;
        case WM_OPERATION_COMPLETE:
            finish_operation();
            return 0;
        case WM_UPDATE_CHECKED:
            finish_update_check();
            return 0;
        case WM_UPDATE_DOWNLOADED:
            finish_update_download();
            return 0;
        case WM_TRAY_ICON:
            switch (LOWORD(lparam)) {
                case WM_LBUTTONUP:
                case WM_LBUTTONDBLCLK: restore_from_tray(); break;
                case WM_RBUTTONUP:
                case WM_CONTEXTMENU: show_tray_menu(); break;
            }
            return 0;
        case WM_CLOSE:
            closing.store(true);
            if (in_tray) {
                in_tray = false;
                remove_tray_icon();
            }
            KillTimer(window, TIMER_REFRESH);
            hide_injected_hint();
            ShowWindow(window, SW_HIDE);
            if (operation_thread.joinable()) {
                operation_thread.join();
                std::lock_guard lock(operation_mutex);
                track_operation(completed_operation);
            }
            if (update_thread.joinable()) update_thread.join();
            unload_injected();
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            if (in_tray) remove_tray_icon();
            in_tray = false;
            PostQuitMessage(0);
            return 0;
    }
    if (message == taskbar_created_message && taskbar_created_message && in_tray && !add_tray_icon()) {
        // Explorer restarted without a notification area: bring the window back.
        in_tray = false;
        ShowWindow(window, SW_SHOW);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); // The folder picker.

    WNDCLASSW window_class{};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1)); // src/app_icon.rc
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    window_class.lpszClassName = L"gta6master.Loader";
    if (!RegisterClassW(&window_class)) return 1;
    taskbar_created_message = RegisterWindowMessageW(L"TaskbarCreated");

    preference = i18n::load_preference();
    language = i18n::resolve(preference);
    wchar_t no_auto_attach[2]{};
    auto_attach_blocked = GetEnvironmentVariableW(L"GTA6MASTER_NO_AUTO_ATTACH", no_auto_attach, 2) != 0;
    auto_attach_enabled = !auto_attach_blocked && load_flag(auto_attach_value, true);
    auto_pause_enabled = load_flag(auto_pause_value, false);
    auto_minimize_enabled = load_flag(auto_minimize_value, true);
    auto_update_enabled = load_flag(auto_update_value, true);
    const auto install_dir = std::filesystem::path(module_path()).parent_path();
    if (CompareStringOrdinal(load_path(mods_copy_owner_value).c_str(), -1, install_dir.c_str(), -1, TRUE) == CSTR_EQUAL) {
        mods_copy_folder = load_path(mods_copy_folder_value);
        mods_copy_enabled = !mods_copy_folder.empty() && load_flag(mods_copy_value, false);
    }
    // Started by a finished update: gta6master.exe --updated <tag>
    std::wstring updated_to;
    int argument_count{};
    if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count)) {
        for (int i = 1; i + 1 < argument_count; ++i)
            if (std::wstring_view(arguments[i]) == L"--updated") updated_to = arguments[i + 1];
        LocalFree(arguments);
    }
    const HMENU menu_bar = CreateMenu();
    options_menu = CreatePopupMenu();
    language_menu = CreatePopupMenu();
    if (!menu_bar || !options_menu || !language_menu ||
        !AppendMenuW(options_menu, MF_STRING, ID_AUTO_ATTACH, text(Text::AutoAttachVodka)) ||
        !AppendMenuW(options_menu, MF_STRING, ID_AUTO_PAUSE, text(Text::AutoPauseGame)) ||
        !AppendMenuW(options_menu, MF_STRING, ID_AUTO_MINIMIZE, text(Text::AutoMinimizeLoader)) ||
        !AppendMenuW(options_menu, MF_STRING, ID_MODS_COPY, text(Text::ModsCopyOption)) ||
        !AppendMenuW(options_menu, MF_SEPARATOR, 0, nullptr) ||
        !AppendMenuW(options_menu, MF_STRING, ID_AUTO_UPDATE, text(Text::AutoUpdateCheck)) ||
        !AppendMenuW(options_menu, MF_STRING, ID_CHECK_UPDATES, text(Text::CheckUpdatesNow)) ||
        !AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(options_menu), text(Text::OptionsMenu)) ||
        !AppendMenuW(language_menu, MF_STRING, ID_LANGUAGE_SYSTEM, text(Text::FollowSystem)) ||
        !AppendMenuW(language_menu, MF_SEPARATOR, 0, nullptr) ||
        !append_language_items() ||
        !AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(language_menu), text(Text::LanguageMenu))) {
        if (options_menu) DestroyMenu(options_menu);
        if (language_menu) DestroyMenu(language_menu);
        if (menu_bar) DestroyMenu(menu_bar);
        return 1;
    }
    const std::wstring title = std::wstring(text(Text::AppTitle)) + L" " + updater::current_version;
    main_window = CreateWindowExW(0, window_class.lpszClassName,
        title.c_str(), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 820, 580, nullptr, menu_bar, instance, nullptr);
    if (!main_window) {
        DestroyMenu(menu_bar);
        return 1;
    }
    // CreateWindowExW takes the size in physical pixels; scale it to the monitor it opened on.
    const int window_dpi = static_cast<int>(GetDpiForWindow(main_window));
    SetWindowPos(main_window, nullptr, 0, 0,
        MulDiv(820, window_dpi, USER_DEFAULT_SCREEN_DPI), MulDiv(580, window_dpi, USER_DEFAULT_SCREEN_DPI),
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(main_window, show);
    UpdateWindow(main_window);

    if (!updated_to.empty()) {
        // This build reports an older version than the tag it was installed as (a release built
        // without bumping updater::current_version): do not offer that tag again.
        if (updater::is_newer(updated_to, updater::current_version)) save_string(skipped_update_value, updated_to);
        append_log(tag_message(Text::UpdateInstalled, updated_to));
    }
    refresh_mods_copy(install_dir);
    update_options_menu();
    // Backups of the replaced files; the old loader may still be exiting, so retry for a while. A game
    // that still runs a replaced mods folder copy keeps that one until a later start of the loader.
    std::thread([install_dir, folder = mods_copy_folder] {
        for (int attempt = 0; attempt < 30; ++attempt) {
            const bool clean = updater::remove_leftovers(install_dir);
            if ((folder.empty() || mods_copy::remove_leftovers(folder)) && clean) return;
            Sleep(1000);
        }
    }).detach();
    wchar_t no_check[2]{};
    if (auto_update_enabled && !GetEnvironmentVariableW(L"GTA6MASTER_NO_UPDATE_CHECK", no_check, 2))
        start_update_check(false);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // The child controls are gone once the loop ends, so the font is no longer in use.
    if (ui_font) DeleteObject(ui_font);
    return static_cast<int>(message.wParam);
}
