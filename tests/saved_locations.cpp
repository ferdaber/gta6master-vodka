// Saved locations: reordering in memory and through the locations file.
#include "saved_locations.hpp"

#include <Windows.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using saved_locations::Location;

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

std::vector<Location> sample() {
    return {{"A", 1, 1, 1, 0}, {"B", 2, 2, 2, 0}, {"C", 3, 3, 3, 0}, {"D", 4, 4, 4, 0}};
}

std::string order(const std::vector<Location>& locations) {
    std::string names;
    for (const auto& location : locations) names += location.name;
    return names;
}

}  // namespace

int main() {
    using saved_locations::move_entry;
    {
        auto locations = sample();
        expect(move_entry(locations, "A", 2) && order(locations) == "BCAD", "moving down shifts the rows between");
        expect(locations[2].x == 1.0f, "a moved row keeps its coordinates");
    }
    {
        auto locations = sample();
        expect(move_entry(locations, "D", 1) && order(locations) == "ADBC", "moving up shifts the rows between");
    }
    {
        auto locations = sample();
        expect(move_entry(locations, "B", 99) && order(locations) == "ACDB", "an index past the end moves to the end");
    }
    {
        auto locations = sample();
        expect(!move_entry(locations, "C", 2) && order(locations) == "ABCD", "moving onto itself changes nothing");
        expect(!move_entry(locations, "X", 0) && order(locations) == "ABCD", "an unknown name changes nothing");
        std::vector<Location> empty;
        expect(!move_entry(empty, "A", 0), "an empty list changes nothing");
    }
    {
        // Round trip through the real file, redirected to a temporary LOCALAPPDATA.
        const auto root = std::filesystem::temp_directory_path() /
            (L"gta6master-locations-test-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code error;
        std::filesystem::create_directories(root, error);
        SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
        for (const auto& location : sample()) expect(saved_locations::save(location), "save writes the file");
        expect(saved_locations::move("D", 0), "move rewrites the file");
        std::vector<Location> loaded;
        expect(saved_locations::load(loaded) && order(loaded) == "DABC", "the new order is persisted");
        expect(saved_locations::move("D", 0), "moving to the current position succeeds");
        expect(!saved_locations::move("X", 0), "moving an unknown name fails");
        expect(saved_locations::load(loaded) && order(loaded) == "DABC", "failed moves leave the file alone");
        std::filesystem::remove_all(root, error);
    }
    if (failures == 0) std::printf("saved_locations: all tests passed\n");
    return failures == 0 ? 0 : 1;
}
