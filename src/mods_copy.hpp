#pragma once

#include <filesystem>
#include <optional>
#include <string>

// The copy of gta6master.dll that the loader keeps in vodka's mods folder. vodka's launcher rejects
// links there, so it is a real file. Switching a mod off in that launcher renames it to
// gta6master.dll.disabled: the copy is then updated under that name and stays off.
namespace mods_copy {

// Unknown: the folder or a file in it could not be checked, for example because the drive is missing.
enum class Found { None, Enabled, Disabled, Both, Unknown };
enum class Result {
    Current,   // Already the same file.
    Updated,   // Written.
    Missing,   // Certainly no copy there, and `add` was false. It may have been deleted on purpose.
    Duplicate, // Both names exist, which vodka's launcher reports as an error. Nothing was changed.
    Failed,    // Includes a folder that cannot be checked.
};

// The mods folder for a folder the user chose: vodka's own folder, or the mods folder in it.
// Empty when there is no vodka.exe.
[[nodiscard]] std::optional<std::filesystem::path> mods_folder(const std::filesystem::path& chosen);
[[nodiscard]] Found find(const std::filesystem::path& folder);
// Brings the copy in `folder` up to date with `dll`. Creates one only when `add` is set. A copy the
// game has loaded is renamed first, as updater::install does. If an earlier call was cut off between
// its two renames, the old copy is put back first. `error` gets an English detail line.
[[nodiscard]] Result write(const std::filesystem::path& dll, const std::filesystem::path& folder, bool add,
    std::wstring& error);
// Removes the copy, whether or not it is disabled. Returns false when the folder cannot be checked.
[[nodiscard]] bool remove(const std::filesystem::path& folder, std::wstring& error);
// Deletes replaced and removed copies and an unfinished new one, but not the files write() needs to put
// the old copy back. Returns false while the game still uses one (retry later).
bool remove_leftovers(const std::filesystem::path& folder) noexcept;

} // namespace mods_copy
