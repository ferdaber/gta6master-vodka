#include "ride_skip.hpp"

#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"
#include "script_call.hpp"
#include "script_statics.hpp"
#include "fault_guard.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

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
constexpr ULONGLONG kLocateRetryMs = 5000;

std::atomic<bool> g_enabled{};
std::atomic<bool> g_stopping{};

// Game-script-thread-only state.
script_statics::Location g_statics;  // the cheat script's statics in the main story context
ULONGLONG g_locate_failed{};
Latch g_latch;
ULONGLONG g_last_poll{};
int g_last_gate{-1};
const char* g_last_problem{""};      // a literal; compared by address, to log each change once

void note(const std::string& line) { gta6master_log::write("Auto skip journey: " + line); }

std::string hex(unsigned long long value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", value);
    return text;
}

// DIAGNOSTIC BUILD: timings of each step, and every read done two ways to compare their cost.
bool g_direct{};            // read with a guarded memcpy instead of VirtualQuery + ReadProcessMemory
std::uint32_t g_reads{};    // reads in the current step

bool raw_read(std::uintptr_t address, void* out, std::size_t size) noexcept {
    ++g_reads;
    if (g_direct)
        return fault_guard::guarded([&] { std::memcpy(out, reinterpret_cast<const void*>(address), size); });
    return !process_memory::read(address, {static_cast<char*>(out), size});
}

struct Stat {
    std::uint64_t count{}, total{}, max{}, reads{};
    void add(std::uint64_t us, std::uint32_t reads_used) noexcept {
        ++count; total += us; reads += reads_used;
        if (us > max) max = us;
    }
};
enum Phase { kTick, kVehicle, kStatics, kSlowReads, kDirectReads, kPrompt, kPhases };
const char* const kPhaseNames[kPhases] = {"whole tick", "in-vehicle check (2 Natives)", "statics lookup",
    "service reads, VirtualQuery+ReadProcessMemory", "service reads, direct", "prompt Native"};
Stat g_stats[kPhases];
ULONGLONG g_stats_since{};
std::uint32_t g_mismatches{};

std::int64_t qpc() noexcept {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

std::uint64_t micros(std::int64_t since) noexcept {
    static const std::int64_t frequency = [] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    return static_cast<std::uint64_t>((qpc() - since) * 1000000 / frequency);
}

// Times one step: the result of `body` is returned unchanged.
template <typename F>
auto timed(Phase phase, F body) {
    const auto start = qpc();
    const auto reads_before = g_reads;
    auto result = body();
    g_stats[phase].add(micros(start), g_reads - reads_before);
    return result;
}

template <typename T>
bool mem_read(std::uintptr_t address, T& out) noexcept {
    return address >= 0x10000 && (address >> 47) == 0 && raw_read(address, &out, sizeof(T));
}

template <typename T>
bool field(std::uintptr_t object, std::uintptr_t offset, T& out) noexcept {
    return object >= 0x10000 && mem_read(object + kFieldBase + offset, out);
}

class Reader final : public script_context::MemoryReader {
public:
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        return (address >> 47) == 0 && raw_read(address, out, size);
    }
};

// The type record in an object's header, or 0.
std::uintptr_t type_record(std::uintptr_t object) noexcept {
    std::uint64_t header{};
    if ((object & 7u) != 0 || !mem_read(object, header)) return 0;
    const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
    return record >= 0x10000 && (record & 7u) == 0 && (record >> 47) == 0 ? record : 0;
}

bool record_is(std::uintptr_t record, std::uint64_t type_hash, std::uint32_t owner, std::uintptr_t& program) noexcept {
    std::uint64_t hash{};
    std::uint32_t program_hash{};
    return mem_read(record + kTypeRecordHash, hash) && hash == type_hash &&
        mem_read(record + kTypeRecordProgram, program) &&
        mem_read(program + kProgramHashOffset, program_hash) && program_hash == owner;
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
    if (!record || !record_is(record, kServiceTypeHash, kProgramHash, out.program)) return false;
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
        s.has_ride = ride_record && record_is(ride_record, kRideTypeHash, kProgramHash, ride_program) &&
            field(ride, kRidePrompt, s.prompt);
        s.ride_points_back = s.has_ride && field(ride, kRideService, back) && back == object;
    }
    return true;
}

// Follows the game's own references to the ride service: static -> container -> service. Returns a
// literal that says what is wrong, or null. The GC may move both objects, so nothing is kept
// between calls. No allocation and no logging: also used inside script_call's argument callback.
const char* find_service(std::uintptr_t& service, Live& live) noexcept {
    service = 0;
    std::uintptr_t container{}, program{}, object{};
    const auto address = script_statics::address(Reader{}, g_statics, kStaticContainer, sizeof(container));
    if (!address || !mem_read(address, container)) return "the story script's statics could not be read";
    if (!container) return "the story script has not set up its systems yet";
    const auto record = type_record(container);
    if (!record || !record_is(record, kContainerTypeHash, kContainerProgramHash, program))
        return "the static does not hold the expected object";
    if (!field(container, kContainerService, object) || !read_service(object, live))
        return "the ride service could not be read";
    service = object;
    return nullptr;
}

