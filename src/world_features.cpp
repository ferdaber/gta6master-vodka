#include "world_features.hpp"
#include "game_speed_hook.hpp"

#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "process_memory.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace world_features {
namespace {

using i18n::Text;
constexpr std::uint64_t kGetHours = 0x3D4E6E6637D30DF7;
constexpr std::uint64_t kGetMinutes = 0x47DC2440B1E9DDCE;
constexpr std::uint64_t kSetClock = 0x04D21127C5AD3A60;
constexpr std::uint64_t kPauseClock = 0x6D40C881B2E5A6F3;
constexpr std::uint64_t kIsClockPaused = 0xE140157F368C1995;
constexpr std::uint64_t kGetMillisecondsPerGameMinute = 0x9AFE13AD1B3472ED;
constexpr std::uint64_t kSetMillisecondsPerGameMinute = 0xB7253097FB1124C7;
constexpr std::uint64_t kSetTimeScale = 0xAF7AB7A9697D509F;
constexpr std::uint64_t kGetWeather = 0xCBD0EB0DF539864D;
constexpr std::uint64_t kSetWeather = 0x5E2192A205C1C357;
constexpr std::uint64_t kSetWeatherType = 0x01F6A4A5A6E8B0E5;
constexpr std::uint64_t kSetRandomWeatherType = 0x1354C38D91A58041;
constexpr std::uint64_t kSetWindDirection = 0xA0A82DD5D52BBF6E;
constexpr std::uint64_t kClearOverrideWeather = 0x9001C33C7F5C670E;
constexpr std::uint64_t kClearWeatherTypePersist = 0xECE1B51627A201A3;
constexpr std::uint64_t kSetGravityLevel = 0x469B4D7149A5CD26;
constexpr std::uint64_t kSetGamePaused = 0xD74E21B50513F772;
constexpr std::uint64_t kDisableFarArtificialLights = 0x953D811632D7B1D0;
constexpr std::uint64_t kSetCreateRandomCops = 0xFDB2AC92EFD1974D;
constexpr std::uint64_t kSetRandomTrains = 0x817D5675EEA93911;
constexpr std::uint64_t kSetRandomBoats = 0xB1C924780BB2BB92;
constexpr std::uint64_t kSetVehicleDensity = 0x03D84ECC9F9C8B14;
constexpr std::uint64_t kSetRandomVehicleDensity = 0x6F1E15F3E06E2BBB;
constexpr std::uint64_t kSetParkedVehicleDensity = 0xC729E2B501205689;
constexpr std::uint64_t kSetPedDensity = 0x20E10293D13ADD21;
constexpr std::uint64_t kSetScenarioPedDensity = 0x5E3FC76785AA9EBC;
constexpr std::uint64_t kSetAmbientPedDensity = 0x1DF591DA54F2AAC0;

// Globals read by the verified Scarlett clock/weather workers.
// SET_TIME_SCALE stores the script request in one of six request slots; every frame the game
// writes min(slots, 1.0) to the effective scale that the frame timer uses.
constexpr std::uintptr_t kTimeScaleRequestRva = 0x06DD88F4;
constexpr std::uintptr_t kTimeScaleEffectiveRva = 0x06DF5B80;
constexpr std::uintptr_t kWeatherCountRva = 0x0AB45E80;
constexpr std::uintptr_t kWeatherTableRva = 0x0AB45EB8;
constexpr std::uintptr_t kWeatherFrozenRva = 0x0AB461D0;

struct WeatherState {
    std::uint32_t previous{};
    std::uint32_t next{};
    float blend{};
    std::uint8_t frozen{};
};

std::optional<float> g_original_time_scale;
std::optional<float> g_applied_time_scale;
std::optional<bool> g_original_clock_pause;
std::atomic<bool> g_clock_pause_requested{};
std::uint64_t g_world_tick{};
std::uint64_t g_time_scale_next_tick{};
unsigned int g_time_scale_failures{};
std::atomic<bool> g_time_scale_requested{};
std::atomic<float> g_time_scale_target{0.5f};
// A new target is logged and reported once the slider has stopped moving for a moment.
std::optional<ULONGLONG> g_time_scale_report_after;
std::optional<float> g_time_scale_reported_request;
std::optional<std::int32_t> g_original_clock_interval;
std::optional<std::int32_t> g_applied_clock_interval;
std::optional<WeatherState> g_original_weather;
std::atomic<bool> g_weather_hold_enabled{};
std::atomic<std::uint32_t> g_weather_hold_hash{};
std::atomic<ULONGLONG> g_weather_hold_next_apply{};
std::atomic<bool> g_clock_hold_enabled{};
std::atomic<bool> g_clock_hold_requested{};
std::atomic<int> g_clock_hold_hour{};
std::atomic<int> g_clock_hold_minute{};
ULONGLONG g_clock_hold_next_check{};
unsigned int g_clock_hold_failures{};
std::atomic<bool> g_clock_sync_enabled{};
std::atomic<ULONGLONG> g_clock_sync_next_apply{};
std::mutex g_state_mutex;
std::optional<WorldState> g_state;
ULONGLONG g_updated_at{};
std::atomic<bool> g_refresh_pending{};
std::atomic<bool> g_game_paused{};
std::atomic<bool> g_far_lights_disabled{};
constexpr std::size_t kRandomWorldFeatureCount = 3;
std::array<std::atomic<bool>, kRandomWorldFeatureCount> g_random_world_enabled{};
std::array<ULONGLONG, kRandomWorldFeatureCount> g_random_world_last_apply{};
constexpr std::size_t kWorldDensityCount = 3;
std::array<std::atomic<bool>, kWorldDensityCount> g_world_density_enabled{};
std::array<std::atomic<float>, kWorldDensityCount> g_world_density_multiplier{{1.0f, 1.0f, 1.0f}};

bool density_handlers(WorldDensity density) noexcept {
    if (!native_invoker::ready()) return false;
    switch (density) {
    case WorldDensity::Traffic:
        return native_invoker::find_handler(kSetVehicleDensity) &&
            native_invoker::find_handler(kSetRandomVehicleDensity) &&
            native_invoker::find_handler(kSetParkedVehicleDensity);
    case WorldDensity::Pedestrians:
        return native_invoker::find_handler(kSetPedDensity) &&
            native_invoker::find_handler(kSetScenarioPedDensity);
    case WorldDensity::AmbientPedestrians:
        return native_invoker::find_handler(kSetAmbientPedDensity) != nullptr;
    }
    return false;
}

void tick_world_densities() noexcept {
    for (std::size_t index = 0; index < kWorldDensityCount; ++index) {
        if (!g_world_density_enabled[index].load(std::memory_order_acquire)) continue;
        const auto density = static_cast<WorldDensity>(index);
        if (!density_handlers(density)) continue;
        const auto multiplier = g_world_density_multiplier[index].load(std::memory_order_acquire);
        switch (density) {
        case WorldDensity::Traffic:
            native_invoker::invoke<void>(kSetVehicleDensity, multiplier);
            native_invoker::invoke<void>(kSetRandomVehicleDensity, multiplier);
            native_invoker::invoke<void>(kSetParkedVehicleDensity, multiplier);
            break;
        case WorldDensity::Pedestrians:
            native_invoker::invoke<void>(kSetPedDensity, multiplier);
            native_invoker::invoke<void>(kSetScenarioPedDensity, multiplier);
            break;
        case WorldDensity::AmbientPedestrians:
            native_invoker::invoke<void>(kSetAmbientPedDensity, multiplier);
            break;
        }
    }
}

std::uint64_t random_world_hash(RandomWorldFeature feature) noexcept {
    switch (feature) {
    case RandomWorldFeature::Police: return kSetCreateRandomCops;
    case RandomWorldFeature::Trains: return kSetRandomTrains;
    case RandomWorldFeature::Boats: return kSetRandomBoats;
    }
    return 0;
}

void tick_random_world_features() noexcept {
    if (!native_invoker::ready()) return;
    const auto now = GetTickCount64();
    for (std::size_t i = 0; i < kRandomWorldFeatureCount; ++i) {
        if (!g_random_world_enabled[i].load(std::memory_order_acquire)) continue;
        if (g_random_world_last_apply[i] && now - g_random_world_last_apply[i] < 750) continue;
        const auto hash = random_world_hash(static_cast<RandomWorldFeature>(i));
        if (native_invoker::find_handler(hash)) native_invoker::invoke<void>(hash, false);
        g_random_world_last_apply[i] = now;
    }
}

template<typename T>
bool read_value(std::uintptr_t address, T& value) {
    return game_memory::read(address, value);
}

bool time_scale_matches(float actual, float expected) noexcept {
    return std::isfinite(actual) && std::isfinite(expected) && std::fabs(actual - expected) <= 0.004f;
}

bool read_time_scale(float& value) noexcept {
    const auto base = native_invoker::game_image_base();
    return base && read_value(base + kTimeScaleRequestRva, value) && std::isfinite(value) && value > 0.0f;
}

bool read_effective_time_scale(float& value) noexcept {
    const auto base = native_invoker::game_image_base();
    return base && read_value(base + kTimeScaleEffectiveRva, value) && std::isfinite(value) && value > 0.0f;
}

std::string format_scale(float value) {
    char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    return buffer;
}

void release_time_scale() noexcept {
    g_original_time_scale.reset();
    g_applied_time_scale.reset();
    g_time_scale_next_tick = 0;
    g_time_scale_failures = 0;
    g_time_scale_report_after.reset();
    g_time_scale_reported_request.reset();
}

// Restores the value the game had before the first override, but only while the game still
// holds the value this feature applied. Always releases ownership.
bool restore_time_scale_if_owned() noexcept {
    if (!g_original_time_scale || !g_applied_time_scale) {
        release_time_scale();
        return true;
    }
    const auto original = *g_original_time_scale;
    const auto applied = *g_applied_time_scale;
    release_time_scale();

    float current{};
    if (!read_time_scale(current)) return false;
    if (!time_scale_matches(current, applied)) {
        gta6master_log::write("Game speed was changed by the game (" + format_scale(current) +
            "); its value was kept instead of restoring " + format_scale(original) + ".");
        return true;
    }
    native_invoker::invoke<void>(kSetTimeScale, original);
    return read_time_scale(current) && time_scale_matches(current, original);
}

void stop_time_scale(Text status) noexcept {
    g_time_scale_requested.store(false, std::memory_order_release);
    restore_time_scale_if_owned();
    game_features::report_status(status);
}

void tick_time_scale() noexcept {
    ++g_world_tick;
    if (!g_time_scale_requested.load(std::memory_order_acquire)) {
        if (!g_original_time_scale) return;
        const bool restored = restore_time_scale_if_owned();
        gta6master_log::write(restored ? "Game speed turned off; the previous value was restored when still owned." :
            "Game speed turned off, but restoring the previous value could not be confirmed.");
        game_features::report_status(restored ? Text::GameSpeedRestored : Text::ActionFailed);
        return;
    }
    if (!time_scale_available()) return;

    // Above 1 the game time scale stays at 1; the menu thread applies the rest through the hook.
    const auto requested = std::clamp(g_time_scale_target.load(std::memory_order_acquire), kMinTimeScale, time_scale_max());
    const auto target = std::min(requested, kMaxNativeTimeScale);
    const bool target_changed = !g_applied_time_scale || !time_scale_matches(*g_applied_time_scale, target);
    const auto now = GetTickCount64();
    if (!g_time_scale_reported_request || !time_scale_matches(*g_time_scale_reported_request, requested)) {
        g_time_scale_reported_request = requested;
        g_time_scale_report_after = now + 500;
    }
    if (g_time_scale_report_after && now >= *g_time_scale_report_after && !target_changed) {
        g_time_scale_report_after.reset();
        float effective{};
        const bool effective_read = read_effective_time_scale(effective);
        gta6master_log::write("Game speed set to " + format_scale(requested) + "x (game time scale " +
            format_scale(target) + "x, original " + format_scale(g_original_time_scale.value_or(0.0f)) +
            "x; frame timer factor " + format_scale(std::max(requested, 1.0f)) + "x); effective time scale " +
            (effective_read ? format_scale(effective) + "x." : "could not be read."));
        if (effective_read && effective + 0.004f < target)
            gta6master_log::write("Another game system holds a slower speed, so the game uses that one.");
        game_features::report_status(requested > kMaxNativeTimeScale ? Text::GameSpeedFastApplied : Text::TimeScaleApplied);
    }
    if (!target_changed && g_world_tick < g_time_scale_next_tick) return;
    g_time_scale_next_tick = g_world_tick + 30;

    const auto fail = [] {
        if (++g_time_scale_failures < 64) return;
        gta6master_log::write("Game speed turned off after 64 consecutive readback failures.");
        stop_time_scale(Text::ActionFailed);
    };

    float current{};
    if (!read_time_scale(current)) {
        fail();
        return;
    }
    if (!target_changed && time_scale_matches(current, target)) {
        g_time_scale_failures = 0;
        return;
    }

    // A value above 1 is a leftover (the game ignores it), so restore normal speed instead.
    if (!g_original_time_scale) g_original_time_scale = std::min(current, 1.0f);
    native_invoker::invoke<void>(kSetTimeScale, target);
    float stored{};
    if (!read_time_scale(stored)) {
        fail();
        return;
    }
    if (!time_scale_matches(stored, target)) {
        if (!target_changed) {
            fail();
            return;
        }
        // The game's worker clamps the request: it stored a different value than asked for.
        gta6master_log::write("Game speed request was not accepted by the game: requested " + format_scale(target) +
            "x, stored " + format_scale(stored) + "x. Game speed turned off.");
        g_applied_time_scale = stored;
        stop_time_scale(Text::GameSpeedRejected);
        return;
    }
    g_time_scale_failures = 0;
    if (target_changed) {
        g_applied_time_scale = target;
        return;
    }
    g_time_scale_next_tick = g_world_tick + 300;
    gta6master_log::write("Game speed re-applied after the game changed its value to " + format_scale(current) + "x.");
}

bool restore_clock_pause_if_owned() noexcept {
    if (!g_original_clock_pause) return true;
    if (!clock_pause_available()) return false;
    const bool current = native_invoker::invoke<bool>(kIsClockPaused);
    if (!current) {
        g_original_clock_pause.reset();
        return true;
    }
    native_invoker::invoke<void>(kPauseClock, *g_original_clock_pause);
    if (native_invoker::invoke<bool>(kIsClockPaused) != *g_original_clock_pause) return false;
    g_original_clock_pause.reset();
    return true;
}

bool valid_clock_interval(std::int32_t milliseconds) noexcept {
    return milliseconds >= 1 && milliseconds <= 600000;
}

bool restore_clock_speed_if_owned() noexcept {
    if (!g_original_clock_interval || !g_applied_clock_interval) {
        g_original_clock_interval.reset();
        g_applied_clock_interval.reset();
        return true;
    }

    const auto current = native_invoker::invoke<std::int32_t>(kGetMillisecondsPerGameMinute);
    if (current != *g_applied_clock_interval) {
        g_original_clock_interval.reset();
        g_applied_clock_interval.reset();
        return true;
    }

    native_invoker::invoke<void>(kSetMillisecondsPerGameMinute, *g_original_clock_interval);
    const auto restored = native_invoker::invoke<std::int32_t>(kGetMillisecondsPerGameMinute);
    if (restored != *g_original_clock_interval) return false;
    g_original_clock_interval.reset();
    g_applied_clock_interval.reset();
    return true;
}

std::vector<std::uint32_t> loaded_weather_types() {
    const auto base = native_invoker::game_image_base();
    std::uint32_t count{};
    std::uintptr_t table{};
    if (!base || !read_value(base + kWeatherCountRva, count) || count > 512 ||
        !read_value(base + kWeatherTableRva, table) || !table) return {};
    std::vector<std::uint32_t> hashes;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t hash{};
        if (!read_value(table + i * 0x38, hash)) return {};
        if (hash && std::find(hashes.begin(), hashes.end(), hash) == hashes.end()) hashes.push_back(hash);
    }
    return hashes;
}

