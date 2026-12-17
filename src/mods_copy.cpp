#include "mods_copy.hpp"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string_view>

namespace mods_copy {
namespace {

namespace fs = std::filesystem;

constexpr std::wstring_view enabled_name = L"gta6master.dll";
constexpr std::wstring_view disabled_name = L"gta6master.dll.disabled";
// Written here first, so a failed copy never leaves a broken DLL under a name vodka loads.
constexpr std::wstring_view stage_name = L"gta6master.dll.gta6update.new";
constexpr std::wstring_view backup_marker = L".gta6update-";
constexpr std::wstring_view backup_extension = L".old";

// remove_leftovers runs on a worker thread and must not delete a backup that write() may restore.
std::mutex mutex;

std::wstring win32_error(const std::wstring& what, DWORD code) {
    return what + L" (error " + std::to_wstring(code) + L")";
}

// Does not follow links, so a broken link still counts as present.
bool present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

bool has_vodka(const fs::path& folder) {
    std::error_code ec;
    return fs::is_regular_file(folder / L"vodka.exe", ec);
}

bool same_content(const fs::path& left, const fs::path& right) {
    std::error_code ec;
    const auto left_size = fs::file_size(left, ec);
    if (ec) return false;
    const auto right_size = fs::file_size(right, ec);
    if (ec || left_size != right_size) return false;
    std::ifstream a(left, std::ios::binary), b(right, std::ios::binary);
    if (!a || !b) return false;
    const std::istreambuf_iterator<char> end;
    return std::equal(std::istreambuf_iterator<char>(a), end, std::istreambuf_iterator<char>(b), end);
}

fs::path backup_path(const fs::path& target) {
    static ULONGLONG last{};
    last = std::max<ULONGLONG>(GetTickCount64(), last + 1);
    fs::path backup = target;
    backup += std::wstring(backup_marker) + std::to_wstring(last) + std::wstring(backup_extension);
    return backup;
}

} // namespace

std::optional<fs::path> mods_folder(const fs::path& chosen) {
    if (has_vodka(chosen)) return chosen / L"mods";
    if (CompareStringOrdinal(chosen.filename().c_str(), -1, L"mods", -1, TRUE) == CSTR_EQUAL &&
        has_vodka(chosen.parent_path()))
        return chosen;
    return std::nullopt;
}

Found find(const fs::path& folder) {
    const bool enabled = present(folder / enabled_name);
    const bool disabled = present(folder / disabled_name);
    if (enabled && disabled) return Found::Both;
    return enabled ? Found::Enabled : disabled ? Found::Disabled : Found::None;
}

Result write(const fs::path& dll, const fs::path& folder, bool add, std::wstring& error) {
    const std::lock_guard lock(mutex);
    std::error_code ec;
    if (fs::equivalent(dll.parent_path(), folder, ec)) {
        error = L"The loader itself runs from " + folder.wstring();
        return Result::Failed;
    }
    const Found found = find(folder);
    if (found == Found::Both) return Result::Duplicate;
    if (found == Found::None && !add) return Result::Missing;

    const fs::path target = folder / (found == Found::Disabled ? disabled_name : enabled_name);
    // vodka's launcher rejects a link even when it leads to the right file, so replace it.
    if (found != Found::None && !fs::is_symlink(target, ec) && same_content(dll, target)) return Result::Current;
    if (add) fs::create_directories(folder, ec);

    const fs::path stage = folder / stage_name;
    if (!CopyFileW(dll.c_str(), stage.c_str(), FALSE)) {
        error = win32_error(L"Could not write " + stage.wstring(), GetLastError());
        DeleteFileW(stage.c_str());
        return Result::Failed;
    }
    fs::path backup;
    if (found != Found::None) {
        backup = backup_path(target);
        if (!MoveFileExW(target.c_str(), backup.c_str(), 0)) {
            error = win32_error(L"Could not rename " + target.wstring(), GetLastError());
            DeleteFileW(stage.c_str());
            return Result::Failed;
        }
    }
    if (!MoveFileExW(stage.c_str(), target.c_str(), 0)) {
        error = win32_error(L"Could not write " + target.wstring(), GetLastError());
        DeleteFileW(stage.c_str());
        if (!backup.empty()) MoveFileExW(backup.c_str(), target.c_str(), 0);
        return Result::Failed;
    }
    return Result::Updated;
}

bool remove(const fs::path& folder, std::wstring& error) {
    const std::lock_guard lock(mutex);
    for (const auto name : {enabled_name, disabled_name}) {
        const fs::path target = folder / name;
        if (!present(target) || DeleteFileW(target.c_str())) continue;
        // A DLL the game has loaded can be renamed but not deleted.
        if (!MoveFileExW(target.c_str(), backup_path(target).c_str(), 0)) {
            error = win32_error(L"Could not remove " + target.wstring(), GetLastError());
            return false;
        }
    }
    return true;
}

bool remove_leftovers(const fs::path& folder) noexcept {
    try {
        const std::lock_guard lock(mutex);
        bool clean = true;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (!name.starts_with(enabled_name) || !name.ends_with(backup_extension) ||
                name.find(backup_marker) == std::wstring::npos)
                continue;
            if (!DeleteFileW(it->path().c_str())) clean = false;
        }
        return clean;
    } catch (...) {
        return false;
    }
}

} // namespace mods_copy
