#include "mods_copy.hpp"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string_view>
#include <vector>

namespace mods_copy {
namespace {

namespace fs = std::filesystem;

constexpr std::wstring_view enabled_name = L"gta6master.dll";
constexpr std::wstring_view disabled_name = L"gta6master.dll.disabled";
// Written here first, so a failed copy never leaves a broken DLL under a name vodka loads.
constexpr std::wstring_view stage_name = L"gta6master.dll.gta6update.new";
// A moved copy is "<name>.gta6update-<time>" plus one of these. write() uses the pending one only until
// the new file is in place, so a replacement that was cut off can be told apart from a copy that was
// replaced or removed and is still loaded by the game. Only a pending copy is ever put back.
constexpr std::wstring_view backup_marker = L".gta6update-";
constexpr std::wstring_view pending_extension = L".bak";
constexpr std::wstring_view leftover_extension = L".old";

// Renames are retried this long, because write() and remove() run on the UI thread.
constexpr ULONGLONG rename_ms = 400;
constexpr ULONGLONG rollback_ms = 100;

// remove_leftovers runs on a worker thread and must not delete a backup that write() may restore.
std::mutex mutex;

std::wstring win32_error(const std::wstring& what, DWORD code) {
    return what + L" (error " + std::to_wstring(code) + L")";
}

// ERROR_SUCCESS when the path exists. Does not follow links, so a broken link still counts. The
// std::filesystem functions are not used here: they also report an unreachable share as "not found".
DWORD lookup(const fs::path& path) {
    return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
}

// None only when that is certain. A missing drive reports the same error as a missing mods folder, so
// the folder counts as missing only while vodka.exe is still there.
Found look(const fs::path& folder, std::wstring& error) {
    const DWORD enabled = lookup(folder / enabled_name);
    const DWORD disabled = lookup(folder / disabled_name);
    const auto known = [](DWORD code) { return code == ERROR_SUCCESS || code == ERROR_FILE_NOT_FOUND; };
    if (known(enabled) && known(disabled)) {
        if (enabled == disabled) return enabled == ERROR_SUCCESS ? Found::Both : Found::None;
        return enabled == ERROR_SUCCESS ? Found::Enabled : Found::Disabled;
    }
    DWORD code = known(enabled) ? disabled : enabled;
    if (code == ERROR_PATH_NOT_FOUND) {
        const DWORD parent = lookup(folder);
        if (parent == ERROR_FILE_NOT_FOUND || parent == ERROR_PATH_NOT_FOUND) {
            code = lookup(folder.parent_path() / L"vodka.exe");
            if (code == ERROR_SUCCESS) return Found::None;
        }
    }
    error = win32_error(L"Could not check " + folder.wstring(), code);
    return Found::Unknown;
}

// Returns ERROR_SUCCESS or the last error. Virus scanners and vodka's launcher can hold a file briefly.
DWORD move_file(const fs::path& from, const fs::path& to, ULONGLONG deadline) {
    for (;;) {
        if (MoveFileExW(from.c_str(), to.c_str(), 0)) return ERROR_SUCCESS;
        const DWORD code = GetLastError();
        if ((code != ERROR_SHARING_VIOLATION && code != ERROR_ACCESS_DENIED) || GetTickCount64() >= deadline) return code;
        Sleep(25);
    }
}

// Also deletes a read-only file. The attribute is cleared on a link itself, never on its target.
bool delete_file(const fs::path& path) {
    if (DeleteFileW(path.c_str())) return true;
    const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    FILE_BASIC_INFO info{};
    bool cleared = GetFileInformationByHandleEx(file, FileBasicInfo, &info, sizeof(info)) &&
        (info.FileAttributes & FILE_ATTRIBUTE_READONLY);
    if (cleared) {
        FILE_BASIC_INFO changed{}; // Zero keeps a time, and NORMAL is needed when no other attribute is left.
        changed.FileAttributes = (info.FileAttributes & ~FILE_ATTRIBUTE_READONLY) | FILE_ATTRIBUTE_NORMAL;
        cleared = SetFileInformationByHandle(file, FileBasicInfo, &changed, sizeof(changed));
    }
    CloseHandle(file);
    return cleared && DeleteFileW(path.c_str());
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

// Wall-clock time, so the newest backup is known even after Windows was restarted.
fs::path backup_path(const fs::path& target, std::wstring_view extension) {
    static ULONGLONG last{};
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    last = std::max<ULONGLONG>((static_cast<ULONGLONG>(now.dwHighDateTime) << 32) | now.dwLowDateTime, last + 1);
    fs::path backup = target;
    backup += std::wstring(backup_marker) + std::to_wstring(last) + std::wstring(extension);
    return backup;
}

struct Backup {
    std::wstring_view original;
    ULONGLONG time{};
    bool pending{};
};

std::optional<Backup> parse_backup(std::wstring_view name) {
    Backup backup;
    const std::size_t marker = name.find(backup_marker);
    if (marker == std::wstring_view::npos) return std::nullopt;
    if (name.substr(0, marker) == enabled_name) backup.original = enabled_name;
    else if (name.substr(0, marker) == disabled_name) backup.original = disabled_name;
    else return std::nullopt;
    name.remove_prefix(marker + backup_marker.size());
    backup.pending = name.ends_with(pending_extension);
    if (!backup.pending && !name.ends_with(leftover_extension)) return std::nullopt;
    name.remove_suffix(backup.pending ? pending_extension.size() : leftover_extension.size());
    if (name.empty() || name.size() > 19) return std::nullopt;
    for (const wchar_t digit : name) {
        if (digit < L'0' || digit > L'9') return std::nullopt;
        backup.time = backup.time * 10 + static_cast<ULONGLONG>(digit - L'0');
    }
    return backup;
}

// look(), after putting back the copy of a write() that died between its two renames. Then neither name
// exists, but both the new file (stage) and a pending backup do. Without both, the copy was deleted.
Found locate(const fs::path& folder, ULONGLONG deadline, std::wstring& error) {
    const Found found = look(folder, error);
    if (found != Found::None) return found;
    const DWORD stage = lookup(folder / stage_name);
    if (stage == ERROR_FILE_NOT_FOUND || stage == ERROR_PATH_NOT_FOUND) return Found::None;
    if (stage != ERROR_SUCCESS) {
        error = win32_error(L"Could not check " + (folder / stage_name).wstring(), stage);
        return Found::Unknown;
    }
    Backup newest;
    fs::path path;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        const auto backup = parse_backup(name);
        if (!backup || !backup->pending || (!path.empty() && backup->time <= newest.time)) continue;
        newest = *backup;
        path = it->path();
    }
    if (ec) {
        error = win32_error(L"Could not read " + folder.wstring(), static_cast<DWORD>(ec.value()));
        return Found::Unknown;
    }
    if (path.empty()) return Found::None;
    if (const DWORD code = move_file(path, folder / newest.original, deadline)) {
        error = win32_error(L"Could not restore " + path.wstring(), code);
        return Found::Unknown;
    }
    return newest.original == enabled_name ? Found::Enabled : Found::Disabled;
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
    std::wstring error;
    return look(folder, error);
}

Result write(const fs::path& dll, const fs::path& folder, bool add, std::wstring& error) {
    const std::lock_guard lock(mutex);
    std::error_code ec;
    if (fs::equivalent(dll.parent_path(), folder, ec)) {
        error = L"The loader itself runs from " + folder.wstring();
        return Result::Failed;
    }
    const ULONGLONG deadline = GetTickCount64() + rename_ms;
    const Found found = locate(folder, deadline, error);
    if (found == Found::Unknown) return Result::Failed;
    if (found == Found::Both) return Result::Duplicate;
    if (found == Found::None && !add) return Result::Missing;

    const fs::path target = folder / (found == Found::Disabled ? disabled_name : enabled_name);
    // vodka's launcher rejects a link even when it leads to the right file, so replace it.
    if (found != Found::None && !fs::is_symlink(target, ec) && same_content(dll, target)) return Result::Current;
    if (add) fs::create_directories(folder, ec);

    const fs::path stage = folder / stage_name;
    delete_file(stage); // From a write that was cut off.
    if (!CopyFileW(dll.c_str(), stage.c_str(), TRUE)) {
        error = win32_error(L"Could not write " + stage.wstring(), GetLastError());
        delete_file(stage);
        return Result::Failed;
    }
    fs::path backup;
    if (found != Found::None) {
        backup = backup_path(target, pending_extension);
        if (const DWORD code = move_file(target, backup, deadline)) {
            error = win32_error(L"Could not rename " + target.wstring(), code);
            delete_file(stage);
            return Result::Failed;
        }
    }
    if (const DWORD code = move_file(stage, target, deadline)) {
        error = win32_error(L"Could not write " + target.wstring(), code);
        // If the old copy cannot go back now, the stage file stays too, so that locate() restores it later.
        if (backup.empty() || move_file(backup, target, GetTickCount64() + rollback_ms) == ERROR_SUCCESS) delete_file(stage);
        return Result::Failed;
    }
    if (!backup.empty()) move_file(backup, backup_path(target, leftover_extension), deadline);
    return Result::Updated;
}

bool remove(const fs::path& folder, std::wstring& error) {
    const std::lock_guard lock(mutex);
    const ULONGLONG deadline = GetTickCount64() + rename_ms;
    const Found found = locate(folder, deadline, error);
    if (found == Found::Unknown) return false;
    // Without a stage file, locate() never puts back what is removed here.
    delete_file(folder / stage_name);
    for (const auto name : {enabled_name, disabled_name}) {
        if (found != Found::Both && found != (name == enabled_name ? Found::Enabled : Found::Disabled)) continue;
        const fs::path target = folder / name;
        if (DeleteFileW(target.c_str())) continue;
        // A DLL the game has loaded can be renamed but not deleted.
        if (const DWORD code = move_file(target, backup_path(target, leftover_extension), deadline)) {
            error = win32_error(L"Could not remove " + target.wstring(), code);
            return false;
        }
    }
    return true;
}

bool remove_leftovers(const fs::path& folder) noexcept {
    try {
        const std::lock_guard lock(mutex);
        std::vector<fs::path> leftovers, unfinished;
        bool copy = false, stage = false;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (name == enabled_name || name == disabled_name) {
                copy = true;
            } else if (name == stage_name) {
                stage = true;
            } else if (const auto backup = parse_backup(name)) {
                (backup->pending ? unfinished : leftovers).push_back(it->path());
            }
        }
        if (ec) return true; // No folder, or not reachable: nothing to wait for.
        // A pending backup may be the only copy left: see locate().
        if (copy || !stage || unfinished.empty()) {
            leftovers.insert(leftovers.end(), unfinished.begin(), unfinished.end());
            if (stage) leftovers.push_back(folder / stage_name);
        }
        bool clean = true;
        for (const auto& path : leftovers) {
            if (!delete_file(path)) clean = false;
        }
        return clean;
    } catch (...) {
        return false;
    }
}

} // namespace mods_copy