constexpr std::uint32_t joaat(const char* name) {
    std::uint32_t hash{};
    for (; *name; ++name) {
        hash += static_cast<unsigned char>(*name);
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    hash += hash << 15;
    return hash;
}

} // namespace

bool clock_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kGetHours) &&
        native_invoker::find_handler(kGetMinutes) && native_invoker::find_handler(kSetClock);
}

bool clock_hold_enabled() noexcept {
    return g_clock_hold_requested.load(std::memory_order_acquire);
}

bool clock_sync_available() noexcept {
    return clock_available();
}

bool clock_sync_enabled() noexcept {
    return g_clock_sync_enabled.load(std::memory_order_acquire);
}

bool set_clock_sync_enabled(bool enabled) noexcept {
    if (enabled && !clock_sync_available()) return false;
    if (enabled) {
        g_clock_hold_enabled.store(false, std::memory_order_release);
        g_clock_hold_requested.store(false, std::memory_order_release);
    }
    g_clock_sync_enabled.store(enabled, std::memory_order_release);
    if (!enabled) g_clock_sync_next_apply.store(0, std::memory_order_release);
    return true;
}

bool clock_pause_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kPauseClock) &&
        native_invoker::find_handler(kIsClockPaused);
}

bool clock_pause_enabled() noexcept {
    return g_clock_pause_requested.load(std::memory_order_acquire);
}

