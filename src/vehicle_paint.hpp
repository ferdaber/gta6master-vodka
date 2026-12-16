#pragma once
#include "native_invoker.hpp"
#include <cstddef>
#include <cstdint>

// Vehicle paint. GTA VI has no colour setter: paint is a mod item from the game's item database,
// fitted into a paint slot the way the mod shop does it. A chosen RGB colour is matched to the
// nearest of the game's own paints (about 4,000 in 1.0.2.1). The catalog is read on first use.
// Natives and offsets: Kerosene's vehcustom.cpp / vehmods.cpp, after letilav0/VISE (MIT).
namespace vehicle_paint {

struct Color {
    std::uint8_t r{}, g{}, b{};
};

enum class CatalogState { NotLoaded, Loading, Ready, Failed };

bool available() noexcept;
bool busy() noexcept; // A paint job is waiting for the catalog or checking that the paint took.
CatalogState catalog_state() noexcept;
std::size_t catalog_count() noexcept;

// Menu thread. Paints the vehicle the player is in.
bool paint_current(Color primary, Color secondary, bool paint_secondary);
// Menu thread. Puts back the paint the vehicle had before the trainer first painted it.
bool restore_current();
// Menu thread. Colours applied to every vehicle the spawner creates while enabled.
void set_spawn_paint(bool enabled, Color primary, Color secondary, bool paint_secondary) noexcept;

void vehicle_spawned(native_invoker::Entity vehicle); // Script thread.
void tick();                                          // Script thread.
void shutdown();                                      // Script thread.

} // namespace vehicle_paint
