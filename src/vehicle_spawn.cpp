#include "vehicle_spawn.hpp"
#include "builtin_cheats.hpp"
#include "fault_guard.hpp"
#include "game_features.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "trainer_features.hpp"
#include "logger.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace vehicle_spawn {
namespace {
using namespace native_invoker;
using i18n::Text;
using trainer_features::Vector3;
constexpr std::uint64_t get_player = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t coordinates = 0x6C660BB25792A0F9, heading = 0x91D0AAF83DCF226A;
constexpr std::uint64_t exists = 0xD1F0E9882BD42914;
constexpr std::uint64_t model_valid = 0xF848F103C6D37271, model_vehicle = 0xD21824F5CAB09D98;
constexpr std::uint64_t model_request = 0x9DB903CF05D701C5, model_loaded = 0x622A2E49ED7C4747;
constexpr std::uint64_t model_release = 0xD742B065B5269106, collision_request = 0xAF2E76B07C5728E9;
constexpr float ahead_distance = 6.0f; // Trailers and trains, in meters.
struct Preset {
    std::uint64_t model;
    const char* internal_name;
    const char* display_name;
    std::size_t category;
};
// Source: data/vehicles.tsv. PS5 categories are joined by full model key at import time.
constexpr Preset presets[]{
#include "vehicle_catalog.inc"
};
constexpr Text categories[]{
    Text::VehicleClassSuper, Text::VehicleClassSports, Text::VehicleClassSportsClassics,
    Text::VehicleClassMuscle, Text::VehicleClassCoupes, Text::VehicleClassSedans,
    Text::VehicleClassCompacts, Text::VehicleClassSUVs, Text::VehicleClassPickups,
    Text::VehicleClassOffRoad, Text::VehicleClassVans, Text::VehicleClassMotorcycles,
    Text::VehicleClassCycles, Text::VehicleClassBoats, Text::VehicleClassHelicopters,
    Text::VehicleClassPlanes, Text::VehicleClassEmergency, Text::VehicleClassMilitary,
    Text::VehicleClassTrucks, Text::VehicleClassService, Text::VehicleClassIndustrial,
    Text::VehicleClassUtility, Text::VehicleClassTrailers, Text::VehicleClassTrains,
    Text::VehicleClassOther
};
bool contains(std::string_view value, std::string_view search) noexcept {
    const auto lower = [](unsigned char ch) { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; };
    return std::search(value.begin(), value.end(), search.begin(), search.end(),
        [lower](unsigned char a, unsigned char b) { return lower(a) == lower(b); }) != value.end();
}

// Scarlett's request extends the PS5 request. See analysis/vehicle-spawn-scarlett.md.
struct alignas(16) Request {
    std::uint64_t model{};
    std::uint32_t random_type{}, reserved0{};
    void* variation{};
    std::uint32_t variation_hash{};
    std::int32_t region{-1};
    Vector3 position{}; // +0x20
    float heading{}, ground_offset{}; // Heading is radians, as in worker 0x02084FA0.
    std::uint8_t flags[0x18]{}; // +0x38 .. +0x4F
    float tuning{}, placement_radius{3.0f};
    std::uint64_t reserved1{};
    std::uint32_t mod_capacity{9}, mod_count{};
    std::uint32_t* mods{}; // +0x68, points at inline_mods even when count == 0.
    std::uint32_t inline_mods[9]{};
    std::uint32_t reserved2[3]{};
    Vector3 rotation{}; // +0xA0
    std::uint32_t script_hash{};
    std::int32_t source_index{-1};
    float extra_tuning{}; // +0xB8: PC worker reads this, outside PS5's 0xB0-byte request.
    std::uint32_t reserved3{};
};
static_assert(sizeof(Request) == 0xC0);
static_assert(offsetof(Request, position) == 0x20 && offsetof(Request, mods) == 0x68);
static_assert(offsetof(Request, inline_mods) == 0x70 && offsetof(Request, extra_tuning) == 0xB8);
struct Pool {
    std::uintptr_t storage{};
    std::uint32_t stride{}, capacity{}, used{}, reserved{};
    std::uintptr_t pages{};
    std::uint64_t free_head{};
    std::uintptr_t slots{};
    std::uint32_t mask{}, padding{};
};
static_assert(sizeof(Pool) == 0x38 && offsetof(Pool, slots) == 0x28);
struct Work {
    Ped ped{};
    std::uint64_t model{};
    Vector3 target{};
    float heading{};
    bool game_placement{};
    ULONGLONG started{}, submitted{}, next_poll{};
    std::uint32_t request_id{};
    Pool pool{};
    std::vector<std::uint32_t> before;
} work;
std::atomic<bool> active{};
bool stopping{};

template<class T> bool read(std::uintptr_t address, T& value) noexcept {
    return game_memory::read(address, value);
}
bool executable(std::uintptr_t rva) noexcept;
std::uintptr_t component_by_type(Entity guid, std::uint32_t type) noexcept {
    const auto base = game_image_base();
    if (!base) return 0;
    const auto entity = [&]() -> std::uintptr_t {
        if (!guid.IsValid() || !executable(0x007BA630)) return 0;
        std::uintptr_t resolved{};
        fault_guard::guarded([&] {
            resolved = reinterpret_cast<std::uintptr_t (*)(const Entity*)>(base + 0x007BA630)(&guid);
        });
        return resolved;
    }();
    std::uint32_t handle{}, count{};
    std::uintptr_t index_table{}, data_table{};
    if (!read(entity ? entity + 0x9C : 0, handle) || (handle & 0x3E0000) != 0x40000 ||
        !read(base + 0x0ABBDFF0, index_table) || !index_table ||
        !read(base + 0x0ABBDfe4, count) || count == 0 || count > 256 || type >= count ||
        !read(base + 0x0ABBE000, data_table) || !data_table) return 0;

    const auto row = static_cast<std::uint64_t>(type) +
        static_cast<std::uint64_t>(count) * (handle & 0x1FFFF);
    if (row > (std::numeric_limits<std::uintptr_t>::max() - index_table) / sizeof(std::uint16_t)) return 0;
    std::uint16_t component_index{};
    if (!read(index_table + static_cast<std::uintptr_t>(row * sizeof(component_index)), component_index) ||
        component_index == 0xFFFF) return 0;

    const auto record = data_table + static_cast<std::uintptr_t>(type) * 16;
    std::uintptr_t page{};
    std::uint64_t stride{};
    if (!read(record, page) || !read(record + 8, stride) || !page || stride == 0 || stride > 0x100000 ||
        component_index > (std::numeric_limits<std::uintptr_t>::max() - page) / stride) return 0;
    return page + static_cast<std::uintptr_t>(component_index * stride);
}
bool executable(std::uintptr_t rva) noexcept {
    const auto base = game_image_base();
    MEMORY_BASIC_INFORMATION info{};
    return base && VirtualQuery(reinterpret_cast<void*>(base + rva), &info, sizeof(info)) &&
        info.State == MEM_COMMIT && info.AllocationBase == reinterpret_cast<void*>(base) &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
bool finite(Vector3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool pool(Pool& result) {
    std::uintptr_t address{};
    return read(game_image_base() + 0x0ABBE8C8, address) && read(address, result) &&
        result.storage && result.slots && result.stride == 0x100 &&
        result.capacity > 0 && result.capacity <= 16384 && result.mask == 0x1FFFF;
}
// A slot's low 17 state bits are all set while it holds an entity; a free slot keeps the
// free-list link there (analysis/vehicle-spawn-scarlett.md). Free slots still hold the stale
// entity they last had, so scanning them feeds the game freed memory.
constexpr bool slot_in_use(std::uint32_t state, std::uint32_t mask) noexcept {
    return (state & mask) == mask;
}
bool slots(const Pool& pool, std::vector<std::uint32_t>& result) {
    result.resize(pool.capacity);
    return game_memory::read(pool.slots, result.data(), result.size() * sizeof(result[0]));
}
std::uint32_t submit(Request* request, int* status) noexcept {
    // All three callbacks are optional; no DLL code/data is retained by the game.
    alignas(16) std::array<std::uintptr_t, 12> callbacks{};
    std::uint32_t id = UINT32_MAX;
    if (!fault_guard::guarded([&] {
            id = reinterpret_cast<std::uint32_t (*)(Request*, const void*, int*)>(
                game_image_base() + 0x04ABE250)(request, callbacks.data(), status);
        })) {
        *status = -1;
        return UINT32_MAX;
    }
    return id;
}
Entity guid(std::uintptr_t entity) noexcept {
    Entity result{};
    if (!fault_guard::guarded([&] {
            reinterpret_cast<void (*)(void*, Entity*, int)>(game_image_base() + 0x002A6520)(
                reinterpret_cast<void*>(entity), &result, 2);
        })) result = {};
    return result;
}
void finish(Text status) {
    if (work.model) invoke<void>(model_release, work.model);
    work = {};
    active.store(false);
    game_features::report_status(status);
}
// Returns -1 if pool changed, 0 while waiting, 1 for a unique new matching vehicle, 2 if ambiguous.
int find_result(Entity& result) {
    Pool current{};
    if (!pool(current) || current.storage != work.pool.storage || current.slots != work.pool.slots ||
        current.capacity != work.pool.capacity) return -1;
    std::vector<std::uint32_t> after;
    if (!slots(current, after)) return -1;
    int found{};
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (after[i] == work.before[i] || !slot_in_use(after[i], current.mask)) continue;
        const auto entity = current.storage + i * current.stride;
        std::uintptr_t archetype{};
        std::uint64_t model{};
        std::uint8_t type{};
        if (!read(entity + 0x30, type) || type != 2 || !read(entity + 0x20, archetype) ||
            !read(archetype ? archetype + 0x60 : 0, model) || model != work.model) continue;
        const auto candidate = guid(entity);
        if (!candidate.IsValid() || !invoke<bool>(exists, candidate)) continue;
        const auto position = invoke<Vector3>(coordinates, candidate, true);
        if (!finite(position) || std::hypot(position.x - work.target.x, position.y - work.target.y,
            position.z - work.target.z) > 20.0f) continue;
        std::uint32_t stable{};
        if (!read(current.slots + i * sizeof(stable), stable) || stable != after[i]) continue;
        result = candidate;
        if (++found > 1) return 2;
    }
    return found;
}
} // namespace

bool available() noexcept {
    if (!ready()) return false;
    for (auto hash : {get_player, coordinates, heading, exists,
            model_valid, model_vehicle, model_request, model_loaded, model_release, collision_request})
        if (!find_handler(hash)) return false;
    return executable(0x04ABE250) && executable(0x002A6520);
}
bool engine_condition(Entity vehicle, float& current, float& maximum) noexcept {
    current = 0.0f;
    maximum = 0.0f;
    const auto component = component_by_type(vehicle, 18);
    std::uint32_t count{};
    std::uintptr_t records{};
    if (!component || component > std::numeric_limits<std::uintptr_t>::max() - 200 ||
        !read(component + 196, count) || count == 0 || count > 16 ||
        !read(component + 200, records) || !records ||
        records > std::numeric_limits<std::uintptr_t>::max() - static_cast<std::uintptr_t>(count) * 20)
        return false;

    std::array<float, 80> values{};
    const auto bytes = static_cast<std::size_t>(count) * 20;
    if (!game_memory::read(records, values.data(), bytes)) return false;

    // Scarlett's pair order is current at +0, maximum at +4. The PC DLL uses the reverse order.
    for (std::uint32_t i = 0; i < count; ++i) {
        // Scarlett type-18 consumers aggregate max(maximum - current, 0) from these fields.
        const float component_maximum = values[i * 5];
        const float component_current = values[i * 5 + 1];
        if (!std::isfinite(component_maximum) || !std::isfinite(component_current) ||
            component_maximum < 0.0f || component_current < 0.0f) return false;
        maximum += component_maximum;
        current += component_current;
    }
    if (!std::isfinite(maximum) || !std::isfinite(current) || maximum <= 0.0f) {
        current = 0.0f;
        maximum = 0.0f;
        return false;
    }
    return true;
}
// The game's placement seats the player and waits for it, which these two classes cannot satisfy.
// Models outside the catalog are let through; builtin_cheats ends a spawn that gets stuck.
bool has_driver_seat(std::uint64_t model) {
    const auto category = category_name(preset_category(find_preset(model)));
    return category != Text::VehicleClassTrailers && category != Text::VehicleClassTrains;
}
// Follows the game's spawn until it ends, then reports the vehicle it created. Seating the
// player leaves it unlocked.
void tick_game_placement() {
    Entity vehicle{};
    switch (builtin_cheats::poll_placed_spawn(vehicle)) {
    case builtin_cheats::PlacedSpawn::Running: return;
    case builtin_cheats::PlacedSpawn::Finished: break;
    default: finish(Text::SpawnUnconfirmed); return;
    }
    if (!vehicle.IsValid() || !invoke<bool>(exists, vehicle)) {
        gta6master_log::write("The game's spawn placement ended without creating a vehicle.");
        finish(Text::SpawnGamePlacementNoPlace);
        return;
    }
    gta6master_log::write("The game's spawn placement created vehicle GUID low=" + std::to_string(vehicle.Low) +
        ", high=" + std::to_string(vehicle.High));
    finish(Text::SpawnGamePlacementDone);
}
bool busy() noexcept { return active.load(); }
std::size_t preset_count() noexcept { return std::size(presets) + 1; }
const char* preset_name(std::size_t index) noexcept {
    return index > 0 && index <= std::size(presets) ? presets[index - 1].display_name : "";
}
const char* preset_internal_name(std::size_t index) noexcept {
    return index > 0 && index <= std::size(presets) ? presets[index - 1].internal_name : "";
}
std::size_t preset_category(std::size_t index) noexcept {
    if (index > 0 && index <= std::size(presets)) return presets[index - 1].category;
    return std::size(categories) - 1;
}
// Every space-separated word must occur in the display or internal name, in any order.
bool preset_matches(std::size_t index, std::string_view search) {
    if (index == 0 || index > std::size(presets)) return false;
    const auto& preset = presets[index - 1];
    std::size_t start = 0;
    while (start < search.size()) {
        const auto end = std::min(search.find(' ', start), search.size());
        const auto word = search.substr(start, end - start);
        if (!word.empty() && !contains(preset.display_name, word) && !contains(preset.internal_name, word))
            return false;
        start = end + 1;
    }
    return true;
}
std::uint64_t preset_model(std::size_t index) noexcept {
    return index > 0 && index <= std::size(presets) ? presets[index - 1].model : 0;
}
std::size_t find_preset(std::uint64_t model) noexcept {
    if (!model) return 0;
    for (std::size_t i = 0; i < std::size(presets); ++i)
        if (presets[i].model == model) return i + 1;
    return 0;
}
std::size_t category_count() noexcept { return std::size(categories); }
Text category_name(std::size_t category) noexcept {
    return categories[category < std::size(categories) ? category : std::size(categories) - 1];
}
bool can_spawn(std::uint64_t model) {
    return model && available() && !busy() && (builtin_cheats::vehicle_available() || !has_driver_seat(model));
}
bool spawn_model(std::uint64_t model) {
    if (!can_spawn(model)) return false;
    return game_features::queue_action(Text::ActionQueued, [model] {
        if (stopping || busy()) return Text::SpawnBusy;
        const auto ped = invoke<Ped>(get_player, 0);
        if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
        if (!invoke<bool>(model_valid, model) || !invoke<bool>(model_vehicle, model))
            return Text::SpawnInvalidModel;
        if (has_driver_seat(model)) {
            Text status{};
            if (!builtin_cheats::start_placed_spawn(model, status)) return status;
            // work.model stays 0: the game's script loads and releases this model, not the trainer.
            work = {};
            work.ped = ped;
            work.game_placement = true;
            work.started = work.submitted = GetTickCount64();
            active.store(true);
            return Text::SpawnGamePlacementStarted;
        }
        const auto position = invoke<Vector3>(coordinates, ped, true);
        const auto angle = invoke<float>(heading, ped);
        if (!finite(position) || !std::isfinite(angle)) return Text::ActionFailed;
        work = {};
        work.ped = ped;
        work.model = model;
        work.heading = angle;
        work.target = {position.x - std::sin(angle) * ahead_distance,
            position.y + std::cos(angle) * ahead_distance, position.z + 1.0f};
        work.started = GetTickCount64();
        active.store(true);
        invoke<void>(model_request, model);
        gta6master_log::write("Vehicle model requested: " + std::to_string(model));
        return Text::SpawnLoading;
    });
}
void tick() {
    if (stopping) return;
    if (!busy()) return;
    const auto now = GetTickCount64();
    if (work.game_placement) { tick_game_placement(); return; }
    if (!(invoke<Ped>(get_player, 0) == work.ped) || !invoke<bool>(exists, work.ped)) {
        finish(work.submitted ? Text::SpawnStoppedAfterSubmit : Text::SpawnCancelled); return;
    }
    if (now - work.started > 20000) {
        finish(work.submitted ? Text::SpawnUnconfirmed : Text::SpawnLoadTimeout); return;
    }
    if (now < work.next_poll) return;
    work.next_poll = now + 100;
    invoke<void>(collision_request, work.target);
    if (!work.submitted) {
        if (!invoke<bool>(model_loaded, work.model)) return;
        if (!pool(work.pool) || !slots(work.pool, work.before)) { finish(Text::SpawnPoolUnavailable); return; }
        Request request{};
        request.model = work.model;
        request.position = work.target;
        request.heading = work.heading;
        request.mods = request.inline_mods;
        request.flags[0x3A - 0x38] = 1;
        request.flags[0x45 - 0x38] = 1;
        int status{};
        const auto id = submit(&request, &status);
        if (status == 1 && id == UINT32_MAX) { work.next_poll = now + 250; return; }
        gta6master_log::write("Vehicle create request=" + std::to_string(id) + ", status=" + std::to_string(status));
        if (status != 5 || id == UINT32_MAX) { finish(Text::SpawnRejected); return; }
        work.request_id = id;
        work.submitted = now;
        game_features::report_status(Text::SpawnSubmitted);
        return; // Never submit again after the game accepts this request.
    }
    Entity result{};
    const auto match = find_result(result);
    if (match < 0) finish(Text::SpawnStoppedAfterSubmit);
    else if (match > 1) {
        gta6master_log::write("Multiple new matching vehicles near destination for request " +
            std::to_string(work.request_id) + "; result attribution is ambiguous.");
        finish(Text::SpawnAmbiguous);
    }
    else if (match == 1) {
        gta6master_log::write("New matching vehicle detected for request " + std::to_string(work.request_id) +
            ": GUID low=" + std::to_string(result.Low) + ", high=" + std::to_string(result.High));
        finish(Text::SpawnDetected);
    }
}
void shutdown() {
    stopping = true;
    if (busy()) finish(work.submitted ? Text::SpawnStoppedAfterSubmit : Text::SpawnCancelled);
}
} // namespace vehicle_spawn
