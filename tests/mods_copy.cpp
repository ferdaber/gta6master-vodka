// The loader's copy of the DLL in vodka's mods folder: which file is updated, that a mod disabled in
// vodka stays disabled, that a copy in use can be replaced and removed, that a folder that cannot be
// checked is not taken for a deleted copy, and that a replacement that was cut off is undone.
#include "mods_copy.hpp"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using mods_copy::Found;
using mods_copy::Result;

namespace {

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

void write_file(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

std::string read_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::size_t files(const fs::path& folder) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

bool read_only(const fs::path& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY);
}

// Only a folder that was really checked may count as "the user deleted the copy".
void unreachable(const fs::path& root) {
    const fs::path dll = root / L"trainer" / L"gta6master.dll";
    std::wstring error;
    const auto refused = [&](const fs::path& mods, const char* what) {
        for (const bool add : {false, true}) {
            error.clear();
            expect(mods_copy::write(dll, mods, add, error) == Result::Failed && !error.empty(), what);
        }
        error.clear();
        expect(!mods_copy::remove(mods, error) && !error.empty(), what);
        expect(mods_copy::find(mods) == Found::Unknown, what);
    };
    write_file(dll, "version 1");
    wchar_t drive[] = L"Z:\\";
    while (drive[0] >= L'A' && GetDriveTypeW(drive) != DRIVE_NO_ROOT_DIR) --drive[0];
    if (drive[0] >= L'A') refused(fs::path(drive) / L"vodka" / L"mods", "a missing drive is a failure");
    else std::printf("skipped: every drive letter is in use\n");
    refused(root / L"gone" / L"mods", "a missing vodka folder is a failure");
    expect(!fs::exists(root / L"gone"), "nothing is created for a missing vodka folder");
    refused(root / L"bad|name" / L"mods", "another lookup error is a failure");

    const fs::path vodka = root / L"vodka-empty";
    write_file(vodka / L"vodka.exe", "");
    expect(mods_copy::write(dll, vodka / L"mods", false, error) == Result::Missing, "no mods folder beside vodka.exe is certain");
    expect(mods_copy::remove(vodka / L"mods", error), "there is nothing to remove without a mods folder");
    write_file(vodka / L"mods", "a file");
    refused(vodka / L"mods", "a file in place of the mods folder is a failure");
}

// What a write() leaves behind when the process dies, and what looks like it but is not.
void interrupted(const fs::path& root) {
    const fs::path dll = root / L"trainer" / L"gta6master.dll";
    const fs::path mods = root / L"vodka-interrupted" / L"mods";
    const fs::path enabled = mods / L"gta6master.dll";
    const fs::path disabled = mods / L"gta6master.dll.disabled";
    const fs::path stage = mods / L"gta6master.dll.gta6update.new";
    const auto backup = [](const fs::path& name, const wchar_t* suffix) {
        return fs::path(name.wstring() + L".gta6update-" + suffix);
    };
    const auto reset = [&] {
        fs::remove_all(mods);
        fs::create_directories(mods);
    };
    std::wstring error;
    write_file(dll, "new");

    // Between the two renames.
    reset();
    write_file(stage, "new");
    write_file(backup(enabled, L"9.bak"), "older");
    write_file(backup(disabled, L"10.bak"), "newest");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 3, "cleaning up keeps the only copy");
    const HANDLE held = CreateFileW(backup(disabled, L"10.bak").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, 0, nullptr);
    error.clear();
    expect(mods_copy::write(dll, mods, false, error) == Result::Failed && !error.empty(), "a locked backup is a failure");
    expect(!mods_copy::remove(mods, error) && files(mods) == 3, "a locked backup is not reported as removed");
    CloseHandle(held);
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "a cut off update is finished");
    expect(mods_copy::find(mods) == Found::Disabled && read_file(disabled) == "new", "the newest backup's name is used");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 1, "its files are deleted");

    reset();
    write_file(stage, "new");
    write_file(backup(enabled, L"9.bak"), "old");
    expect(mods_copy::write(root / L"no.dll", mods, false, error) == Result::Failed && read_file(enabled) == "old",
        "the old copy comes back even when the update fails");

    reset();
    write_file(stage, "new");
    write_file(backup(disabled, L"9.bak"), "old");
    expect(mods_copy::remove(mods, error), "a cut off copy is removed");
    expect(mods_copy::write(dll, mods, false, error) == Result::Missing, "and it stays removed");
    expect(mods_copy::write(dll, mods, true, error) == Result::Updated && mods_copy::find(mods) == Found::Enabled,
        "adding it again starts afresh");

    // A copy deleted on purpose, with the usual leftovers around.
    reset();
    write_file(stage, "ne");
    write_file(backup(enabled, L"9.old"), "old");
    expect(mods_copy::write(dll, mods, false, error) == Result::Missing, "a finished backup is not put back");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 0, "a finished backup and the stage file are deleted");
    write_file(backup(enabled, L"9.bak"), "old");
    expect(mods_copy::write(dll, mods, false, error) == Result::Missing, "a backup without a stage file is not put back");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 0, "and it is deleted");

    // The same with a real DLL that stands in for a copy the game has loaded.
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const fs::path stand_in = fs::path(system) / L"version.dll";
    fs::copy_file(stand_in, enabled);
    HMODULE loaded = LoadLibraryExW(enabled.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "the loaded copy is replaced");
    fs::remove(enabled);
    expect(mods_copy::write(dll, mods, false, error) == Result::Missing && mods_copy::find(mods) == Found::None,
        "a copy deleted while the game runs stays deleted");
    if (loaded) FreeLibrary(loaded);
    mods_copy::remove_leftovers(mods);

    fs::copy_file(stand_in, disabled);
    loaded = LoadLibraryExW(disabled.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    expect(mods_copy::remove(mods, error) && !mods_copy::remove_leftovers(mods), "the loaded copy is removed");
    expect(mods_copy::write(dll, mods, false, error) == Result::Missing, "a later start finds no copy");
    expect(mods_copy::write(dll, mods, true, error) == Result::Updated && mods_copy::find(mods) == Found::Enabled,
        "switching the option on again adds a new copy");
    expect(read_file(enabled) == "new", "the new copy is not the removed one");
    if (loaded) FreeLibrary(loaded);
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 1, "the removed one is deleted later");

    // Read-only files.
    reset();
    for (const auto& path : {backup(enabled, L"9.old"), stage}) {
        write_file(path, "old");
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY);
    }
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 0, "read-only leftovers are deleted");
    write_file(stage, "old");
    SetFileAttributesW(stage.c_str(), FILE_ATTRIBUTE_READONLY);
    expect(mods_copy::write(dll, mods, true, error) == Result::Updated && read_file(enabled) == "new",
        "a read-only stage file does not block a write");
    write_file(mods / L"gta6master.dll.gta6update-notes.old", "");
    write_file(mods / L"other.dll.gta6update-9.old", "");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 3, "other files are kept");

    // A file that is held for a moment, as a virus scanner does.
    write_file(enabled, "old");
    const HANDLE scanned = CreateFileW(enabled.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    std::thread release([scanned] {
        Sleep(150);
        CloseHandle(scanned);
    });
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "a rename is retried");
    release.join();

    // A read-only link to a read-only file: only the link goes.
    reset();
    const fs::path link = backup(enabled, L"9.old");
    if (CreateSymbolicLinkW(link.c_str(), dll.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        SetFileAttributesW(dll.c_str(), FILE_ATTRIBUTE_READONLY);
        const HANDLE file = CreateFileW(link.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        FILE_BASIC_INFO info{};
        info.FileAttributes = FILE_ATTRIBUTE_READONLY;
        SetFileInformationByHandle(file, FileBasicInfo, &info, sizeof(info));
        CloseHandle(file);
        expect(read_only(link), "the link itself is read-only");
        expect(mods_copy::remove_leftovers(mods) && files(mods) == 0, "a read-only link is deleted");
        expect(read_only(dll) && read_file(dll) == "new", "the link's target keeps its attributes");
        SetFileAttributesW(dll.c_str(), FILE_ATTRIBUTE_NORMAL);
    } else {
        std::printf("skipped: symbolic links are not allowed here\n");
    }
}

void run(const fs::path& root) {
    const fs::path dll = root / L"trainer" / L"gta6master.dll";
    const fs::path vodka = root / L"vodka";
    const fs::path mods = vodka / L"mods";
    const fs::path enabled = mods / L"gta6master.dll";
    const fs::path disabled = mods / L"gta6master.dll.disabled";
    std::wstring error;
    write_file(dll, "version 1");

    fs::create_directories(vodka);
    expect(!mods_copy::mods_folder(vodka), "a folder without vodka.exe is refused");
    write_file(vodka / L"vodka.exe", "");
    expect(mods_copy::mods_folder(vodka) == mods, "vodka's folder gives its mods folder");
    expect(mods_copy::mods_folder(mods) == mods, "the mods folder itself is accepted");
    expect(!mods_copy::mods_folder(root), "another folder is refused");

    expect(mods_copy::write(dll, mods, false, error) == Result::Missing, "a missing copy is reported");
    expect(!fs::exists(mods), "a refresh creates nothing");
    expect(mods_copy::write(dll, mods, true, error) == Result::Updated, "the copy is added");
    expect(mods_copy::find(mods) == Found::Enabled && read_file(enabled) == "version 1", "the added copy is enabled");
    expect(mods_copy::write(dll, mods, false, error) == Result::Current, "an equal copy is left alone");
    expect(files(mods) == 1, "nothing else is written");

    write_file(dll, "version 2");
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "a different copy is updated");
    expect(read_file(enabled) == "version 2", "the copy has the new content");
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 1, "the replaced copy is deleted");

    // Disabled in vodka's launcher: never enabled again, and never joined by a second copy.
    fs::rename(enabled, disabled);
    expect(mods_copy::write(dll, mods, false, error) == Result::Current, "an equal disabled copy is left alone");
    write_file(dll, "version 3");
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "a disabled copy is updated");
    expect(mods_copy::find(mods) == Found::Disabled && read_file(disabled) == "version 3", "it stays disabled");
    write_file(dll, "version 4");
    expect(mods_copy::write(dll, mods, true, error) == Result::Updated && mods_copy::find(mods) == Found::Disabled,
        "adding over a disabled copy keeps it disabled");
    mods_copy::remove_leftovers(mods);

    write_file(enabled, "other");
    expect(mods_copy::write(dll, mods, true, error) == Result::Duplicate, "two copies are reported");
    expect(read_file(enabled) == "other" && read_file(disabled) == "version 4" && files(mods) == 2,
        "two copies are not touched");
    expect(mods_copy::remove(mods, error) && files(mods) == 0, "removing takes both copies");

    // A real DLL stands in for a copy the game has loaded.
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const fs::path stand_in = fs::path(system) / L"version.dll";
    fs::copy_file(stand_in, enabled);
    HMODULE loaded = LoadLibraryExW(enabled.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    expect(loaded != nullptr, "the stand-in DLL loads");
    expect(mods_copy::write(dll, mods, false, error) == Result::Updated, "a loaded copy is replaced");
    expect(read_file(enabled) == "version 4", "the next launch gets the new copy");
    expect(!mods_copy::remove_leftovers(mods), "the loaded file cannot be deleted yet");
    if (loaded) FreeLibrary(loaded);
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 1, "it is deleted once it is unloaded");

    fs::remove(enabled);
    fs::copy_file(stand_in, enabled);
    loaded = LoadLibraryExW(enabled.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    expect(mods_copy::remove(mods, error) && mods_copy::find(mods) == Found::None, "a loaded copy is removed");
    if (loaded) FreeLibrary(loaded);
    expect(mods_copy::remove_leftovers(mods) && files(mods) == 0, "nothing stays behind");

    // A failure keeps the old copy under its own name.
    write_file(enabled, "old");
    const HANDLE held = CreateFileW(enabled.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    expect(mods_copy::write(dll, mods, false, error) == Result::Failed && !error.empty(), "a locked copy fails");
    expect(!mods_copy::remove(mods, error), "a locked copy cannot be removed");
    CloseHandle(held);
    expect(read_file(enabled) == "old" && files(mods) == 1, "the locked copy is unchanged");

    // Links need Developer Mode or administrator rights, so skip this where they are not allowed.
    fs::remove(enabled);
    if (CreateSymbolicLinkW(enabled.c_str(), dll.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        expect(mods_copy::write(dll, mods, false, error) == Result::Updated && !fs::is_symlink(enabled),
            "a link is replaced by a real copy");
        mods_copy::remove_leftovers(mods);
        expect(read_file(dll) == "version 4", "deleting the old link keeps its target");
    } else {
        std::printf("skipped: symbolic links are not allowed here\n");
    }

    expect(mods_copy::write(dll, dll.parent_path(), true, error) == Result::Failed, "the loader's own folder is refused");
}

} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / (L"gta6master-mods-copy-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    run(root);
    unreachable(root);
    interrupted(root);
    fs::remove_all(root, ec);
    if (failures) return 1;
    std::printf("mods_copy: all checks passed\n");
    return 0;
}
