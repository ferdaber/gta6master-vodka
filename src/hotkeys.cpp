#include "hotkeys.hpp"

#include <algorithm>
#include <iterator>

namespace hotkeys {

bool is_option(Key key) {
    return std::find(std::begin(key_options), std::end(key_options), key) != std::end(key_options);
}

std::size_t option_index(Key key) {
    const auto found = std::find(std::begin(key_options), std::end(key_options), key);
    return found == std::end(key_options) ? 0 : static_cast<std::size_t>(found - std::begin(key_options));
}

Bindings resolve(const StoredValues& stored) {
    Bindings bindings{};
    const auto taken = [&bindings](std::size_t before, Key key) {
        return std::find(bindings.begin(), bindings.begin() + before, key) != bindings.begin() + before;
    };
    for (std::size_t i = 0; i < kActionCount; ++i) {
        const auto& row = hotkey_specs[i];
        Key key = row.default_key;
        if (stored[i] && is_option(*stored[i]) && !(row.required && *stored[i] == kNone)) key = *stored[i];
        if (key != kNone && taken(i, key)) {
            key = kNone;
            if (row.required) {
                for (const Key candidate : key_options) {
                    if (candidate != kNone && !taken(i, candidate)) {
                        key = candidate;
                        break;
                    }
                }
            }
        }
        bindings[i] = key;
    }
    return bindings;
}

bool can_assign(const Bindings& bindings, HotkeyAction action, Key key) {
    if (!is_option(key)) return false;
    const auto index = static_cast<std::size_t>(action);
    if (key == kNone) return !hotkey_specs[index].required;
    for (std::size_t i = 0; i < kActionCount; ++i)
        if (i != index && bindings[i] == key) return false;
    return true;
}

}  // namespace hotkeys