// Finds the main story context again when it ended or was never found.
bool locate_statics(ULONGLONG now) {
    if (script_statics::address(Reader{}, g_statics, kStaticContainer, sizeof(std::uintptr_t))) return true;
    if (g_locate_failed && now - g_locate_failed < kLocateRetryMs) return false;
    // 5b5eeffe is the main story script: it creates the ride service and fills the static.
    const auto context = native_invoker::find_script_context_for_programs(
        {kMainProgramHash, kContainerProgramHash, kProgramHash});
    g_statics = {};
    if (context.context) {
        g_statics = script_statics::locate(Reader{}, context.context, kContainerProgramHash);
        if (g_statics.ok()) {
            g_locate_failed = 0;
            note("using script context id " + std::to_string(context.id) + ".");
            return true;
        }
        note(std::string("statics not found: ") + g_statics.failure + ".");
    }
    g_locate_failed = now;
    return false;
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

void start_skip() {
    bool running = false, read = false;
    std::uintptr_t controller = 0;
    // Both run inside the script VM lock: the service is looked up again there, where the GC cannot
    // move it.
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        Live live;
        std::uintptr_t service = 0;
        if (const char* problem = find_service(service, live)) { spec.refusal = problem; return false; }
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
    const auto result = script_call::invoke(g_statics.context, "Auto skip journey", fill, after);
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
    Live ride;
    auto gate = Gate::NotRiding;
    // On foot there is no ride, and nothing else is read.
    if (timed(kVehicle, [] { return player_in_vehicle(); })) {
        if (!timed(kStatics, [now] { return locate_statics(now); })) return;
        std::uintptr_t service = 0;
        const char* problem = timed(kSlowReads, [&] { return find_service(service, ride); });
        {
            std::uintptr_t service2 = 0;
            Live ride2;
            g_direct = true;
            const char* problem2 = timed(kDirectReads, [&] { return find_service(service2, ride2); });
            g_direct = false;
            if (problem2 != problem || service2 != service || ride2.snapshot.state != ride.snapshot.state) ++g_mismatches;
        }
        if (problem != g_last_problem) {
            note(problem ? std::string(problem) + "." : "ride service found.");
            g_last_problem = problem;
        }
        // Nothing is known about the ride now, so the latch keeps its state.
        if (problem) return;
        const bool prompt_off = !riding(ride.snapshot) || !ride.snapshot.prompt || timed(kPrompt, [&] {
            return native_invoker::invoke<bool>(kIsPromptOff, ride.snapshot.prompt) ||
                native_invoker::last_call_fault() != 0;
        });
        gate = evaluate(ride.snapshot, prompt_off);
    }
    if (static_cast<int>(gate) != g_last_gate) {
        // One line per change, so a log shows which condition held a skip back.
        if (gate != Gate::NotRiding || g_last_gate > 0)
            note(std::string(describe(gate)) + " (kind " + std::to_string(ride.snapshot.kind) + ", blocked " +
                 hex(ride.snapshot.blocked) + ", controller " + hex(ride.snapshot.controller_flags) + ").");
        g_last_gate = static_cast<int>(gate);
    }
    if (g_latch.poll(gate, now)) start_skip();
}

void reset() noexcept {
    g_statics = {};
    g_locate_failed = 0;
    g_latch = {};
    g_last_gate = -1;
    g_last_problem = "";  // so that the first poll logs what it found
    g_last_poll = 0;
}

} // namespace

bool available() noexcept {
    return script_call::usable() && native_invoker::find_handler(kGetPlayerPed) &&
        native_invoker::find_handler(kGetVehiclePedIsIn) && native_invoker::find_handler(kIsPromptOff);
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(value ? "Auto skip journey: on." : "Auto skip journey: off.");
    return true;
}

void report_timings(ULONGLONG now) {
    if (!g_stats_since) g_stats_since = now;
    if (now - g_stats_since < 10000) return;
    std::string line = "timings over " + std::to_string((now - g_stats_since) / 1000) + " s (microseconds):";
    for (int i = 0; i < kPhases; ++i) {
        const auto& s = g_stats[i];
        if (!s.count) continue;
        line += std::string(" | ") + kPhaseNames[i] + ": " + std::to_string(s.count) + "x, avg " +
            std::to_string(s.total / s.count) + ", max " + std::to_string(s.max) + ", total " +
            std::to_string(s.total) + ", reads/call " + std::to_string(s.reads / s.count);
    }
    if (g_mismatches) line += " | MISMATCHES between the two read methods: " + std::to_string(g_mismatches);
    note(line + ".");
    for (auto& s : g_stats) s = {};
    g_mismatches = 0;
    g_stats_since = now;
}

void tick_impl();

void tick() {
    const auto start = qpc();
    tick_impl();
    if (g_stats[kVehicle].count || g_stats[kTick].count) g_stats[kTick].add(micros(start), 0);
    if (enabled()) report_timings(GetTickCount64());
}

void tick_impl() {
    if (g_stopping.load(std::memory_order_acquire)) return;
    if (!enabled() || !available()) {
        if (g_last_poll) reset();
        return;
    }
    const auto now = GetTickCount64();
    if (g_last_poll && now - g_last_poll < kPollMs) return;
    g_last_poll = now;
    poll(now);
}

void shutdown() noexcept {
    g_stopping.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    reset();
}

} // namespace ride_skip
