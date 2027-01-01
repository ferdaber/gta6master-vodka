#pragma once

#include <string>
#include <string_view>

// Which trainer build the loader loads, and how it names its copy of that build. Pure logic
// (tests/build_select.cpp); src/loader.cpp reads the settings and touches the files.
namespace build_select {

// Where a checkout's Release build puts the trainer.
inline std::wstring build_in(std::wstring_view checkout) {
    std::wstring path(checkout);
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
    return path.empty() ? path : path + L"\\build\\ci\\bin\\Release\\gta6master.dll";
}

// The build file to load. `forced` is the GTA6MASTER_BUILD environment variable (tests), `chosen`
// the Build setting, `root` the BuildRoot setting (the main checkout). Empty: nothing is set up.
inline std::wstring choose(std::wstring_view forced, std::wstring_view chosen, std::wstring_view root) {
    if (!forced.empty()) return std::wstring(forced);
    if (!chosen.empty()) return std::wstring(chosen);
    return build_in(root);
}

// The loader loads a copy beside the build file, so a build is never blocked by the game.
inline constexpr std::wstring_view copy_prefix = L"gta6master.loaded-";
inline constexpr std::wstring_view copy_suffix = L".dll";

inline std::wstring copy_name(unsigned long process, unsigned long long stamp) {
    return std::wstring(copy_prefix) + std::to_wstring(process) + L"-" + std::to_wstring(stamp) +
        std::wstring(copy_suffix);
}

inline bool is_copy_name(std::wstring_view name) {
    return name.size() > copy_prefix.size() + copy_suffix.size() && name.starts_with(copy_prefix) &&
        name.ends_with(copy_suffix);
}

inline std::wstring folder_of(std::wstring_view path) {
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring_view::npos ? std::wstring() : std::wstring(path.substr(0, slash));
}

// True for a drive path (X:\ or X:/) and for a UNC path (\\server\...).
[[nodiscard]] inline bool is_full_path(const std::wstring& path) {
    if (path.size() < 3) return false;
    const auto drive = path[0] | 0x20;
    if (drive >= L'a' && drive <= L'z' && path[1] == L':') return path[2] == L'\\' || path[2] == L'/';
    return path.starts_with(L"\\\\") && path[2] != L'\\';
}

}  // namespace build_select
