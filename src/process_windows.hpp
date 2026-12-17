#pragma once

#include <windows.h>
#include <filesystem>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace process_windows {

struct Target {
    DWORD pid{};
    HWND window{};
    std::wstring path;
    std::wstring process_name;
    std::wstring title;
    LONG64 area{};
};

inline bool has_americas_title(const std::wstring& title) noexcept {
    constexpr std::wstring_view preferred = L"Americas";
    if (title.size() < preferred.size()) return false;
    for (std::size_t offset = 0; offset <= title.size() - preferred.size(); ++offset) {
        if (CompareStringOrdinal(title.data() + offset, static_cast<int>(preferred.size()),
                preferred.data(), static_cast<int>(preferred.size()), TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}

// Known runner executables: vodka (larp) and VIctory.
inline bool is_known_runner(const std::wstring& process_name) noexcept {
    for (const wchar_t* name : {L"vodka.exe", L"larp.exe", L"victory.exe"}) {
        if (CompareStringOrdinal(process_name.c_str(), -1, name, -1, TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}

inline std::wstring process_path(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

struct Search {
    std::vector<Target> targets;
    DWORD only_pid{}; // 0: every process.
};

inline BOOL CALLBACK collect_window(HWND window, LPARAM param) {
    auto& search = *reinterpret_cast<Search*>(param);
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (search.only_pid && pid != search.only_pid) return TRUE;
    if (!IsWindowVisible(window) || !GetWindowTextLengthW(window) ||
        GetWindow(window, GW_OWNER)) return TRUE;

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return TRUE;
    const auto path = process_path(process);
    USHORT process_machine{}, native_machine{};
    const bool supported_architecture = IsWow64Process2(process, &process_machine, &native_machine) &&
        process_machine == IMAGE_FILE_MACHINE_UNKNOWN && native_machine == IMAGE_FILE_MACHINE_AMD64;
    CloseHandle(process);
    if (path.empty() || !supported_architecture) return TRUE;

    wchar_t title[512]{};
    GetWindowTextW(window, title, 512);
    RECT bounds{};
    if (!GetClientRect(window, &bounds) || bounds.right <= 0 || bounds.bottom <= 0) return TRUE;
    const auto area = static_cast<LONG64>(bounds.right) * bounds.bottom;
    const auto process_name = std::filesystem::path(path).filename().wstring();
    auto& targets = search.targets;
    for (auto& existing : targets) {
        if (existing.pid != pid) continue;
        const bool preferred = has_americas_title(title);
        const bool existing_preferred = has_americas_title(existing.title);
        if ((preferred && !existing_preferred) ||
            (preferred == existing_preferred && existing.area < area))
            existing = Target{pid, window, path, process_name, title, area};
        return TRUE;
    }
    targets.push_back(Target{pid, window, path, process_name, title, area});
    return TRUE;
}

inline std::vector<Target> find_targets() {
    Search search;
    EnumWindows(collect_window, reinterpret_cast<LPARAM>(&search));
    auto targets = std::move(search.targets);
    std::stable_sort(targets.begin(), targets.end(), [](const Target& left, const Target& right) {
        const bool left_runner = is_known_runner(left.process_name);
        const bool right_runner = is_known_runner(right.process_name);
        if (left_runner != right_runner) return left_runner;
        const bool left_preferred = has_americas_title(left.title);
        const bool right_preferred = has_americas_title(right.title);
        if (left_preferred != right_preferred) return left_preferred;
        if (left.area != right.area) return left.area > right.area;
        return left.pid < right.pid;
    });
    return targets;
}

// The main window of one process, chosen as in find_targets(), or null while it has none.
inline HWND find_window(DWORD pid) {
    Search search;
    search.only_pid = pid;
    EnumWindows(collect_window, reinterpret_cast<LPARAM>(&search));
    return search.targets.empty() ? nullptr : search.targets.front().window;
}

} // namespace process_windows