bool clock_speed_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kGetMillisecondsPerGameMinute) &&
        native_invoker::find_handler(kSetMillisecondsPerGameMinute);
}

bool time_scale_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetTimeScale);
}

bool weather_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kGetWeather) &&
        native_invoker::find_handler(kSetWeather);
}

void refresh() {
    if (!native_invoker::ready() || g_refresh_pending.exchange(true)) return;
    if (!native_invoker::queue([] {
        WorldState result;
        if (clock_available()) {
            result.hour = native_invoker::invoke<int>(kGetHours);
            result.minute = native_invoker::invoke<int>(kGetMinutes);
        }
        if (clock_speed_available()) {
            const auto interval = native_invoker::invoke<std::int32_t>(kGetMillisecondsPerGameMinute);
            if (valid_clock_interval(interval)) result.milliseconds_per_game_minute = interval;
        }
        if (weather_available()) result.weather_types = loaded_weather_types();
        {
            std::lock_guard lock(g_state_mutex);
            g_state = std::move(result);
            g_updated_at = GetTickCount64();
        }
        g_refresh_pending.store(false);
    })) g_refresh_pending.store(false);
}

std::optional<WorldState> state() {
    std::lock_guard lock(g_state_mutex);
    if (!native_invoker::ready() || GetTickCount64() - g_updated_at > 2000) return std::nullopt;
    return g_state;
}

