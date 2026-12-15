// Offline checks for the loader self-update: tag ordering, release JSON parsing, release-note
// highlights, and installing a package over a folder (including rollback when a file cannot be
// replaced).
#include "updater.hpp"

#include <Windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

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

std::size_t backups(const fs::path& folder) {
    std::size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(folder))
        if (entry.path().extension() == L".old") ++count;
    return count;
}

void tags() {
    using updater::is_newer;
    expect(is_newer(L"2026-12-10", L"2026-12-09"), "a later day is newer");
    expect(is_newer(L"2026-12-09.2", L"2026-12-09"), "a same-day counter is newer than the plain tag");
    expect(is_newer(L"2026-12-09.10", L"2026-12-09.9"), "counters compare as numbers");
    expect(is_newer(L"2027-01-01", L"2026-12-31.4"), "a later year is newer");
    expect(!is_newer(L"2026-12-09", L"2026-12-09"), "the same tag is not newer");
    expect(!is_newer(L"2026-12-09", L"2026-12-09.2"), "the plain tag is older than its counter");
    expect(!is_newer(L"v2", L"2026-12-09"), "an unparsable candidate is never newer");
    expect(!is_newer(L"2026-12-10x", L"2026-12-09"), "trailing text is rejected");
    expect(!is_newer(L"2026-12-10.2x", L"2026-12-09"), "trailing text after the counter is rejected");
    expect(!is_newer(L"2026-13-01", L"2026-12-09"), "an invalid month is rejected");
}

void releases() {
    const std::string json = R"({"url":"https://api.github.com/x","tag_name":"2026-12-11","name":"GTAVI Master for vodka 2026-12-11",
        "assets":[{"name":"other.zip","size":5,"digest":"sha256:00","browser_download_url":"https://github.com/ferdaber/gta6master-vodka/releases/download/2026-12-11/other.zip"},
        {"url":"https://api.github.com/a","name": "gta6master-vodka-x64.zip","uploader":{"login":"someone","name":"x"},
        "size": 1328759,"digest":"sha256:67A1F6B622A68E767AFA633393DAB8F7A6D4FA65047E8AB30A0B5E6A437AC2BA",
        "browser_download_url":"https://github.com/ferdaber/gta6master-vodka/releases/download/2026-12-11/gta6master-vodka-x64.zip"}]})";
    const auto release = updater::parse_release(json);
    expect(release.has_value(), "the release parses");
    if (release) {
        expect(release->tag == L"2026-12-11", "the tag is read");
        expect(release->size == 1328759, "the package size is read");
        expect(release->sha256 == "67a1f6b622a68e767afa633393dab8f7a6d4fa65047e8ab30a0b5e6a437ac2ba",
            "the digest is read and lowercased");
        expect(release->download_url.ends_with(L"/2026-12-11/gta6master-vodka-x64.zip"), "the package URL is chosen");
    }

    const std::string foreign = R"({"tag_name":"2026-12-11","assets":[{"name":"gta6master-vodka-x64.zip","size":1,
        "browser_download_url":"https://example.com/gta6master-vodka-x64.zip"}]})";
    expect(!updater::parse_release(foreign), "a package hosted elsewhere is rejected");
    expect(!updater::parse_release(R"({"tag_name":"2026-12-11","assets":[]})"), "a release without the package is rejected");
    expect(!updater::parse_release(R"({"message":"Not Found"})"), "an error response is rejected");
}

