#pragma once

#include <windows.h>
#include <string_view>

namespace process_windows {

inline bool has_americas_title(std::wstring_view title) noexcept {
    constexpr std::wstring_view preferred = L"Americas";
    if (title.size() < preferred.size()) return false;
    for (std::size_t offset = 0; offset <= title.size() - preferred.size(); ++offset) {
        if (CompareStringOrdinal(title.data() + offset, static_cast<int>(preferred.size()),
                preferred.data(), static_cast<int>(preferred.size()), TRUE) == CSTR_EQUAL) return true;
    }
    return false;
}

struct Search {
    DWORD pid{};
    HWND window{};
    bool preferred{};
    LONG64 area{};
};

inline BOOL CALLBACK collect_window(HWND window, LPARAM param) {
    auto& search = *reinterpret_cast<Search*>(param);
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (pid != search.pid || !IsWindowVisible(window) || !GetWindowTextLengthW(window) ||
        GetWindow(window, GW_OWNER)) return TRUE;
    wchar_t title[512]{};
    GetWindowTextW(window, title, 512);
    RECT bounds{};
    if (!GetClientRect(window, &bounds) || bounds.right <= 0 || bounds.bottom <= 0) return TRUE;
    const auto area = static_cast<LONG64>(bounds.right) * bounds.bottom;
    const bool preferred = has_americas_title(title);
    if (!search.window || (preferred && !search.preferred) || (preferred == search.preferred && area > search.area)) {
        search.window = window;
        search.preferred = preferred;
        search.area = area;
    }
    return TRUE;
}

// The main window of one process (an "Americas" title wins, then the largest), or null while it
// has none.
inline HWND find_window(DWORD pid) {
    Search search{pid};
    EnumWindows(collect_window, reinterpret_cast<LPARAM>(&search));
    return search.window;
}

} // namespace process_windows
