#pragma once

// List logic for the Favorites tab: the order of the favorite options and the ones that stay off at
// startup. Pure, so tests/favorites.cpp can check it without the menu.

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <vector>

namespace favorites {

// Moves the entry at `from` to position `to` (clamped to the list), shifting the ones between.
// False when `from` is outside the list or the order would not change.
template <class T>
bool move(std::vector<T>& items, std::size_t from, std::size_t to) {
    if (from >= items.size()) return false;
    to = (std::min)(to, items.size() - 1);
    if (from == to) return false;
    const auto first = items.begin();
    const auto at = [first](std::size_t index) { return first + static_cast<std::ptrdiff_t>(index); };
    if (from < to) std::rotate(at(from), at(from) + 1, at(to) + 1);
    else std::rotate(at(to), at(from), at(from) + 1);
    return true;
}

template <class T>
bool contains(const std::vector<T>& items, const T& value) {
    return std::find(items.begin(), items.end(), value) != items.end();
}

// Drops the entries of `subset` that are not in `list` (a favorite that is no longer one forgets its
// startup choice). True when something was dropped.
template <class T>
bool prune(std::vector<T>& subset, const std::vector<T>& list) {
    const auto size = subset.size();
    subset.erase(std::remove_if(subset.begin(), subset.end(),
        [&list](const T& value) { return !contains(list, value); }), subset.end());
    return subset.size() != size;
}

// The favorites autostart turns on, in list order: every favorite not in `stay_off`.
template <class T>
std::vector<T> autostart_candidates(const std::vector<T>& list, const std::vector<T>& stay_off) {
    std::vector<T> result;
    for (const auto& value : list)
        if (!contains(stay_off, value)) result.push_back(value);
    return result;
}

// Splits a comma-separated id list ("a,b,,c" gives a, b, c); empty parts are skipped.
inline std::vector<std::string_view> split_ids(std::string_view ids) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= ids.size()) {
        const auto end = (std::min)(ids.find(',', start), ids.size());
        if (end > start) parts.push_back(ids.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

} // namespace favorites
