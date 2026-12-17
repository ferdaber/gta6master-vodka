#include "ride_skip.hpp"

#include "cheat_features.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"
#include "script_call.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ride_skip {
namespace {

using i18n::Text;
using native_invoker::Entity;
using native_invoker::Ped;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
// (prompt) -> bool. True when the prompt is NOT on: its handler compares prompt+0x78 with 1 and
// returns "not equal", and false when the prompt does not exist.
constexpr std::uint64_t kIsPromptOff = 0x8BA5CC8DCA89ED52;

constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;
constexpr std::size_t kTypeRecordHash = 0x10;
constexpr std::size_t kTypeRecordProgram = 0x50;
constexpr std::size_t kProgramHashOffset = 0x10;

constexpr ULONGLONG kPollMs = 250;
// The scan for ride services runs only while the player is in a vehicle, a slice per tick.
constexpr ULONGLONG kScanRetryMs = 5000;      // none found yet
constexpr ULONGLONG kScanRefreshMs = 15000;   // some found, but no ride in progress in them
constexpr std::int64_t kSliceMicroseconds = 1500;
constexpr std::size_t kScanLimit = 256u * 1024u * 1024u;
constexpr std::size_t kMaxServices = 32;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};

// Game-script-thread-only state.
std::uintptr_t g_service_record{};
std::vector<std::uintptr_t> g_services;
Latch g_latch;
ULONGLONG g_last_poll{};
bool g_in_vehicle{};
int g_last_gate{-1};

struct Scan {
    bool active{};
    std::vector<std::pair<std::uintptr_t, std::size_t>> regions;
    std::uintptr_t heap_min{};
    std::uintptr_t heap_max{};
    std::size_t region{};
    std::size_t offset{};
    std::size_t total{};
    std::unordered_set<std::uintptr_t> rejected;  // type records of other classes
    std::vector<std::uintptr_t> found;
    ULONGLONG finished{};
} g_scan;
std::vector<std::uint8_t> g_buffer;

void note(const std::string& line) { gta6master_log::write("Auto skip journey: " + line); }

std::string hex(unsigned long long value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", value);
    return text;
}

template <typename T>
bool mem_read(std::uintptr_t address, T& out) noexcept {
    return address >= 0x10000 && (address >> 47) == 0 &&
        !process_memory::read(address, {reinterpret_cast<char*>(&out), sizeof(T)});
}

template <typename T>
bool field(std::uintptr_t object, std::uintptr_t offset, T& out) noexcept {
    return object >= 0x10000 && mem_read(object + kFieldBase + offset, out);
}

// The type record in an object's header, or 0.
std::uintptr_t type_record(std::uintptr_t object) noexcept {
    std::uint64_t header{};
    if ((object & 7u) != 0 || !mem_read(object, header)) return 0;
    const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
    return record >= 0x10000 && (record & 7u) == 0 && (record >> 47) == 0 ? record : 0;
}

bool record_is(std::uintptr_t record, std::uint64_t type_hash, std::uintptr_t& program) noexcept {
    std::uint64_t hash{};
    std::uint32_t program_hash{};
    return mem_read(record + kTypeRecordHash, hash) && hash == type_hash &&
        mem_read(record + kTypeRecordProgram, program) &&
        mem_read(program + kProgramHashOffset, program_hash) && program_hash == kProgramHash;
}

struct Live {
    Snapshot snapshot;
    std::uintptr_t program{};
    std::uintptr_t controller{};
};

// Reads one service from scratch. False when the object is gone or does not look like a service.
// No allocation and no logging: also used inside script_call's argument callback.
bool read_service(std::uintptr_t object, Live& out) noexcept {
    out = {};
    const auto record = type_record(object);
    if (!record || !record_is(record, kServiceTypeHash, out.program)) return false;
    auto& s = out.snapshot;
    std::uintptr_t machine{}, ride{};
    if (!field(object, kServiceKind, s.kind) || !field(object, kServiceBlocked, s.blocked) ||
        !field(object, kServiceController, out.controller) || !field(object, kServiceMachine, machine) ||
        !field(object, kServiceRide, ride) ||
        !field(out.controller, kControllerFlags, s.controller_flags) || !field(machine, kMachineState, s.state))
        return false;
    if (!plausible(s)) return false;
    if (ride) {
        std::uintptr_t ride_program{}, back{};
        const auto ride_record = type_record(ride);
        s.has_ride = ride_record && record_is(ride_record, kRideTypeHash, ride_program) &&
            field(ride, kRidePrompt, s.prompt);
        s.ride_points_back = s.has_ride && field(ride, kRideService, back) && back == object;
    }
    return true;
}

