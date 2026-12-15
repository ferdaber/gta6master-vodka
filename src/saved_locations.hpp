#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace saved_locations {

struct Location {
    std::string name;
    float x{};
    float y{};
    float z{};
    float heading{};
};

bool load(std::vector<Location>& locations);
bool save(const Location& location);
bool remove(std::string_view name);
// Moves the named location to position `index` (clamped to the list) and rewrites the file.
bool move(std::string_view name, std::size_t index);
// In-memory part of move(): false when the name is missing or the order would not change.
bool move_entry(std::vector<Location>& locations, std::string_view name, std::size_t index);

} // namespace saved_locations