void release_notes() {
    // The notes of release 2026-12-12.3, shortened.
    const std::string notes =
        "gta6master trainer adapted for the [vodka](https://github.com/skuza-oss/vodka) runner.\n\n"
        "## What's new\n"
        "- **Game speed above 1x now works at low frame rates** (World tab). The game limits each frame's\n"
        "  time step to 1/15 s, and that limit was applied after the speed multiplier.\n"
        "- Auto-pause (Esc) before showing the trainer works reliably (from 2026-12-12.2).\n"
        "- New `Infinite ammo` checkbox for [all weapons](https://example.com). It keeps reserves full.\n"
        "  - A nested detail that is not shown.\n\n"
        "## Install\n"
        "1. Extract the zip.\n"
        "- Not part of what's new.\n";
    const auto lines = updater::highlights(notes);
    expect(lines.size() == 3, "only the What's new bullets are summarized");
    if (lines.size() == 3) {
        expect(lines[0] == L"Game speed above 1x now works at low frame rates (World tab)",
            "a bullet shortens to its bold lead and the parenthesis after it");
        expect(lines[1] == L"Auto-pause (Esc) before showing the trainer works reliably (from 2026-12-12.2)",
            "a bullet without bold text keeps its first sentence");
        expect(lines[2] == L"New Infinite ammo checkbox for all weapons", "Markdown code and links are removed");
    }
    expect(updater::highlights("## Changes\n- Something\n").empty(), "notes without What's new give nothing");

    std::string many = "### WHAT'S NEW\n";
    for (int i = 0; i < 9; ++i) many += "* Item " + std::to_string(i) + "\n";
    const auto capped = updater::highlights(many, 3);
    expect(capped.size() == 4 && capped[2] == L"Item 2" && capped[3] == L"…",
        "the list is capped and ends with an ellipsis");

    const auto long_line = updater::highlights("## What's new\n- " + std::string(60, 'a') + " " +
        std::string(60, 'b') + " " + std::string(60, 'c') + "\n");
    expect(long_line.size() == 1 && long_line[0].size() <= 141 && long_line[0].ends_with(L"b…"),
        "long lines are cut at a word with an ellipsis");

    // GitHub may escape non-ASCII text; the notes keep it, including surrogate pairs.
    const std::string json = R"({"tag_name":"2026-12-13","assets":[{"name":"gta6master-vodka-x64.zip",
        "browser_download_url":"https://github.com/ferdaber/gta6master-vodka/releases/download/2026-12-13/gta6master-vodka-x64.zip"}],
        "body":"## What’s new\r\n- **Search** (Player → Health) 🤖\r\n- Café \"quoted\"\r\n\r\n## Install\r\n- x"})";
    const auto release = updater::parse_release(json);
    expect(release && release->highlights.size() == 2, "release notes come with the release");
    if (release && release->highlights.size() == 2) {
        expect(release->highlights[0] == L"Search (Player → Health)", "\\u escapes are decoded");
        expect(release->highlights[1] == L"Café \"quoted\"", "accents and quotes survive");
    }
    const auto emoji = updater::highlights("## What's new\n- Robot \xF0\x9F\xA4\x96\n");
    expect(emoji.size() == 1 && emoji[0] == L"Robot \U0001F916", "UTF-8 outside the BMP survives");
}

void installs(const fs::path& root) {
    const fs::path target = root / L"install";
    const fs::path package = root / L"package";
    write_file(target / L"gta6master.exe", "old exe");
    write_file(target / L"examples" / L"quick_actions.lua", "old lua");
    write_file(target / L"keep.txt", "user file");
    write_file(package / L"gta6master.exe", "new exe");
    write_file(package / L"examples" / L"quick_actions.lua", "new lua");
    write_file(package / L"examples" / L"added.lua", "added");

    std::wstring error;
    expect(updater::install(package, target, error), "the package installs");
    expect(read_file(target / L"gta6master.exe") == "new exe", "existing files are replaced");
    expect(read_file(target / L"examples" / L"quick_actions.lua") == "new lua", "files in subfolders are replaced");
    expect(read_file(target / L"examples" / L"added.lua") == "added", "new files are added");
    expect(read_file(target / L"keep.txt") == "user file", "files outside the package are kept");
    expect(backups(target) == 2, "replaced files are kept as backups");
    expect(updater::remove_leftovers(target), "backups are removed");
    expect(backups(target) == 0, "no backups remain");

    // A file that cannot be renamed (open without FILE_SHARE_DELETE) stops the install, and the
    // files already replaced are restored.
    write_file(package / L"a.txt", "new a");
    write_file(package / L"z.txt", "new z");
    write_file(target / L"a.txt", "old a");
    write_file(target / L"z.txt", "old z");
    const HANDLE held = CreateFileW((target / L"z.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    expect(held != INVALID_HANDLE_VALUE, "the blocking handle opens");
    expect(!updater::install(package, target, error), "the install fails on a locked file");
    CloseHandle(held);
    expect(read_file(target / L"a.txt") == "old a", "replaced files are rolled back");
    expect(read_file(target / L"z.txt") == "old z", "the locked file is unchanged");
    expect(read_file(target / L"gta6master.exe") == "new exe", "files from the first install stay");
    expect(backups(target) == 0, "a rollback leaves no backups");
}

} // namespace

int main() {
    tags();
    releases();
    release_notes();
    wchar_t temp[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH + 1, temp);
    const fs::path root = fs::path(temp) / (L"gta6master-updater-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    installs(root);
    fs::remove_all(root, ec);
    if (failures) return 1;
    std::printf("updater: all checks passed\n");
    return 0;
}
