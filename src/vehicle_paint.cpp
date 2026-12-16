#include "vehicle_paint.hpp"
#include "fault_guard.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace vehicle_paint {
namespace {
using namespace native_invoker;
using i18n::Text;

constexpr std::uint64_t get_player = 0x2DFE46C8D8A0DAA1, current_vehicle = 0xE5D157829F6B52FE;
constexpr std::uint64_t exists = 0xD1F0E9882BD42914;
// (vehicle, slot hash) -> item. Returns the slot hash itself when it cannot answer.
constexpr std::uint64_t slot_item = 0x5F92584040AFFA8B;
constexpr std::uint64_t fit_item = 0xF8D9720AB9633C40;    // (vehicle, item, false)
constexpr std::uint64_t remove_item = 0xBAF45734DD937C4E; // (vehicle, item)
constexpr std::uint64_t item_slot = 0xAC7E989CA0303B7A;   // (item) -> slot hash
constexpr std::uint64_t paint_rgb = 0xCC9674C536710C5C;   // (item, int* r, int* g, int* b) -> bool

// g_ModItemCatalog: +0x14 count, +0x18 u32 offsets into g_ItemDatabaseBase. An entry is a mod item
// when +0x19 is 1; +0x20 is its hash; +0x10 its meta (slot hash at +0x0C). A paint names a paint
// slot there, or has the paint trait (0x03) in its trait ids (+0x50 table, +0x71 first id index,
// +0x70 first, +0x2C total).
constexpr std::uintptr_t item_database_rva = 0x0AB83EC0, mod_item_catalog_rva = 0x0AB83EB8;
constexpr std::uint32_t slot_primary = 0xFDB508CB, slot_secondary = 0x96853611;
constexpr std::uint32_t slot_third = 0x5A3D8325, slot_secondary_alt = 0x32A87BF6;
constexpr std::array<std::uint32_t, 4> paint_slots{slot_primary, slot_secondary, slot_third, slot_secondary_alt};
constexpr std::uint32_t trait_paint = 0x03;
constexpr std::size_t max_candidates = 65536;
constexpr std::size_t resolve_per_tick = 400;
constexpr int max_catalog_tries = 3;
constexpr int max_fit_attempts = 3;
constexpr ULONGLONG verify_delay_ms = 500;

struct PaintItem {
    std::uint32_t item{}, slot{};
    Color color;
};

std::atomic<CatalogState> state{CatalogState::NotLoaded};
std::atomic<std::size_t> paint_count{};
int catalog_tries{};
std::vector<std::uint32_t> candidates; // Script thread from here on.
std::size_t next_candidate{};
std::vector<PaintItem> paints;

struct Job {
    bool active{};
    bool from_spawn{};
    bool fitted{};
    Entity vehicle{};
    Color primary, secondary;
    bool paint_secondary{};
    std::uint32_t primary_item{}, secondary_item{}, secondary_slot{};
    int attempts{};
    ULONGLONG check_at{};
} job;
std::atomic<bool> job_active{};

// The paint a vehicle had before the trainer first painted it (the last vehicle painted).
struct Original {
    Entity vehicle{};
    std::array<std::uint32_t, 4> items{};
    std::array<bool, 4> known{};
} original;

std::atomic<bool> spawn_enabled{}, spawn_secondary{};
std::atomic<std::uint32_t> spawn_primary_rgb{}, spawn_secondary_rgb{};

std::uint32_t pack(Color c) noexcept { return (std::uint32_t{c.r} << 16) | (std::uint32_t{c.g} << 8) | c.b; }
Color unpack(std::uint32_t v) noexcept {
    return {static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)};
}
std::uint8_t to_byte(std::int32_t v) noexcept { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }
bool is_paint_slot(std::uint32_t s) noexcept {
    return s == slot_primary || s == slot_secondary || s == slot_third || s == slot_secondary_alt;
}
bool pointer_like(std::uintptr_t p) noexcept { return p >= 0x10000 && (p >> 47) == 0; }
std::string hex(std::uint32_t v) {
    char text[12];
    std::snprintf(text, sizeof(text), "%08X", v);
    return text;
}
std::string rgb_text(Color c) {
    return std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b);
}

