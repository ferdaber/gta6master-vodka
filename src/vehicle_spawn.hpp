#pragma once
#include "i18n.hpp"
#include "native_invoker.hpp"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vehicle_spawn {
bool available() noexcept;
bool engine_condition(native_invoker::Entity vehicle, float& current, float& maximum) noexcept;
bool busy() noexcept;
std::size_t preset_count() noexcept;
// Indices 1..N are the embedded catalog; 0 means "not in the catalog".
const char* preset_name(std::size_t index) noexcept;
const char* preset_internal_name(std::size_t index) noexcept;
std::size_t preset_category(std::size_t index) noexcept;
bool preset_matches(std::size_t index, std::string_view search);
// Model key of a preset; 0 for index 0 or an unknown index.
std::uint64_t preset_model(std::size_t index) noexcept;
// Preset index of a model key, or 0 when it is not in the catalog.
std::size_t find_preset(std::uint64_t model) noexcept;
std::size_t category_count() noexcept;
i18n::Text category_name(std::size_t category) noexcept;
bool can_spawn(std::uint64_t model);
// The game picks the place and seats the player, which also unlocks the vehicle (see
// builtin_cheats::start_placed_spawn). Trailers and trains have no driver's seat to be put in: they
// are spawned 6 m ahead of the player instead.
bool spawn_model(std::uint64_t model);
void tick(); // Script thread only.
void shutdown(); // Script thread only; submitted requests remain owned by the game.
}