void add_regions(std::uintptr_t space_global) {
    std::uintptr_t base{};
    MEMORY_BASIC_INFORMATION info{};
    if (!space_global || !mem_read(space_global, base) || base < 0x10000 ||
        !VirtualQuery(reinterpret_cast<const void*>(base), &info, sizeof(info))) return;
    const void* allocation = info.AllocationBase;
    for (auto address = reinterpret_cast<std::uintptr_t>(allocation);
         VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) &&
         info.AllocationBase == allocation;) {
        const auto start = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if (info.RegionSize == 0 || start + info.RegionSize <= address) break;
        if (info.State == MEM_COMMIT && (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (info.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0) {
            const std::pair<std::uintptr_t, std::size_t> region{start, info.RegionSize};
            if (std::find(g_scan.regions.begin(), g_scan.regions.end(), region) == g_scan.regions.end()) {
                g_scan.regions.push_back(region);
                g_scan.heap_min = (std::min)(g_scan.heap_min, start);
                g_scan.heap_max = (std::max)(g_scan.heap_max, start + info.RegionSize);
            }
        }
        address = start + info.RegionSize;
    }
}

void start_scan() {
    const auto heap = cheat_features::script_heap();
    g_scan.active = true;
    g_scan.regions.clear();
    g_scan.rejected.clear();
    g_scan.found.clear();
    g_scan.region = g_scan.offset = g_scan.total = 0;
    g_scan.heap_min = static_cast<std::uintptr_t>(-1);
    g_scan.heap_max = 0;
    add_regions(heap.old_space);
    add_regions(heap.young_space);
    std::uintptr_t program{};
    if (g_service_record && !record_is(g_service_record, kServiceTypeHash, program)) g_service_record = 0;
}

void finish_scan() {
    g_scan.active = false;
    g_scan.finished = GetTickCount64();
    g_scan.rejected.clear();
    if (g_scan.found.size() != g_services.size())
        note("found " + std::to_string(g_scan.found.size()) + " ride service(s) in " +
             std::to_string(g_scan.total / (1024 * 1024)) + " MB of script memory.");
    g_services = g_scan.found;
}

void scan_chunk(std::uintptr_t start, std::size_t size) {
    if (process_memory::read(start, {reinterpret_cast<char*>(g_buffer.data()), size})) return;
    for (std::size_t at = 0; at + 8 <= size && g_scan.found.size() < kMaxServices; at += 8) {
        std::uint64_t header{};
        std::memcpy(&header, g_buffer.data() + at, sizeof(header));
        const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
        if (record < 0x10000 || (record & 7u) != 0 || (record >> 47) != 0) continue;
        if (g_service_record) {
            if (record != g_service_record) continue;
        } else {
            // Type records live outside the script heap, so pointers into it are skipped.
            if (record >= g_scan.heap_min && record < g_scan.heap_max) continue;
            if (!g_scan.rejected.insert(record).second) continue;
            std::uintptr_t program{};
            if (!record_is(record, kServiceTypeHash, program)) continue;
            g_service_record = record;
        }
        Live live;
        if (read_service(start + at, live)) g_scan.found.push_back(start + at);
    }
}

void scan_slice() {
    LARGE_INTEGER frequency{}, begin{}, now{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&begin);
    g_buffer.resize(process_memory::max_transfer_size);
    do {
        if (g_scan.region >= g_scan.regions.size() || g_scan.total >= kScanLimit) {
            finish_scan();
            return;
        }
        const auto [start, size] = g_scan.regions[g_scan.region];
        const auto length = (std::min)(g_buffer.size(), size - g_scan.offset);
        scan_chunk(start + g_scan.offset, length);
        g_scan.offset += length;
        g_scan.total += length;
        if (g_scan.offset >= size) {
            ++g_scan.region;
            g_scan.offset = 0;
        }
        QueryPerformanceCounter(&now);
    } while ((now.QuadPart - begin.QuadPart) * 1000000 / frequency.QuadPart < kSliceMicroseconds);
}

bool player_in_vehicle() noexcept {
    const auto ped = native_invoker::invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!ped.IsValid()) return false;
    return native_invoker::invoke<Entity>(kGetVehiclePedIsIn, ped, false).IsValid();
}

const char* describe(Gate gate) noexcept {
    switch (gate) {
    case Gate::NotRiding: return "no ride in progress";
    case Gate::NoPrompt: return "riding, waiting for the Skip Journey prompt";
    case Gate::Blocked: return "riding, the game blocks the skip";
    case Gate::PromptOff: return "riding, the Skip Journey prompt is off";
    case Gate::Skipping: return "the game is skipping the journey";
    case Gate::Ready: return "riding, Skip Journey is available";
    }
    return "?";
}

