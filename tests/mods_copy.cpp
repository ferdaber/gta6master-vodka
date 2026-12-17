// The loader's copy of the DLL in vodka's mods folder: which file is updated, that a mod disabled in
// vodka stays disabled, and that a copy in use can be replaced and removed.
#include "mods_copy.hpp"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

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
    fs::remove_all(root, ec);
    if (failures) return 1;
    std::printf("mods_copy: all checks passed\n");
    return 0;
}
