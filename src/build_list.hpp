#pragma once

#include "build_select.hpp"

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

// The builds Settings > Build offers and what it calls them. Pure logic (tests/build_list.cpp);
// src/app.cpp reads the settings, the worktree list and the file times.
namespace build_list {

inline constexpr std::wstring_view main_name = L"main";

// A path with backslashes, lower case and no trailing backslash, for comparing only.
inline std::wstring folded(std::wstring_view path) {
    std::wstring result(path);
    for (auto& c : result) c = c == L'/' ? L'\\' : static_cast<wchar_t>(std::towlower(c));
    while (!result.empty() && result.back() == L'\\') result.pop_back();
    return result;
}

inline bool same_path(std::wstring_view left, std::wstring_view right) { return folded(left) == folded(right); }

// A checkout's build is named by the checkout's folder, or "main" for `root`, the main checkout.
// Any other file is named by its full path.
inline std::wstring name_of(std::wstring_view build, std::wstring_view root) {
    const auto tail = folded(build_select::build_in(L"x")).substr(1);
    const auto path = folded(build);
    if (path.size() <= tail.size() || !path.ends_with(tail)) return std::wstring(build);
    const auto checkout = build.substr(0, path.size() - tail.size());
    if (same_path(checkout, root)) return std::wstring(main_name);
    return std::wstring(checkout.substr(checkout.find_last_of(L"\\/") + 1));
}

// The worktree folder named by the text of a `.git/worktrees/<name>/gitdir` file, which holds the
// path of the worktree's `.git` file. Empty when the text is not a path.
inline std::string worktree_of(std::string_view gitdir) {
    while (!gitdir.empty() && (gitdir.back() == '\n' || gitdir.back() == '\r' || gitdir.back() == ' '))
        gitdir.remove_suffix(1);
    std::string path(gitdir);
    std::replace(path.begin(), path.end(), '/', '\\');
    const auto slash = path.find_last_of('\\');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

struct Row {
    std::wstring name;
    std::wstring file;   // The trainer DLL.
    bool main{};         // The main checkout's build, which the Build setting names by being empty.
    std::string built{}; // When the file was written; empty when there is no file.
};

// The main checkout first, then the worktrees by name, then the chosen build when it is none of
// those. `chosen` is the Build setting.
inline std::vector<Row> rows(std::wstring_view root, const std::vector<std::wstring>& worktrees,
    std::wstring_view chosen) {
    std::vector<Row> result;
    for (const auto& folder : worktrees) {
        const auto file = build_select::build_in(folder);
        result.push_back({name_of(file, root), file});
    }
    std::sort(result.begin(), result.end(),
        [](const Row& left, const Row& right) { return folded(left.name) < folded(right.name); });
    if (!root.empty())
        result.insert(result.begin(), {std::wstring(main_name), build_select::build_in(root), true});
    if (!chosen.empty() && std::none_of(result.begin(), result.end(),
            [chosen](const Row& row) { return same_path(row.file, chosen); }))
        result.push_back({std::wstring(chosen), std::wstring(chosen)});
    return result;
}

// The index of the row the Build setting names, or -1.
inline int chosen_row(const std::vector<Row>& rows, std::wstring_view chosen) {
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (chosen.empty() ? rows[i].main : same_path(rows[i].file, chosen)) return static_cast<int>(i);
    return -1;
}

// File times of the build file and of the loaded trainer; 0 when a time could not be read.
inline bool is_newer(std::uint64_t build, std::uint64_t loaded) { return loaded != 0 && build > loaded; }

}  // namespace build_list