// One pass over the mod item catalog, under the fault guard, writing paint item hashes.
bool collect_candidates() {
    const auto base = game_image_base();
    if (!base) return false;
    candidates.assign(max_candidates, 0);
    std::uint32_t* out = candidates.data();
    std::size_t found{};
    std::uint32_t total{};
    bool shape_ok{};
    const bool completed = fault_guard::guarded([&] {
        const auto catalog = *reinterpret_cast<const std::uintptr_t*>(base + mod_item_catalog_rva);
        const auto database = *reinterpret_cast<const std::uintptr_t*>(base + item_database_rva);
        if (!pointer_like(catalog) || !pointer_like(database)) return;
        const auto count = *reinterpret_cast<const std::uint32_t*>(catalog + 0x14);
        const auto offsets_at = *reinterpret_cast<const std::uintptr_t*>(catalog + 0x18);
        total = count;
        if (!count || count > 262144 || !pointer_like(offsets_at)) return;
        const auto* offsets = reinterpret_cast<const std::uint32_t*>(offsets_at);
        for (std::uint32_t i = 0; i < count && found < max_candidates; ++i) {
            const auto offset = offsets[i];
            if (!offset) continue;
            const auto* entry = reinterpret_cast<const std::uint8_t*>(database + offset);
            if (entry[0x19] != 1) continue;
            const auto hash = *reinterpret_cast<const std::uint32_t*>(entry + 0x20);
            if (!hash) continue;
            bool paint = false;
            const auto meta = *reinterpret_cast<const std::uintptr_t*>(entry + 0x10);
            if (pointer_like(meta)) paint = is_paint_slot(*reinterpret_cast<const std::uint32_t*>(meta + 0x0C));
            if (!paint) {
                const auto all = *reinterpret_cast<const std::uint32_t*>(entry + 0x2C);
                const std::uint32_t first = entry[0x70];
                const auto traits = *reinterpret_cast<const std::uintptr_t*>(entry + 0x50);
                if (pointer_like(traits) && all > first && all - first <= 64) {
                    const auto* ids = reinterpret_cast<const std::uint32_t*>(traits + std::uintptr_t{entry[0x71]} * 4u);
                    for (std::uint32_t j = 0; j < all - first && !paint; ++j) paint = ids[j] == trait_paint;
                }
            }
            if (paint) out[found++] = hash;
        }
        shape_ok = true;
    });
    candidates.resize(completed && shape_ok ? found : 0);
    gta6master_log::write("Paint catalog walk: " + std::to_string(total) + " catalog entries, " +
        std::to_string(found) + " paint candidates" + (completed ? "" : " (faulted)") +
        (completed && !shape_ok ? " (unexpected layout)" : "") + ".");
    return !candidates.empty();
}

void start_catalog() {
    const auto current = state.load(std::memory_order_acquire);
    if (current == CatalogState::Loading || current == CatalogState::Ready) return;
    if (catalog_tries >= max_catalog_tries) return;
    ++catalog_tries;
    paints.clear();
    next_candidate = 0;
    if (!collect_candidates()) {
        state.store(CatalogState::Failed, std::memory_order_release);
        gta6master_log::write("Paint catalog could not be read (try " + std::to_string(catalog_tries) + " of " +
            std::to_string(max_catalog_tries) + ").");
        return;
    }
    paints.reserve(candidates.size());
    state.store(CatalogState::Loading, std::memory_order_release);
}

// Reads the colour and slot of a batch of candidates per tick: thousands of Native calls.
void tick_catalog() {
    if (state.load(std::memory_order_acquire) != CatalogState::Loading) return;
    const auto end = std::min(next_candidate + resolve_per_tick, candidates.size());
    for (; next_candidate < end; ++next_candidate) {
        const auto item = candidates[next_candidate];
        alignas(16) std::int32_t r{}, g{}, b{};
        if (!invoke<bool>(paint_rgb, std::uint64_t{item}, &r, &g, &b)) continue; // No colour: not a paint.
        const auto slot = invoke<std::uint32_t>(item_slot, std::uint64_t{item});
        if (!is_paint_slot(slot)) continue;
        paints.push_back({item, slot, {to_byte(r), to_byte(g), to_byte(b)}});
    }
    if (next_candidate < candidates.size()) return;
    std::array<std::size_t, 4> per_slot{};
    for (const auto& paint : paints)
        for (std::size_t i = 0; i < paint_slots.size(); ++i)
            if (paint.slot == paint_slots[i]) ++per_slot[i];
    gta6master_log::write("Paint catalog: " + std::to_string(candidates.size()) + " candidates, " +
        std::to_string(paints.size()) + " paints (primary " + std::to_string(per_slot[0]) + ", secondary " +
        std::to_string(per_slot[1]) + ", third " + std::to_string(per_slot[2]) + ", secondary alt " +
        std::to_string(per_slot[3]) + ").");
    candidates.clear();
    candidates.shrink_to_fit();
    paint_count.store(paints.size(), std::memory_order_release);
    state.store(paints.empty() ? CatalogState::Failed : CatalogState::Ready, std::memory_order_release);
}