void start_skip(std::uintptr_t service) {
    const auto context = native_invoker::find_script_context_for_programs({kProgramHash});
    if (!context.context) {
        note("not started: no running script context runs 0e8e47d1.");
        return;
    }
    bool running = false, read = false;
    std::uintptr_t controller = 0;
    // Both run inside the script VM lock: the service is read again there, where the GC cannot move it.
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        Live live;
        if (!read_service(service, live)) { spec.refusal = "the ride service moved or ended"; return false; }
        if (evaluate(live.snapshot, false) != Gate::Ready) {
            spec.refusal = "the skip is no longer available";
            return false;
        }
        controller = live.controller;
        spec.code_offset = kServiceEventFunction;
        spec.program = live.program;
        spec.argc = 2;
        spec.args[0] = service;
        spec.args[1] = kEventSkipPressed;
        return true;
    };
    auto after = [&](bool) noexcept {
        std::uint32_t flags = 0;
        read = field(controller, kControllerFlags, flags);
        running = (flags & kControllerRunning) != 0;
    };
    const auto result = script_call::invoke(context.context, "Auto skip journey", fill, after);
    if (result == script_call::Result::Refused || result == script_call::Result::SlotBusy) {
        note(std::string("put off: ") + script_call::describe(result) + ".");
        g_latch.retry();
        return;
    }
    note(std::string("f_3e4d45(service, 1): ") + script_call::describe(result) + ", skip running: " +
         (!read ? "unknown" : running ? "yes" : "no") + ".");
    if (result == script_call::Result::Ok && running) game_features::report_status(Text::AutoSkipJourneyStarted);
}

void poll(ULONGLONG now) {
    const bool in_vehicle = player_in_vehicle();
    const bool entered = in_vehicle && !g_in_vehicle;
    g_in_vehicle = in_vehicle;
    // Out of the vehicle the ride is over. The service may have moved or gone by then, so its state
    // alone cannot be relied on to clear the latch before the next ride.
    if (!in_vehicle) g_latch = {};

    std::erase_if(g_services, [](std::uintptr_t object) { Live live; return !read_service(object, live); });
    std::uintptr_t service = 0;
    Live ride;
    int rides = 0;
    for (const auto object : g_services) {
        Live live;
        if (!read_service(object, live) || !riding(live.snapshot)) continue;
        service = object;
        ride = live;
        ++rides;
    }

    if (rides == 0 && in_vehicle && !g_scan.active) {
        const auto wait = g_services.empty() ? kScanRetryMs : kScanRefreshMs;
        if (entered || !g_scan.finished || now - g_scan.finished >= wait) start_scan();
    }
    // With no service in hand nothing is known about the ride, so the latch keeps its state.
    if (g_services.empty()) return;
    if (rides > 1) {
        if (g_last_gate != -2) note(std::to_string(rides) + " rides in progress at once: nothing is skipped.");
        g_last_gate = -2;
        return;
    }

    bool prompt_off = true;
    if (rides == 1 && ride.snapshot.prompt)
        prompt_off = native_invoker::invoke<bool>(kIsPromptOff, ride.snapshot.prompt) ||
            native_invoker::last_call_fault() != 0;
    const auto gate = evaluate(ride.snapshot, prompt_off);
    if (static_cast<int>(gate) != g_last_gate) {
        // One line per change, so a log shows which condition held a skip back.
        if (gate != Gate::NotRiding || g_last_gate > 0)
            note(std::string(describe(gate)) + " (kind " + std::to_string(ride.snapshot.kind) + ", blocked " +
                 hex(ride.snapshot.blocked) + ", controller " + hex(ride.snapshot.controller_flags) + ").");
        g_last_gate = static_cast<int>(gate);
    }
    if (g_latch.poll(gate, now)) start_skip(service);
}

void reset() noexcept {
    g_services.clear();
    g_latch = {};
    g_scan.active = false;
    g_scan.finished = 0;
    g_in_vehicle = false;
    g_last_gate = -1;
}

} // namespace

bool available() noexcept {
    return cheat_features::available() && script_call::usable() && native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kGetVehiclePedIsIn) && native_invoker::find_handler(kIsPromptOff);
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(value ? "Auto skip journey: on." : "Auto skip journey: off.");
    return true;
}

void tick() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    if (!enabled() || !available()) {
        if (g_scan.active || g_scan.finished || !g_services.empty() || g_last_gate != -1) reset();
        return;
    }
    const auto now = GetTickCount64();
    if (g_scan.active) scan_slice();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    poll(now);
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    reset();
    g_service_record = 0;
}

} // namespace ride_skip