bool set_clock(int hour, int minute) {
    if (!clock_available() || hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;
    return game_features::queue_action(Text::ActionQueued, [hour, minute] {
        native_invoker::invoke<void>(kSetClock, hour, minute, 0, false);
        const auto actual_hour = native_invoker::invoke<int>(kGetHours);
        const auto actual_minute = native_invoker::invoke<int>(kGetMinutes);
        if (actual_hour != hour || actual_minute != minute) return Text::ActionFailed;
        if (g_clock_hold_enabled.load(std::memory_order_acquire)) {
            g_clock_hold_hour.store(hour, std::memory_order_release);
            g_clock_hold_minute.store(minute, std::memory_order_release);
        }
        return Text::ClockApplied;
    });
}

bool set_clock_hold(bool enabled, int hour, int minute) {
    if (!clock_available() || (enabled && (hour < 0 || hour > 23 || minute < 0 || minute > 59))) return false;
    if (enabled) set_clock_sync_enabled(false);
    g_clock_hold_requested.store(enabled, std::memory_order_release);
    const bool queued = game_features::queue_action(Text::ActionQueued, [enabled, hour, minute] {
        if (!enabled) {
            g_clock_hold_enabled.store(false, std::memory_order_release);
            g_clock_hold_failures = 0;
            return Text::ClockHoldDisabled;
        }

        native_invoker::invoke<void>(kSetClock, hour, minute, 0, false);
        const auto actual_hour = native_invoker::invoke<int>(kGetHours);
        const auto actual_minute = native_invoker::invoke<int>(kGetMinutes);
        if (actual_hour != hour || actual_minute != minute) {
            g_clock_hold_enabled.store(false, std::memory_order_release);
            g_clock_hold_requested.store(false, std::memory_order_release);
            gta6master_log::write("Clock hold was not enabled because SET_CLOCK_TIME readback differed. requested=" +
                std::to_string(hour) + ":" + std::to_string(minute) + ", actual=" +
                std::to_string(actual_hour) + ":" + std::to_string(actual_minute));
            return Text::ClockHoldFailed;
        }

        g_clock_hold_hour.store(hour, std::memory_order_release);
        g_clock_hold_minute.store(minute, std::memory_order_release);
        g_clock_hold_failures = 0;
        g_clock_hold_next_check = GetTickCount64() + 750;
        g_clock_hold_enabled.store(true, std::memory_order_release);
        gta6master_log::write("Clock hold enabled at " + std::to_string(hour) + ":" + std::to_string(minute) + ".");
        return Text::ClockHoldEnabled;
    });
    if (!queued) g_clock_hold_requested.store(g_clock_hold_enabled.load(std::memory_order_acquire),
        std::memory_order_release);
    return queued;
}

bool set_clock_paused(bool paused) {
    if (!clock_pause_available()) return false;
    const bool previous_request = g_clock_pause_requested.exchange(paused, std::memory_order_acq_rel);
    const auto queued = game_features::queue_action(Text::ActionQueued, [paused] {
        if (paused) {
            const bool current = native_invoker::invoke<bool>(kIsClockPaused);
            if (!g_original_clock_pause) g_original_clock_pause = current;
            native_invoker::invoke<void>(kPauseClock, true);
            const bool confirmed = native_invoker::invoke<bool>(kIsClockPaused);
            if (!confirmed) {
                if (g_original_clock_pause)
                    native_invoker::invoke<void>(kPauseClock, *g_original_clock_pause);
                g_original_clock_pause.reset();
                g_clock_pause_requested.store(false, std::memory_order_release);
                gta6master_log::write("Clock pause request failed Native readback.");
                return Text::ClockPauseFailed;
            }
            gta6master_log::write("Clock pause enabled and Native readback confirmed.");
            return Text::ClockPauseEnabled;
        }

        const bool restored = restore_clock_pause_if_owned();
        g_clock_pause_requested.store(false, std::memory_order_release);
        if (!restored) {
            gta6master_log::write("Clock pause restoration could not be confirmed.");
            return Text::ClockPauseFailed;
        }
        gta6master_log::write("Clock pause disabled and previous state restored when still owned.");
        return Text::ClockPauseDisabled;
    });
    if (!queued) g_clock_pause_requested.store(previous_request, std::memory_order_release);
    return queued;
}

void tick() {
    tick_time_scale();
    tick_random_world_features();
    tick_world_densities();
    const auto now = GetTickCount64();
    if (g_weather_hold_enabled.load(std::memory_order_acquire) &&
        now >= g_weather_hold_next_apply.load(std::memory_order_acquire)) {
        const auto hash = g_weather_hold_hash.load(std::memory_order_acquire);
        if (hash && native_invoker::find_handler(kSetWeatherType)) {
            native_invoker::invoke<void>(kSetWeatherType, hash, true, true, false, 0.0f, false, true);
            g_weather_hold_next_apply.store(now + 750, std::memory_order_release);
        } else {
            set_weather_hold_enabled(false, 0);
            gta6master_log::write("Weather hold stopped because its selected type or Native handler is unavailable.");
        }
    }
    const auto next_sync = g_clock_sync_next_apply.load(std::memory_order_acquire);
    if (g_clock_sync_enabled.load(std::memory_order_acquire) && now >= next_sync) {
        g_clock_sync_next_apply.store(now + 750, std::memory_order_release);
        SYSTEMTIME local_time{};
        GetLocalTime(&local_time);
        if (clock_available()) {
            native_invoker::invoke<void>(kSetClock, static_cast<std::int32_t>(local_time.wHour),
                static_cast<std::int32_t>(local_time.wMinute), static_cast<std::int32_t>(local_time.wSecond), false);
        } else {
            g_clock_sync_enabled.store(false, std::memory_order_release);
            g_clock_sync_next_apply.store(0, std::memory_order_release);
            gta6master_log::write("Clock synchronization stopped because a required clock Native handler became unavailable.");
        }
    }
    if (!g_clock_hold_enabled.load(std::memory_order_acquire)) return;
    if (!clock_available()) {
        g_clock_hold_enabled.store(false, std::memory_order_release);
        g_clock_hold_requested.store(false, std::memory_order_release);
        gta6master_log::write("Clock hold stopped because a required clock Native handler became unavailable.");
        return;
    }
    if (now < g_clock_hold_next_check) return;
    g_clock_hold_next_check = now + 750;

    const auto hour = g_clock_hold_hour.load(std::memory_order_acquire);
    const auto minute = g_clock_hold_minute.load(std::memory_order_acquire);
    const auto actual_hour = native_invoker::invoke<int>(kGetHours);
    const auto actual_minute = native_invoker::invoke<int>(kGetMinutes);
    if (actual_hour < 0 || actual_hour > 23 || actual_minute < 0 || actual_minute > 59) {
        if (++g_clock_hold_failures >= 64) {
            g_clock_hold_enabled.store(false, std::memory_order_release);
            g_clock_hold_requested.store(false, std::memory_order_release);
            gta6master_log::write("Clock hold disabled after 64 invalid clock reads.");
        }
        return;
    }
    if (actual_hour == hour && actual_minute == minute) {
        g_clock_hold_failures = 0;
        return;
    }

    native_invoker::invoke<void>(kSetClock, hour, minute, 0, false);
    const auto confirmed_hour = native_invoker::invoke<int>(kGetHours);
    const auto confirmed_minute = native_invoker::invoke<int>(kGetMinutes);
    if (confirmed_hour == hour && confirmed_minute == minute) {
        g_clock_hold_failures = 0;
        return;
    }
    if (++g_clock_hold_failures >= 64) {
        g_clock_hold_enabled.store(false, std::memory_order_release);
        g_clock_hold_requested.store(false, std::memory_order_release);
        gta6master_log::write("Clock hold disabled after 64 failed Native readbacks.");
    }
}

bool set_clock_speed(float multiplier) {
    if (!clock_speed_available() || !std::isfinite(multiplier) || multiplier < 0.1f || multiplier > 30.0f)
        return false;
    return game_features::queue_action(Text::ActionQueued, [multiplier] {
        const auto current = native_invoker::invoke<std::int32_t>(kGetMillisecondsPerGameMinute);
        if (!valid_clock_interval(current)) {
            gta6master_log::write("Clock speed request rejected an invalid current interval=" +
                std::to_string(current));
            return Text::ActionFailed;
        }
        if (g_applied_clock_interval && current != *g_applied_clock_interval) {
            g_original_clock_interval.reset();
            g_applied_clock_interval.reset();
            gta6master_log::write("Clock speed ownership released because the game changed the interval to " +
                std::to_string(current) + ".");
            return Text::ClockSpeedChangedByGame;
        }

        if (!g_original_clock_interval) g_original_clock_interval = current;
        const auto requested = static_cast<std::int32_t>(std::clamp(
            std::lround(static_cast<double>(*g_original_clock_interval) / multiplier), 1L, 600000L));
        native_invoker::invoke<void>(kSetMillisecondsPerGameMinute, requested);
        const auto actual = native_invoker::invoke<std::int32_t>(kGetMillisecondsPerGameMinute);
        if (actual != requested) {
            g_original_clock_interval.reset();
            g_applied_clock_interval.reset();
            gta6master_log::write("Clock speed Native readback did not match the requested interval. requested=" +
                std::to_string(requested) + ", actual=" + std::to_string(actual));
            return Text::ActionFailed;
        }
        g_applied_clock_interval = requested;
        gta6master_log::write("Clock speed applied using SET_MILLISECONDS_PER_GAME_MINUTE. interval=" +
            std::to_string(actual) + " ms/game-minute, multiplier=" + std::to_string(multiplier));
        return Text::ClockSpeedApplied;
    });
}

bool restore_clock_speed() {
    if (!clock_speed_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        if (!g_original_clock_interval) return Text::ClockSpeedRestored;
        if (restore_clock_speed_if_owned()) return Text::ClockSpeedRestored;
        return Text::ActionFailed;
    });
}