const PaintItem* nearest(std::uint32_t slot, Color c) {
    const PaintItem* best{};
    int best_distance{};
    for (const auto& paint : paints) {
        if (paint.slot != slot) continue;
        const int dr = paint.color.r - c.r, dg = paint.color.g - c.g, db = paint.color.b - c.b;
        const int distance = dr * dr + dg * dg + db * db;
        if (!best || distance < best_distance) {
            best = &paint;
            best_distance = distance;
        }
    }
    return best;
}

// The item in a slot, or -1 when the game cannot say.
std::int64_t read_slot(Entity vehicle, std::uint32_t slot) {
    const auto item = invoke<std::uint32_t>(slot_item, vehicle, std::uint64_t{slot});
    return item == slot ? -1 : std::int64_t{item};
}

// The mod shop's order: the item in the slot off first, then the new one on.
void put(Entity vehicle, std::uint32_t slot, std::uint32_t item) {
    const auto current = read_slot(vehicle, slot);
    if (current == std::int64_t{item}) return;
    if (current > 0) invoke<void>(remove_item, vehicle, static_cast<std::uint64_t>(current));
    invoke<void>(fit_item, vehicle, std::uint64_t{item}, std::uint64_t{0});
}

void remember(Entity vehicle) {
    if (original.vehicle == vehicle) return;
    original = {};
    original.vehicle = vehicle;
    for (std::size_t i = 0; i < paint_slots.size(); ++i) {
        const auto item = read_slot(vehicle, paint_slots[i]);
        original.known[i] = item >= 0;
        original.items[i] = item > 0 ? static_cast<std::uint32_t>(item) : 0;
    }
}

void finish(Text status) {
    const bool quiet = job.from_spawn && status == Text::PaintApplied;
    job = {};
    job_active.store(false, std::memory_order_release);
    // A spawn's own status stays in the footer unless the paint failed.
    if (!quiet) game_features::report_status(status);
}

bool vehicle_alive(Entity vehicle) { return vehicle.IsValid() && invoke<bool>(exists, vehicle); }

void fit_job() {
    const auto* primary = nearest(slot_primary, job.primary);
    const PaintItem* secondary{};
    if (job.paint_secondary) {
        secondary = nearest(slot_secondary, job.secondary);
        if (!secondary) secondary = nearest(slot_secondary_alt, job.secondary);
    }
    if (!primary && !secondary) {
        gta6master_log::write("Paint: no paint in the catalog for the requested slots.");
        finish(Text::PaintNoMatch);
        return;
    }
    remember(job.vehicle);
    if (primary) {
        put(job.vehicle, primary->slot, primary->item);
        job.primary_item = primary->item;
    }
    if (secondary) {
        put(job.vehicle, secondary->slot, secondary->item);
        job.secondary_item = secondary->item;
        job.secondary_slot = secondary->slot;
    }
    if (!job.attempts)
        gta6master_log::write("Paint: primary " + rgb_text(job.primary) + " -> " +
            (primary ? hex(primary->item) + " (" + rgb_text(primary->color) + ")" : std::string("none")) +
            (job.paint_secondary ? ", secondary " + rgb_text(job.secondary) + " -> " +
                (secondary ? hex(secondary->item) + " (" + rgb_text(secondary->color) + ")" : std::string("none")) :
                std::string()) + (job.from_spawn ? " on a spawned vehicle." : "."));
    ++job.attempts;
    job.fitted = true;
    job.check_at = GetTickCount64() + verify_delay_ms;
}

// A slot that cannot be read counts as taken: there is nothing to compare.
bool taken(std::uint32_t slot, std::uint32_t item) {
    if (!item) return true;
    const auto current = read_slot(job.vehicle, slot);
    return current < 0 || current == std::int64_t{item};
}

void tick_job() {
    if (!job.active) return;
    if (!vehicle_alive(job.vehicle)) {
        gta6master_log::write("Paint: the vehicle disappeared before it was painted.");
        finish(Text::PaintVehicleGone);
        return;
    }
    const auto catalog = state.load(std::memory_order_acquire);
    if (catalog == CatalogState::NotLoaded) start_catalog();
    if (catalog == CatalogState::Failed) {
        start_catalog();
        if (state.load(std::memory_order_acquire) == CatalogState::Failed) finish(Text::PaintCatalogFailed);
        return;
    }
    if (catalog != CatalogState::Ready) return;
    if (!job.fitted) {
        fit_job();
        return;
    }
    if (GetTickCount64() < job.check_at) return;
    if (taken(slot_primary, job.primary_item) && taken(job.secondary_slot, job.secondary_item)) {
        gta6master_log::write("Paint confirmed after " + std::to_string(job.attempts) + " attempt(s).");
        finish(Text::PaintApplied);
        return;
    }
    if (job.attempts >= max_fit_attempts) {
        gta6master_log::write("Paint: the game did not take the paint (primary slot holds " +
            hex(static_cast<std::uint32_t>(read_slot(job.vehicle, slot_primary))) +
            "). The vehicle may have no mod component.");
        finish(Text::PaintNotTaken);
        return;
    }
    fit_job(); // A fresh vehicle may not have its mod component yet: try again.
}

void start_job(Entity vehicle, Color primary, Color secondary, bool paint_secondary, bool from_spawn) {
    job = {};
    job.active = true;
    job.from_spawn = from_spawn;
    job.vehicle = vehicle;
    job.primary = primary;
    job.secondary = secondary;
    job.paint_secondary = paint_secondary;
    job_active.store(true, std::memory_order_release);
    if (state.load(std::memory_order_acquire) != CatalogState::Ready) start_catalog();
}

Entity player_vehicle() {
    const auto ped = invoke<Ped>(get_player, 0);
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) return {};
    const auto vehicle = invoke<Entity>(current_vehicle, ped, false);
    return vehicle_alive(vehicle) ? vehicle : Entity{};
}
} // namespace

bool available() noexcept {
    if (!ready()) return false;
    for (const auto hash : {get_player, current_vehicle, exists, slot_item, fit_item, remove_item, item_slot, paint_rgb})
        if (!find_handler(hash)) return false;
    return true;
}
bool busy() noexcept { return job_active.load(std::memory_order_acquire); }
CatalogState catalog_state() noexcept { return state.load(std::memory_order_acquire); }
std::size_t catalog_count() noexcept { return paint_count.load(std::memory_order_acquire); }

bool paint_current(Color primary, Color secondary, bool paint_secondary) {
    if (!available()) return false;
    return game_features::queue_action(Text::ActionQueued, [primary, secondary, paint_secondary] {
        const auto vehicle = player_vehicle();
        if (!vehicle.IsValid()) return Text::VehicleRequired;
        start_job(vehicle, primary, secondary, paint_secondary, false);
        if (state.load(std::memory_order_acquire) == CatalogState::Failed) return Text::PaintCatalogFailed;
        return state.load(std::memory_order_acquire) == CatalogState::Ready ? Text::PaintPending :
            Text::PaintCatalogLoading;
    });
}

bool restore_current() {
    if (!available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const auto vehicle = player_vehicle();
        if (!vehicle.IsValid()) return Text::VehicleRequired;
        if (!(original.vehicle == vehicle)) return Text::PaintNothingToRestore;
        if (job.active && job.vehicle == vehicle) {
            job = {};
            job_active.store(false, std::memory_order_release);
        }
        for (std::size_t i = 0; i < paint_slots.size(); ++i) {
            if (!original.known[i]) continue;
            const auto current = read_slot(vehicle, paint_slots[i]);
            if (current == std::int64_t{original.items[i]}) continue;
            if (current > 0) invoke<void>(remove_item, vehicle, static_cast<std::uint64_t>(current));
            if (original.items[i]) invoke<void>(fit_item, vehicle, std::uint64_t{original.items[i]}, std::uint64_t{0});
        }
        gta6master_log::write("Paint: original paint restored.");
        return Text::PaintRestored;
    });
}

void set_spawn_paint(bool enabled, Color primary, Color secondary, bool paint_secondary) noexcept {
    spawn_primary_rgb.store(pack(primary), std::memory_order_relaxed);
    spawn_secondary_rgb.store(pack(secondary), std::memory_order_relaxed);
    spawn_secondary.store(paint_secondary, std::memory_order_relaxed);
    spawn_enabled.store(enabled, std::memory_order_release);
}

void vehicle_spawned(Entity vehicle) {
    if (!spawn_enabled.load(std::memory_order_acquire) || !available() || !vehicle.IsValid()) return;
    start_job(vehicle, unpack(spawn_primary_rgb.load(std::memory_order_relaxed)),
        unpack(spawn_secondary_rgb.load(std::memory_order_relaxed)), spawn_secondary.load(std::memory_order_relaxed),
        true);
}

void tick() {
    tick_catalog();
    tick_job();
}

void shutdown() {
    job = {};
    job_active.store(false, std::memory_order_release);
    original = {};
}

} // namespace vehicle_paint