bool time_scale_enabled() noexcept {
    return g_time_scale_requested.load(std::memory_order_acquire);
}

bool set_time_scale_enabled(bool enabled) noexcept {
    if (enabled && !time_scale_available()) return false;
    const bool previous = g_time_scale_requested.exchange(enabled, std::memory_order_acq_rel);
    if (previous != enabled)
        gta6master_log::write(std::string("Game speed ") + (enabled ? "requested at " +
            format_scale(time_scale_target()) + "x." : "switch turned off."));
    return true;
}

float time_scale_target() noexcept {
    return g_time_scale_target.load(std::memory_order_acquire);
}

void set_time_scale_target(float scale) noexcept {
    if (!std::isfinite(scale)) return;
    // Clamped to the hook's limit at use, so a saved speed above 1 survives until the hook is ready.
    g_time_scale_target.store(std::clamp(scale, kMinTimeScale, kMaxTimeScale), std::memory_order_release);
}

float time_scale_max() noexcept {
    return native_invoker::ready() && game_speed_hook::available() ? kMaxTimeScale : kMaxNativeTimeScale;
}

bool sync_time_scale_hook() noexcept {
    float factor = 1.0f;
    if (time_scale_enabled() && native_invoker::ready() && game_speed_hook::available())
        factor = std::clamp(time_scale_target(), 1.0f, kMaxTimeScale);
    const auto previous = game_speed_hook::factor();
    if (factor == previous) return true;
    if (game_speed_hook::set_factor(factor)) {
        if ((previous > 1.0f) != (factor > 1.0f))
            gta6master_log::write(factor > 1.0f ? "Frame timer hook active for game speeds above 1x." :
                "Frame timer hook back at 1x.");
        return true;
    }
    gta6master_log::write(std::string("The frame timer hook could not be installed (") + game_speed_hook::last_error() +
        "); game speed reset to 1x.");
    set_time_scale_target(1.0f);
    return false;
}

bool set_weather(std::uint32_t hash) {
    if (!weather_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [hash] {
        const auto types = loaded_weather_types();
        if (std::find(types.begin(), types.end(), hash) == types.end()) return Text::WeatherUnavailable;
        if (!g_original_weather) {
            WeatherState original;
            native_invoker::invoke<void>(kGetWeather, &original.previous, &original.next, &original.blend);
            if (!std::isfinite(original.blend) ||
                !read_value(native_invoker::game_image_base() + kWeatherFrozenRva, original.frozen)) return Text::ActionFailed;
            g_original_weather = original;
        }
        native_invoker::invoke<void>(kSetWeather, hash, hash, 0.0f, true);
        return Text::WeatherApplied;
    });
}

bool restore_weather() {
    if (!weather_available()) return false;
    set_weather_hold_enabled(false, 0);
    return game_features::queue_action(Text::ActionQueued, [] {
        if (g_original_weather) {
            const auto& original = *g_original_weather;
            native_invoker::invoke<void>(kSetWeather, original.previous, original.next, original.blend, original.frozen != 0);
        }
        g_original_weather.reset();
        return Text::ModifiersRestored;
    });
}

bool weather_hold_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetWeatherType);
}

bool weather_hold_enabled() noexcept {
    return g_weather_hold_enabled.load(std::memory_order_acquire);
}

bool set_weather_hold_enabled(bool enabled, std::uint32_t hash) noexcept {
    if (enabled && (!hash || !weather_hold_available())) return false;
    g_weather_hold_hash.store(enabled ? hash : 0, std::memory_order_release);
    g_weather_hold_next_apply.store(0, std::memory_order_release);
    g_weather_hold_enabled.store(enabled, std::memory_order_release);
    return true;
}

bool wind_direction_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetWindDirection);
}

bool set_wind_direction(float direction) {
    if (!wind_direction_available() || !std::isfinite(direction) || direction < 0.0f || direction > 6.28f)
        return false;
    return game_features::queue_action(Text::ActionQueued, [direction] {
        native_invoker::invoke<void>(kSetWindDirection, direction);
        return Text::ActionSent;
    });
}

bool random_weather_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetRandomWeatherType);
}

bool set_random_weather() {
    if (!random_weather_available()) return false;
    set_weather_hold_enabled(false, 0);
    return game_features::queue_action(Text::ActionQueued, [] {
        if (!g_original_weather && weather_available()) {
            WeatherState original;
            native_invoker::invoke<void>(kGetWeather, &original.previous, &original.next, &original.blend);
            if (std::isfinite(original.blend) &&
                read_value(native_invoker::game_image_base() + kWeatherFrozenRva, original.frozen))
                g_original_weather = original;
        }
        native_invoker::invoke<void>(kSetRandomWeatherType, false, false);
        return Text::ActionSent;
    });
}

bool clear_weather_override_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kClearOverrideWeather) &&
        native_invoker::find_handler(kClearWeatherTypePersist);
}

bool clear_weather_override() {
    if (!clear_weather_override_available()) return false;
    set_weather_hold_enabled(false, 0);
    return game_features::queue_action(Text::ActionQueued, [] {
        native_invoker::invoke<void>(kClearOverrideWeather);
        native_invoker::invoke<void>(kClearWeatherTypePersist);
        g_original_weather.reset();
        return Text::ActionSent;
    });
}

bool gravity_level_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetGravityLevel);
}

bool set_gravity_level(std::int32_t level) {
    if (level < 0 || level > 3 || !gravity_level_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [level] {
        native_invoker::invoke<void>(kSetGravityLevel, level);
        return Text::ActionSent;
    });
}

Text weather_name(std::uint32_t hash) noexcept {
    switch (hash) {
        case joaat("sunny"): case joaat("clear"): case joaat("extrasunny"): return Text::WeatherClear;
        case joaat("clouds"): case joaat("cloudy"): return Text::WeatherClouds;
        case joaat("overcast"): return Text::WeatherOvercast;
        case joaat("rain"): case joaat("drizzle"): return Text::WeatherRain;
        case joaat("thunder"): case joaat("thunderstorm"): return Text::WeatherThunder;
        case joaat("fog"): case joaat("foggy"): case joaat("misty"): return Text::WeatherFog;
        case joaat("snow"): case joaat("snowlight"): case joaat("blizzard"): case joaat("xmas"): return Text::WeatherSnow;
        case joaat("hurricane"): return Text::WeatherHurricane;
        default: return Text::WeatherOther;
    }
}

bool random_world_feature_available(RandomWorldFeature feature) noexcept {
    const auto hash = random_world_hash(feature);
    return hash && native_invoker::ready() && native_invoker::find_handler(hash);
}

bool random_world_feature_enabled(RandomWorldFeature feature) noexcept {
    const auto index = static_cast<std::size_t>(feature);
    return index < kRandomWorldFeatureCount && g_random_world_enabled[index].load(std::memory_order_acquire);
}

bool set_random_world_feature_enabled(RandomWorldFeature feature, bool enabled) {
    const auto index = static_cast<std::size_t>(feature);
    if (index >= kRandomWorldFeatureCount || !random_world_feature_available(feature)) return false;
    const auto hash = random_world_hash(feature);
    return game_features::queue_action(Text::ActionQueued, [index, hash, enabled] {
        g_random_world_enabled[index].store(enabled, std::memory_order_release);
        native_invoker::invoke<void>(hash, !enabled);
        g_random_world_last_apply[index] = enabled ? GetTickCount64() : 0;
        return Text::ActionSent;
    });
}

bool world_density_available(WorldDensity density) noexcept { return density_handlers(density); }

bool world_density_enabled(WorldDensity density) noexcept {
    const auto index = static_cast<std::size_t>(density);
    return index < kWorldDensityCount && g_world_density_enabled[index].load(std::memory_order_acquire);
}

void set_world_density_enabled(WorldDensity density, bool enabled) noexcept {
    const auto index = static_cast<std::size_t>(density);
    if (index < kWorldDensityCount) g_world_density_enabled[index].store(enabled, std::memory_order_release);
}

void set_world_density_multiplier(WorldDensity density, float multiplier) noexcept {
    const auto index = static_cast<std::size_t>(density);
    if (index < kWorldDensityCount && std::isfinite(multiplier))
        g_world_density_multiplier[index].store(std::clamp(multiplier, 0.0f, 3.0f), std::memory_order_release);
}

bool game_pause_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kSetGamePaused);
}

bool game_paused() noexcept { return g_game_paused.load(std::memory_order_acquire); }

bool set_game_paused(bool paused) {
    if (!game_pause_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [paused] {
        native_invoker::invoke<void>(kSetGamePaused, paused);
        g_game_paused.store(paused, std::memory_order_release);
        return Text::ActionSent;
    });
}

bool far_lights_available() noexcept {
    return native_invoker::ready() && native_invoker::find_handler(kDisableFarArtificialLights);
}

bool far_lights_disabled() noexcept {
    return g_far_lights_disabled.load(std::memory_order_acquire);
}

bool set_far_lights_disabled(bool disabled) {
    if (!far_lights_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [disabled] {
        native_invoker::invoke<void>(kDisableFarArtificialLights, disabled);
        g_far_lights_disabled.store(disabled, std::memory_order_release);
        return Text::ActionSent;
    });
}

void restore_temporary_settings() {
    set_weather_hold_enabled(false, 0);
    g_clock_sync_enabled.store(false, std::memory_order_release);
    g_clock_sync_next_apply.store(0, std::memory_order_release);
    g_clock_hold_enabled.store(false, std::memory_order_release);
    g_clock_hold_requested.store(false, std::memory_order_release);
    g_clock_hold_failures = 0;
    for (auto& enabled : g_world_density_enabled) enabled.store(false, std::memory_order_release);
    if (g_game_paused.exchange(false, std::memory_order_acq_rel) &&
        native_invoker::find_handler(kSetGamePaused))
        native_invoker::invoke<void>(kSetGamePaused, false);
    if (g_far_lights_disabled.exchange(false, std::memory_order_acq_rel) &&
        native_invoker::find_handler(kDisableFarArtificialLights))
        native_invoker::invoke<void>(kDisableFarArtificialLights, false);
    for (std::size_t index = 0; index < kRandomWorldFeatureCount; ++index) {
        if (g_random_world_enabled[index].exchange(false, std::memory_order_acq_rel)) {
            const auto hash = random_world_hash(static_cast<RandomWorldFeature>(index));
            if (native_invoker::find_handler(hash)) native_invoker::invoke<void>(hash, true);
        }
        g_random_world_last_apply[index] = 0;
    }
    restore_clock_pause_if_owned();
    g_clock_pause_requested.store(false, std::memory_order_release);
    restore_clock_speed_if_owned();
    g_time_scale_requested.store(false, std::memory_order_release);
    restore_time_scale_if_owned();
    if (g_original_weather) {
        const auto& original = *g_original_weather;
        native_invoker::invoke<void>(kSetWeather, original.previous, original.next, original.blend, original.frozen != 0);
    }
    g_original_weather.reset();
}

} // namespace world_features
