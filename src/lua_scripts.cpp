#include "lua_scripts.hpp"

#include "fitness_features.hpp"
#include "game_features.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "player_progress.hpp"
#include "process_memory.hpp"
#include "loadout_anywhere_runtime.hpp"
#include "mission_save.hpp"
#include "ride_skip.hpp"
#include "scooter_bros.hpp"
#include "scooter_delivery.hpp"
#include "bret_pickup.hpp"
#include "bret_lucia.hpp"
#include "saved_locations.hpp"
#include "trainer_features.hpp"
#include "ui_style.hpp"
#include "vehicle_spawn.hpp"
#include "watercraft.hpp"
#include "world_features.hpp"

#include <Windows.h>
#include <imgui.h>
#include <lua.hpp>
#include <lauxlib.h>
#include <lualib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>

namespace lua_scripts {
namespace {

constexpr std::size_t kScriptMemoryLimit = 16 * 1024 * 1024;
constexpr std::size_t kScriptFileLimit = 1024 * 1024;
constexpr auto kCallbackBudget = std::chrono::milliseconds(3);
constexpr auto kMinimumTickInterval = std::chrono::milliseconds(16);
constexpr auto kMaximumTickInterval = std::chrono::milliseconds(60000);
constexpr std::size_t kMaximumPendingEvents = 256;
constexpr std::size_t kMaximumPendingNativeCalls = 256;
constexpr std::size_t kMaximumPendingMemoryRequests = 128;
constexpr std::size_t kMaximumPendingScans = 8;

using NativePed = native_invoker::Ped;
struct NativeVector3 {
    float x{};
    float y{};
    float z{};
};

using NativeArgument = std::variant<bool, std::int8_t, std::uint8_t,
    std::int16_t, std::uint16_t, std::int32_t, std::uint32_t,
    std::int64_t, std::uint64_t, float, double,
    std::string, NativePed, NativeVector3>;

enum class NativeType {
    Void,
    Boolean,
    Int8,
    UInt8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float,
    Double,
    Pointer,
    String,
    Guid,
    Ped,
    Vector3
};

struct NativeSignature {
    std::uint64_t hash;
    std::vector<NativeType> arguments;
    NativeType result;
};

struct NativeCompletion {
    std::uint64_t script_id{};
    std::uint64_t request_id{};
    NativeType result_type{NativeType::Void};
    std::array<std::byte, 32> result{};
    const char* error{};
    // Set when the handler faulted: the hardware exception code and the Native it happened in.
    // The callback then gets false and a message built from these (native_fault_message).
    std::uint32_t fault_code{};
    std::uint64_t fault_hash{};
};

enum class MemoryOperation {
    Scan,
    Read,
    Write
};

struct MemoryRequest {
    MemoryOperation operation;
    std::uint64_t script_id{};
    int callback_ref{LUA_NOREF};
    NativeType type{NativeType::Void};
    std::uintptr_t address{};
    std::string bytes;
    std::string module;
    std::string section;
    process_memory::Pattern pattern;
    const char* error{};
};

struct MemoryQueue {
    std::size_t capacity;
    std::list<MemoryRequest> pending;
    std::size_t outstanding{};
};

struct Script;

struct ScriptTab {
    std::string title;
    int callback_ref{LUA_NOREF};
};

struct ScriptTick {
    std::chrono::milliseconds interval{};
    std::chrono::steady_clock::time_point next_run{};
    int callback_ref{LUA_NOREF};
};

struct ScriptEvent {
    std::string name;
    int callback_ref{LUA_NOREF};
};

struct ScriptNativeRequest {
    int callback_ref{LUA_NOREF};
};

struct Script {
    std::filesystem::path path;
    std::string name;
    std::string error;
    lua_State* state{};
    std::vector<ScriptTab> tabs;
    std::vector<ScriptTick> ticks;
    std::vector<ScriptEvent> events;
    std::unordered_map<std::uint64_t, ScriptNativeRequest> native_requests;
    std::size_t allocated{};
    std::uint64_t id{};
    std::uint64_t next_native_request{};
    std::uint64_t next_memory_request{};
    bool enabled{true};
    bool loading{};
    bool accepting_memory_requests{true};

    ~Script() {
        if (state) lua_close(state);
    }
};

std::vector<std::unique_ptr<Script>> g_scripts;
std::filesystem::path g_script_directory;
bool g_initialized{};
std::mutex g_scripts_mutex;
std::condition_variable g_scheduler_wakeup;
std::deque<std::string> g_pending_events;
std::mutex g_native_completion_mutex;
std::array<NativeCompletion, kMaximumPendingNativeCalls> g_native_completions;
std::size_t g_native_completion_head{};
std::size_t g_native_completion_count{};
std::atomic<std::size_t> g_outstanding_native_calls{};
std::mutex g_memory_mutex;
std::condition_variable g_memory_wakeup;
MemoryQueue g_scan_queue{kMaximumPendingScans};
MemoryQueue g_transfer_queue{kMaximumPendingMemoryRequests};
std::list<MemoryRequest> g_memory_completions;
std::atomic<bool> g_memory_stopping{true};
// The threads are never destroyed: the process can exit while they run, and destroying a running
// std::thread terminates the process with a crash code.
std::thread& g_scan_worker = *new std::thread;
std::thread& g_transfer_worker = *new std::thread;
std::uint64_t g_next_script_id{};
std::atomic<bool> g_scheduler_stop{};
std::thread& g_scheduler = *new std::thread;
thread_local std::chrono::steady_clock::time_point g_callback_deadline;

std::string path_utf8(const std::filesystem::path& path) {
    const auto wide = path.wstring();
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1,
        nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, result.data(), size,
        nullptr, nullptr);
    result.resize(static_cast<std::size_t>(size - 1));
    return result;
}

void* script_allocator(void* user_data, void* pointer, std::size_t old_size,
                       std::size_t new_size) {
    auto& script = *static_cast<Script*>(user_data);
    if (!pointer) old_size = 0;
    if (new_size == 0) {
        std::free(pointer);
        script.allocated -= (std::min)(script.allocated, old_size);
        return nullptr;
    }
    const auto base = script.allocated - (std::min)(script.allocated, old_size);
    if (new_size > kScriptMemoryLimit - base) return nullptr;
    void* resized = std::realloc(pointer, new_size);
    if (resized) script.allocated = base + new_size;
    return resized;
}

void budget_hook(lua_State* state, lua_Debug*) {
    if (std::chrono::steady_clock::now() > g_callback_deadline) {
        luaL_error(state, "script callback exceeded its time budget");
    }
}

bool run_protected(Script& script, int argument_count, int result_count) {
    g_callback_deadline = std::chrono::steady_clock::now() + kCallbackBudget;
    lua_sethook(script.state, budget_hook, LUA_MASKCOUNT, 1000);
    const int result = lua_pcall(script.state, argument_count, result_count, 0);
    lua_sethook(script.state, nullptr, 0, 0);
    if (result == 0) return true;
    const char* message = lua_tostring(script.state, -1);
    script.error = message ? message : "unknown Lua error";
    gta6master_log::write("Lua " + script.name + " failed: " + script.error);
    lua_pop(script.state, 1);
    script.enabled = false;
    return false;
}

Script* script_from_upvalue(lua_State* state) {
    return static_cast<Script*>(lua_touserdata(state, lua_upvalueindex(1)));
}

void push_script_closure(lua_State* state, Script& script, lua_CFunction function) {
    lua_pushlightuserdata(state, &script);
    lua_pushcclosure(state, function, 1);
}

int api_log(lua_State* state) {
    auto* script = script_from_upvalue(state);
    std::size_t length{};
    const char* message = luaL_checklstring(state, 1, &length);
    gta6master_log::write("Lua " + script->name + ": " + std::string(message, length));
    return 0;
}

int api_register_tab(lua_State* state) {
    auto* script = script_from_upvalue(state);
    if (!script->loading) {
        lua_pushnil(state);
        lua_pushliteral(state, "register_tab is only available while loading a script");
        return 2;
    }
    if (!lua_isstring(state, 1) || !lua_isfunction(state, 2)) {
        lua_pushnil(state);
        lua_pushliteral(state, "register_tab expects a title and a function");
        return 2;
    }
    std::size_t length{};
    const char* title = luaL_checklstring(state, 1, &length);
    if (length == 0 || length > 64) {
        lua_pushnil(state);
        lua_pushliteral(state, "tab title must contain 1 to 64 bytes");
        return 2;
    }
    const std::string tab_title(title, length);
    const auto duplicate = std::find_if(script->tabs.begin(), script->tabs.end(),
        [&](const ScriptTab& tab) { return tab.title == tab_title; });
    if (duplicate != script->tabs.end()) {
        lua_pushnil(state);
        lua_pushliteral(state, "duplicate tab title");
        return 2;
    }
    lua_pushvalue(state, 2);
    script->tabs.push_back({tab_title, luaL_ref(state, LUA_REGISTRYINDEX)});
    return 0;
}

std::string_view lua_string_view(lua_State* state, int index) {
    if (lua_type(state, index) != LUA_TSTRING) return {};
    std::size_t length{};
    const char* text = lua_tolstring(state, index, &length);
    return {text, length};
}

bool parse_native_hash(lua_State* state, int index, std::uint64_t& hash) {
    if (lua_isinteger(state, index)) {
        // Lua hex literals use signed integers, including when bit 63 is set.
        hash = static_cast<std::uint64_t>(lua_tointeger(state, index));
        return hash != 0;
    }
    auto digits = lua_string_view(state, index);
    int base = 10;
    if (digits.starts_with("0x") || digits.starts_with("0X")) {
        digits.remove_prefix(2);
        base = 16;
    }
    if (digits.empty()) return false;
    const auto end = digits.data() + digits.size();
    const auto parsed = std::from_chars(digits.data(), end, hash, base);
    return parsed.ec == std::errc{} && parsed.ptr == end && hash != 0;
}

bool parse_native_type(lua_State* state, int index, NativeType& type,
                       bool allow_void) {
    const auto name = lua_string_view(state, index);
    if (allow_void && name == "void") type = NativeType::Void;
    else if (name == "bool" || name == "boolean") type = NativeType::Boolean;
    else if (name == "int8") type = NativeType::Int8;
    else if (name == "uint8" || name == "byte") type = NativeType::UInt8;
    else if (name == "int16" || name == "short") type = NativeType::Int16;
    else if (name == "uint16" || name == "ushort") type = NativeType::UInt16;
    else if (name == "int32" || name == "int") type = NativeType::Int32;
    else if (name == "uint32" || name == "uint") type = NativeType::UInt32;
    else if (name == "int64" || name == "long") type = NativeType::Int64;
    else if (name == "uint64" || name == "ulong") type = NativeType::UInt64;
    else if (name == "float" || name == "float32") type = NativeType::Float;
    else if (name == "double" || name == "float64") type = NativeType::Double;
    else if (name == "pointer" || name == "ptr" || name == "uintptr") type = NativeType::Pointer;
    else if (name == "string" || name == "cstring") type = NativeType::String;
    else if (name == "guid") type = NativeType::Guid;
    else if (name == "ped") type = NativeType::Ped;
    else if (name == "entity") type = NativeType::Guid;
    else if (name == "vector3" || name == "vec3") type = NativeType::Vector3;
    else return false;
    return true;
}

std::size_t native_type_slots(NativeType type) {
    if (type == NativeType::Guid || type == NativeType::Ped ||
        type == NativeType::Vector3) return 2;
    return type == NativeType::Void ? 0 : 1;
}

template<typename T>
const char* read_integer(lua_State* state, int index, NativeArgument& value) {
    if (!lua_isinteger(state, index)) return "expected a Lua integer";
    const auto integer = lua_tointeger(state, index);
    if (integer < static_cast<lua_Integer>(std::numeric_limits<T>::lowest()) ||
        integer > static_cast<lua_Integer>(std::numeric_limits<T>::max())) {
        return "integer is outside the declared type range";
    }
    value = static_cast<T>(integer);
    return nullptr;
}

bool read_address(lua_State* state, int index, std::uintptr_t& address) {
    std::uint64_t value{};
    if (lua_isinteger(state, index)) {
        value = static_cast<std::uint64_t>(lua_tointeger(state, index));
    } else if (!parse_native_hash(state, index, value)) {
        return false;
    }
    address = static_cast<std::uintptr_t>(value);
    return true;
}

const char* read_native_argument(lua_State* state, int index, NativeType type,
                                NativeArgument& value) {
    switch (type) {
        case NativeType::Boolean:
            if (!lua_isboolean(state, index)) return "expected a boolean";
            value = lua_toboolean(state, index) != 0;
            return nullptr;
        case NativeType::Int8: return read_integer<std::int8_t>(state, index, value);
        case NativeType::UInt8: return read_integer<std::uint8_t>(state, index, value);
        case NativeType::Int16: return read_integer<std::int16_t>(state, index, value);
        case NativeType::UInt16: return read_integer<std::uint16_t>(state, index, value);
        case NativeType::Int32: return read_integer<std::int32_t>(state, index, value);
        case NativeType::UInt32: return read_integer<std::uint32_t>(state, index, value);
        case NativeType::Int64:
            if (!lua_isinteger(state, index)) return "expected a Lua integer";
            value = static_cast<std::int64_t>(lua_tointeger(state, index));
            return nullptr;
        case NativeType::UInt64:
            if (lua_isinteger(state, index)) value = static_cast<std::uint64_t>(lua_tointeger(state, index));
            else {
                std::uint64_t address{};
                if (!parse_native_hash(state, index, address)) return "expected an unsigned integer or hexadecimal string";
                value = address;
            }
            return nullptr;
        case NativeType::Float:
        case NativeType::Double: {
            if (lua_type(state, index) != LUA_TNUMBER) return "expected a Lua number";
            const auto number = lua_tonumber(state, index);
            if (!std::isfinite(number)) return "number must be finite";
            if (type == NativeType::Float) {
                const auto converted = static_cast<float>(number);
                if (!std::isfinite(converted)) return "number is outside the float range";
                value = converted;
            } else {
                value = static_cast<double>(number);
            }
            return nullptr;
        }
        case NativeType::Pointer: {
            std::uintptr_t address{};
            if (!read_address(state, index, address)) return "expected an integer address or hexadecimal string";
            value = static_cast<std::uint64_t>(address);
            return nullptr;
        }
        case NativeType::String: {
            if (lua_type(state, index) != LUA_TSTRING) return "expected a string";
            std::size_t length{};
            const char* text = lua_tolstring(state, index, &length);
            value = std::string(text, length);
            return nullptr;
        }
        case NativeType::Ped:
        case NativeType::Guid: {
            if (!lua_istable(state, index)) return "expected a GUID array { low, high }";

            const int table_index = lua_absindex(state, index);
            lua_rawgeti(state, table_index, 1);
            lua_rawgeti(state, table_index, 2);
            if (!lua_isinteger(state, -2) || !lua_isinteger(state, -1)) {
                lua_pop(state, 2);
                return "GUID array elements 1 and 2 must be Lua integers";
            }

            value = NativePed{
                static_cast<std::uint64_t>(lua_tointeger(state, -2)),
                static_cast<std::uint64_t>(lua_tointeger(state, -1))
            };
            lua_pop(state, 2);
            return nullptr;
        }
        case NativeType::Vector3: {
            if (!lua_istable(state, index) || lua_rawlen(state, index) != 3) {
                return "expected a Vector3 table with three numeric elements";
            }
            NativeVector3 vector{};
            float* components[] = {&vector.x, &vector.y, &vector.z};
            for (int component = 0; component < 3; ++component) {
                lua_rawgeti(state, index, component + 1);
                if (lua_type(state, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(state, -1))) {
                    lua_pop(state, 1);
                    return "Vector3 components must be finite numbers";
                }
                *components[component] = static_cast<float>(lua_tonumber(state, -1));
                if (!std::isfinite(*components[component])) {
                    lua_pop(state, 1);
                    return "Vector3 component is outside the float range";
                }
                lua_pop(state, 1);
            }
            value = vector;
            return nullptr;
        }
        case NativeType::Void: return "void is only a return type";
    }
    return "unsupported Native type";
}

int api_error(lua_State* state, const char* message) {
    lua_pushnil(state);
    lua_pushstring(state, message);
    return 2;
}

MemoryQueue& memory_queue(MemoryOperation operation) {
    return operation == MemoryOperation::Scan ? g_scan_queue : g_transfer_queue;
}

void memory_worker(MemoryQueue& queue) {
    std::list<MemoryRequest> active;
    std::unique_lock lock(g_memory_mutex);
    for (;;) {
        g_memory_wakeup.wait(lock, [&] {
            return g_memory_stopping.load(std::memory_order_acquire) || !queue.pending.empty();
        });
        if (g_memory_stopping.load(std::memory_order_acquire)) return;

        active.splice(active.end(), queue.pending, queue.pending.begin());
        lock.unlock();
        auto& request = active.front();
        try {
            switch (request.operation) {
                case MemoryOperation::Scan:
                    request.error = process_memory::find_pattern(request.module, request.section,
                        request.pattern, g_memory_stopping, request.address);
                    break;
                case MemoryOperation::Read:
                    request.error = process_memory::read(request.address, request.bytes);
                    break;
                case MemoryOperation::Write:
                    request.error = process_memory::write(request.address, request.bytes);
                    break;
            }
        } catch (const std::bad_alloc&) {
            request.error = "could not allocate memory for the request";
        }
        lock.lock();
        g_memory_completions.splice(g_memory_completions.end(), active);
        g_scheduler_wakeup.notify_one();
    }
}

void cancel_queued_memory_requests() {
    std::lock_guard lock(g_memory_mutex);
    for (auto* queue : {&g_scan_queue, &g_transfer_queue}) {
        queue->outstanding -= queue->pending.size();
        queue->pending.clear();
    }
}

void stop_memory_workers() {
    {
        std::lock_guard lock(g_memory_mutex);
        g_memory_stopping.store(true, std::memory_order_release);
    }
    g_memory_wakeup.notify_all();
    if (g_scan_worker.joinable()) g_scan_worker.join();
    if (g_transfer_worker.joinable()) g_transfer_worker.join();
    std::lock_guard lock(g_memory_mutex);
    for (auto* queue : {&g_scan_queue, &g_transfer_queue}) {
        queue->pending.clear();
        queue->outstanding = 0;
    }
    g_memory_completions.clear();
}

void start_memory_workers() {
    g_memory_stopping.store(false, std::memory_order_release);
    try {
        g_scan_worker = std::thread(memory_worker, std::ref(g_scan_queue));
        g_transfer_worker = std::thread(memory_worker, std::ref(g_transfer_queue));
    } catch (const std::system_error&) {
        stop_memory_workers();
        gta6master_log::write("Lua memory workers could not be started.");
    }
}

int enqueue_memory_request(lua_State* state, MemoryRequest request, int callback_index) {
    auto& script = *script_from_upvalue(state);
    if (!script.accepting_memory_requests) return api_error(state, "Lua script is unloading");
    request.script_id = script.id;
    lua_pushvalue(state, callback_index);
    const int callback_ref = luaL_ref(state, LUA_REGISTRYINDEX);
    request.callback_ref = callback_ref;

    const char* error{};
    {
        std::lock_guard lock(g_memory_mutex);
        auto& queue = memory_queue(request.operation);
        if (g_memory_stopping.load(std::memory_order_acquire)) {
            error = "memory runtime is unavailable";
        } else if (queue.outstanding >= queue.capacity) {
            error = "too many memory requests are pending";
        } else {
            try {
                queue.pending.push_back(std::move(request));
                ++queue.outstanding;
            } catch (const std::bad_alloc&) {
                error = "could not allocate memory for the request";
            }
        }
    }
    if (error) {
        luaL_unref(state, LUA_REGISTRYINDEX, callback_ref);
        return api_error(state, error);
    }
    g_memory_wakeup.notify_all();
    lua_pushboolean(state, true);
    lua_pushinteger(state, static_cast<lua_Integer>(++script.next_memory_request));
    return 2;
}

bool valid_scan_name(std::string_view name, std::size_t max_size) {
    return !name.empty() && name.size() <= max_size && name.find('\0') == std::string_view::npos;
}

int api_find_pattern(lua_State* state) {
    if (lua_gettop(state) != 4 || !lua_isfunction(state, 4)) {
        return api_error(state, "find_pattern expects module, section, pattern, and callback");
    }
    const auto module = lua_string_view(state, 1);
    const auto section = lua_string_view(state, 2);
    const auto text = lua_string_view(state, 3);
    if (!valid_scan_name(module, 1024) || !valid_scan_name(section, IMAGE_SIZEOF_SHORT_NAME)) {
        return api_error(state, "invalid module or PE section name");
    }
    if (text.size() > 4 * process_memory::max_pattern_size) {
        return api_error(state, "pattern text is too long");
    }
    try {
        auto pattern = process_memory::parse_pattern(text);
        if (!pattern) return api_error(state, "expected a pattern of hex bytes and ?? wildcards");
        MemoryRequest request{MemoryOperation::Scan};
        request.module = module;
        request.section = section;
        request.pattern = std::move(*pattern);
        return enqueue_memory_request(state, std::move(request), 4);
    } catch (const std::bad_alloc&) {
        return api_error(state, "could not allocate memory for the request");
    }
}

std::size_t memory_type_size(NativeType type) {
    switch (type) {
        case NativeType::Boolean:
        case NativeType::Int8:
        case NativeType::UInt8: return 1;
        case NativeType::Int16:
        case NativeType::UInt16: return 2;
        case NativeType::Int32:
        case NativeType::UInt32:
        case NativeType::Float: return 4;
        case NativeType::Int64:
        case NativeType::UInt64:
        case NativeType::Double:
        case NativeType::Pointer: return 8;
        default: return 0;
    }
}

int api_memory_transfer(lua_State* state, MemoryOperation operation) {
    const bool writing = operation == MemoryOperation::Write;
    const bool raw_bytes = lua_string_view(state, 2) == "bytes";
    const int callback_index = writing || raw_bytes ? 4 : 3;
    if (lua_gettop(state) != callback_index || !lua_isfunction(state, callback_index)) {
        return api_error(state, "invalid memory arguments or missing callback");
    }
    MemoryRequest request{operation};
    if (!read_address(state, 1, request.address) || !request.address) {
        return api_error(state, "expected a nonzero integer address or uint64 string");
    }
    std::size_t size{};
    std::string_view input;
    if (raw_bytes) {
        if (writing) {
            input = lua_string_view(state, 3);
            size = input.size();
        } else if (lua_isinteger(state, 3)) {
            const auto length = lua_tointeger(state, 3);
            if (length > 0 && length <= static_cast<lua_Integer>(process_memory::max_transfer_size)) {
                size = static_cast<std::size_t>(length);
            }
        }
        if (size == 0 || size > process_memory::max_transfer_size) {
            return api_error(state, "byte transfers require 1 to 65536 bytes");
        }
    } else {
        if (!parse_native_type(state, 2, request.type, false) ||
            !(size = memory_type_size(request.type))) {
            return api_error(state, "unsupported memory type");
        }
    }
    try {
        if (!writing) {
            request.bytes.resize(size);
        } else if (raw_bytes) {
            request.bytes = input;
        } else {
            NativeArgument value;
            if (const char* error = read_native_argument(state, 3, request.type, value)) {
                return api_error(state, error);
            }
            request.bytes.resize(size);
            if (request.type == NativeType::Boolean) {
                request.bytes[0] = std::get<bool>(value) ? 1 : 0;
            } else {
                std::visit([&](const auto& scalar) {
                    if constexpr (std::is_arithmetic_v<std::decay_t<decltype(scalar)>>) {
                        std::memcpy(request.bytes.data(), &scalar, sizeof(scalar));
                    }
                }, value);
            }
        }
        return enqueue_memory_request(state, std::move(request), callback_index);
    } catch (const std::bad_alloc&) {
        return api_error(state, "could not allocate memory for the request");
    }
}

int api_memory_read(lua_State* state) {
    return api_memory_transfer(state, MemoryOperation::Read);
}

int api_memory_write(lua_State* state) {
    return api_memory_transfer(state, MemoryOperation::Write);
}

#if defined(GTA6MASTER_TESTING)
// Stand-ins for game Natives (tests/native_fault.lua). The test host has no game, so these two
// hashes are answered here and run at once on the Lua thread instead of the game script thread;
// everything from run_native_request on is the code a real call takes.
constexpr std::uint64_t kTestNativeAdd = 0x7E57000000000001ull;
constexpr std::uint64_t kTestNativeReadPointer = 0x7E57000000000002ull;

// int32 (int32, int32): the sum. A call that returns normally.
void test_native_add(native_invoker::CallContext* context) {
    const auto* slots = context->argument_data();
    const auto sum = static_cast<std::int32_t>(slots[0]) + static_cast<std::int32_t>(slots[1]);
    std::memcpy(context->return_data(), &sum, sizeof(sum));
}

// int32 (pointer): reads through its argument, as a game Native reads the object it was given.
// A null pointer faults inside the handler.
void test_native_read_pointer(native_invoker::CallContext* context) {
    const auto* address = reinterpret_cast<const volatile std::int32_t*>(context->argument_data()[0]);
    const std::int32_t value = *address;
    std::memcpy(context->return_data(), &value, sizeof(value));
}

native_invoker::Handler test_native_handler(std::uint64_t hash) noexcept {
    if (hash == kTestNativeAdd) return &test_native_add;
    if (hash == kTestNativeReadPointer) return &test_native_read_pointer;
    return nullptr;
}
#endif

// The game's handler for a Native, or null while the game is not ready or does not have it.
native_invoker::Handler native_handler(std::uint64_t hash) noexcept {
#if defined(GTA6MASTER_TESTING)
    if (const auto handler = test_native_handler(hash)) return handler;
#endif
    return native_invoker::ready() ? native_invoker::find_handler(hash) : nullptr;
}

// Hands a Native call to the game script thread.
bool queue_native_work(std::uint64_t hash, std::function<void()> work) {
#if defined(GTA6MASTER_TESTING)
    if (test_native_handler(hash)) {
        work();
        return true;
    }
#else
    (void)hash;
#endif
    return native_invoker::queue(std::move(work));
}

// Runs one queued Native call and hands the outcome to the Lua scheduler. Game script thread.
void run_native_request(native_invoker::Handler handler, const NativeSignature& signature,
                        const std::vector<NativeArgument>& arguments, std::uint64_t script_id,
                        std::uint64_t request_id) {
    NativeCompletion completion;
    completion.script_id = script_id;
    completion.request_id = request_id;
    completion.result_type = signature.result;
    if (handler) {
        native_invoker::CallContext context;
        for (const auto& argument : arguments) {
            std::visit([&](const auto& value) {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, std::string>) {
                    context.push(reinterpret_cast<std::uintptr_t>(value.c_str()));
                } else {
                    context.push(value);
                }
            }, argument);
        }
        // Guarded like the trainer's own calls (native_invoker::invoke): a fault inside the game
        // becomes a failed call. call_guarded writes the log line; the script is told in its
        // callback, on the Lua thread, so no Lua error is raised from inside the guarded call.
        if (!native_invoker::call_guarded(handler, &context, signature.hash)) {
            const auto code = native_invoker::last_call_fault();
            completion.fault_code = code ? code : 0xFFFFFFFFu;
            completion.fault_hash = signature.hash;
        } else switch (signature.result) {
            case NativeType::Boolean: {
                const auto result = context.result<bool>();
                std::memcpy(completion.result.data(), &result, sizeof(result));
                break;
            }
            case NativeType::Int8: { const auto r = context.result<std::int8_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::UInt8: { const auto r = context.result<std::uint8_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Int16: { const auto r = context.result<std::int16_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::UInt16: { const auto r = context.result<std::uint16_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Int32: { const auto r = context.result<std::int32_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::UInt32: { const auto r = context.result<std::uint32_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Int64: { const auto r = context.result<std::int64_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::UInt64: { const auto r = context.result<std::uint64_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Float: { const auto r = context.result<float>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Double: { const auto r = context.result<double>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Pointer: { const auto r = context.result<std::uintptr_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Guid:
            case NativeType::Ped: { const auto r = context.result<NativePed>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Vector3: { const auto r = context.result<NativeVector3>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::String: { const auto r = context.result<std::uintptr_t>(); std::memcpy(completion.result.data(), &r, sizeof(r)); break; }
            case NativeType::Void: break;
        }
    } else {
        completion.error = "Native handler became unavailable before execution";
    }
    {
        std::lock_guard lock(g_native_completion_mutex);
        const auto index = (g_native_completion_head + g_native_completion_count) %
            g_native_completions.size();
        g_native_completions[index] = completion;
        ++g_native_completion_count;
    }
    g_scheduler_wakeup.notify_one();
}

int api_native_invoke(lua_State* state) {
    constexpr int signature_index = 2;
    constexpr int values_index = 3;
    constexpr int callback_index = 4;
    if (lua_gettop(state) != callback_index || !lua_isfunction(state, callback_index)) {
        return api_error(state, "invoke expects hash, signature, arguments, and callback");
    }
    std::uint64_t hash{};
    if (!parse_native_hash(state, 1, hash)) {
        return api_error(state, "hash must be a nonzero Lua integer or uint64 string");
    }

    if (!lua_istable(state, signature_index) || !lua_istable(state, values_index)) {
        return api_error(state, "signature and argument values must be tables");
    }

    NativeSignature signature{hash, {}, NativeType::Void};
    lua_pushliteral(state, "returns");
    lua_rawget(state, signature_index);
    const bool has_return_type = parse_native_type(state, -1, signature.result, true);
    lua_pop(state, 1);
    if (!has_return_type) return api_error(state, "signature returns contains an unsupported type");

    lua_pushliteral(state, "args");
    lua_rawget(state, signature_index);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        return api_error(state, "signature args must be an array of type names");
    }
    const auto argument_count = lua_rawlen(state, -1);
    if (argument_count > native_invoker::CallContext::max_argument_slots ||
        lua_rawlen(state, values_index) != argument_count) {
        lua_pop(state, 1);
        return api_error(state, "argument counts exceed the Native call limits or do not match");
    }
    std::size_t total_slots{};
    for (std::size_t i = 0; i < argument_count; ++i) {
        const auto index = static_cast<lua_Integer>(i + 1);
        lua_rawgeti(state, -1, index);
        NativeType type{};
        const bool type_matches = parse_native_type(state, -1, type, false);
        lua_pop(state, 1);
        if (!type_matches) {
            lua_pop(state, 1);
            return api_error(state, "signature args contains an unsupported type");
        }
        signature.arguments.push_back(type);
        total_slots += native_type_slots(type);
    }
    if (total_slots > native_invoker::CallContext::max_argument_slots) {
        lua_pop(state, 1);
        return api_error(state, "signature exceeds the Native call slot limit");
    }
    if (lua_rawlen(state, values_index) != signature.arguments.size()) {
        lua_pop(state, 1);
        return api_error(state, "argument counts do not match the Native signature");
    }
    std::vector<NativeArgument> arguments(argument_count);
    for (std::size_t i = 0; i < signature.arguments.size(); ++i) {
        const auto index = static_cast<lua_Integer>(i + 1);

        lua_rawgeti(state, values_index, index);
        const char* error = read_native_argument(state, -1, signature.arguments[i], arguments[i]);
        lua_pop(state, 1);
        if (error) {
            lua_pop(state, 1);
            return api_error(state, error);
        }
    }
    if (!native_handler(hash)) {
        return api_error(state, "Native handler is unavailable for this game build");
    }

    auto& script = *script_from_upvalue(state);
    if (g_outstanding_native_calls.load(std::memory_order_acquire) >= kMaximumPendingNativeCalls) {
        return api_error(state, "too many Native calls are pending");
    }
    lua_pushvalue(state, callback_index);
    const int callback_ref = luaL_ref(state, LUA_REGISTRYINDEX);
    const auto request_id = ++script.next_native_request;
    script.native_requests.emplace(request_id, ScriptNativeRequest{callback_ref});
    g_outstanding_native_calls.fetch_add(1, std::memory_order_acq_rel);

    if (!queue_native_work(hash, [signature = std::move(signature), arguments = std::move(arguments),
                                  script_id = script.id, request_id] {
        run_native_request(native_handler(signature.hash), signature, arguments, script_id, request_id);
    })) {
        script.native_requests.erase(request_id);
        luaL_unref(state, LUA_REGISTRYINDEX, callback_ref);
        g_outstanding_native_calls.fetch_sub(1, std::memory_order_acq_rel);
        return api_error(state, "Native request could not be queued");
    }

    lua_pushboolean(state, true);
    lua_pushinteger(state, static_cast<lua_Integer>(request_id));
    return 2;
}

int api_on_tick(lua_State* state) {
    auto* script = script_from_upvalue(state);
    if (!script->loading) {
        lua_pushnil(state);
        lua_pushliteral(state, "on_tick is only available while loading a script");
        return 2;
    }
    if (!lua_isinteger(state, 1) || !lua_isfunction(state, 2)) {
        lua_pushnil(state);
        lua_pushliteral(state, "on_tick expects an integer interval and a function");
        return 2;
    }
    const auto interval = lua_tointeger(state, 1);
    if (interval < kMinimumTickInterval.count() || interval > kMaximumTickInterval.count()) {
        lua_pushnil(state);
        lua_pushliteral(state, "on_tick interval must be between 16 and 60000 ms");
        return 2;
    }
    lua_pushvalue(state, 2);
    const int callback_ref = luaL_ref(state, LUA_REGISTRYINDEX);
    const auto duration = std::chrono::milliseconds(interval);
    script->ticks.push_back({duration, std::chrono::steady_clock::now() + duration,
        callback_ref});
    lua_pushboolean(state, true);
    return 1;
}

int api_on_event(lua_State* state) {
    auto* script = script_from_upvalue(state);
    if (!script->loading) {
        lua_pushnil(state);
        lua_pushliteral(state, "on_event is only available while loading a script");
        return 2;
    }
    if (!lua_isstring(state, 1) || !lua_isfunction(state, 2)) {
        lua_pushnil(state);
        lua_pushliteral(state, "on_event expects an event name and a function");
        return 2;
    }
    std::size_t length{};
    const char* event_name = lua_tolstring(state, 1, &length);
    const std::string_view name(event_name, length);
    if (name != "menu.open" && name != "menu.close") {
        lua_pushnil(state);
        lua_pushliteral(state, "supported events are menu.open and menu.close");
        return 2;
    }
    lua_pushvalue(state, 2);
    const int callback_ref = luaL_ref(state, LUA_REGISTRYINDEX);
    script->events.push_back({std::string(name), callback_ref});
    lua_pushboolean(state, true);
    return 1;
}

// Boolean trainer switches exposed to Lua by name. Every setter used here is safe to
// call from the scheduler and render threads: each either stores an atomic or queues
// its work for the game script thread.
struct TrainerOption {
    const char* name;
    bool (*available)();
    bool (*enabled)();
    bool (*set)(bool);
    // Switches that take values when turned on (clock and weather hold): reads them from the
    // Lua arguments starting at `first`, switches on, and returns nullptr or an error.
    const char* (*enable_with)(lua_State* state, int first) = nullptr;
};

// Case-insensitive (ASCII) name comparison for catalogue lookups.
bool same_name(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

// The game clock as last read for the menu, or nullopt (it refreshes every couple of seconds).
std::optional<world_features::WorldState> world_state() {
    world_features::refresh();
    return world_features::state();
}

const char* hold_clock(lua_State* state, int first) {
    int hour{}, minute{};
    if (lua_isnoneornil(state, first)) {
        const auto world = world_state();
        if (!world || world->hour < 0 || world->minute < 0)
            return "the game clock has not been read yet; pass an hour and minute or retry";
        hour = world->hour;
        minute = world->minute;
    } else {
        if (!lua_isinteger(state, first) || !lua_isinteger(state, first + 1))
            return "hold_clock expects an hour (0-23) and a minute (0-59)";
        const auto h = lua_tointeger(state, first), m = lua_tointeger(state, first + 1);
        if (h < 0 || h > 23 || m < 0 || m > 59) return "hold_clock expects an hour (0-23) and a minute (0-59)";
        hour = static_cast<int>(h);
        minute = static_cast<int>(m);
    }
    return world_features::set_clock_hold(true, hour, minute) ? nullptr :
        "trainer option request was rejected; another action may be pending";
}

// A weather type by hash (integer or "0x..." text), by the game's type name ("am_clear", as
// catalog("weather") lists them), or by the English kind ("Clear") of a loaded type.
bool weather_hash(lua_State* state, int index, std::uint32_t& hash) {
    if (lua_isinteger(state, index)) {
        const auto value = lua_tointeger(state, index);
        if (value <= 0 || value > 0xFFFFFFFF) return false;
        hash = static_cast<std::uint32_t>(value);
        return true;
    }
    const auto name = lua_string_view(state, index);
    if (name.empty()) return false;
    if (name.size() > 2 && name.size() <= 10 && name[0] == '0' && (name[1] == 'x' || name[1] == 'X')) {
        std::uint32_t value{};
        const auto [end, error] = std::from_chars(name.data() + 2, name.data() + name.size(), value, 16);
        if (error == std::errc{} && end == name.data() + name.size() && value) {
            hash = value;
            return true;
        }
        return false;
    }
    const auto world = world_state();
    if (!world) return false;
    const auto named = world_features::weather_hash_from_name(name);
    if (std::find(world->weather_types.begin(), world->weather_types.end(), named) != world->weather_types.end()) {
        hash = named;
        return true;
    }
    for (const auto type : world->weather_types) {
        if (same_name(i18n::utf8(world_features::weather_name(type)), name)) {
            hash = type;
            return true;
        }
    }
    return false;
}

const char* hold_weather(lua_State* state, int first) {
    std::uint32_t hash{};
    if (!weather_hash(state, first, hash))
        return "hold_weather expects a weather hash or the name of a loaded weather type (see weather_types)";
    return world_features::set_weather_hold_enabled(true, hash) ? nullptr : "trainer option is unavailable";
}

template<trainer_features::Toggle Feature>
constexpr TrainerOption trainer_toggle(const char* name) {
    return {name,
        [] { return trainer_features::available(Feature); },
        [] { return trainer_features::enabled(Feature); },
        [](bool value) { return trainer_features::set_enabled(Feature, value); }};
}

template<game_features::PlayerPolicy Policy>
constexpr TrainerOption player_policy(const char* name) {
    return {name,
        [] { return game_features::player_policy_available(Policy); },
        [] { return game_features::player_policy_enabled(Policy); },
        [](bool value) { return game_features::set_player_policy_enabled(Policy, value); }};
}

template<world_features::RandomWorldFeature Feature>
constexpr TrainerOption random_world(const char* name) {
    return {name,
        [] { return world_features::random_world_feature_available(Feature); },
        [] { return world_features::random_world_feature_enabled(Feature); },
        [](bool value) { return world_features::set_random_world_feature_enabled(Feature, value); }};
}

template<world_features::WorldDensity Density>
constexpr TrainerOption world_density(const char* name) {
    return {name,
        [] { return world_features::world_density_available(Density); },
        [] { return world_features::world_density_enabled(Density); },
        [](bool value) {
            world_features::set_world_density_enabled(Density, value);
            return true;
        }};
}

using trainer_features::Toggle;
using game_features::PlayerPolicy;
using world_features::RandomWorldFeature;
using world_features::WorldDensity;

constexpr TrainerOption kTrainerOptions[]{
    // Player
    {"invincibility", game_features::invincibility_available, game_features::invincibility_enabled,
        [](bool) { return game_features::toggle_invincibility(); }},
    {"infinite_stamina", game_features::stamina_available, game_features::infinite_stamina_enabled,
        game_features::set_infinite_stamina},
    {"keep_vitals", game_features::keep_vitals_available, game_features::keep_vitals_enabled,
        game_features::set_keep_vitals_enabled},
    {"disable_special_ability", game_features::special_ability_disable_available,
        game_features::special_ability_disabled, game_features::set_special_ability_disabled},
    {"one_shot_kill", game_features::shooting_modifiers_available, game_features::one_shot_kill_enabled,
        game_features::set_one_shot_kill_enabled},
    {"teleport_gun", game_features::shooting_modifiers_available, game_features::teleport_gun_enabled,
        game_features::set_teleport_gun_enabled},
    {"auto_walk", game_features::auto_walk_available, game_features::auto_walk_enabled,
        game_features::set_auto_walk_enabled},
    {"drunk_effect", game_features::drunk_effect_available, game_features::drunk_effect_enabled,
        game_features::set_drunk_effect_enabled},
    {"first_person", game_features::first_person_available, game_features::first_person_enabled,
        game_features::set_first_person_enabled},
    {"fast_run", game_features::move_rate_available, game_features::fast_run_enabled,
        game_features::set_fast_run_enabled},
    {"no_gravity", game_features::no_gravity_available, game_features::no_gravity_enabled,
        game_features::set_no_gravity_enabled},
    trainer_toggle<Toggle::EntityGravity>("entity_no_gravity"),
    trainer_toggle<Toggle::NoRagdoll>("no_ragdoll"),
    trainer_toggle<Toggle::Invisible>("invisible"),
    trainer_toggle<Toggle::InfiniteBreath>("infinite_breath"),
    trainer_toggle<Toggle::AutoHeal>("auto_heal"),
    trainer_toggle<Toggle::NoDamage>("no_damage"),
    trainer_toggle<Toggle::FreezePosition>("freeze_position"),
    trainer_toggle<Toggle::NoCollision>("no_collision"),
    trainer_toggle<Toggle::OnlyPlayerDamage>("only_player_damage"),
    // Wanted level
    {"never_wanted", game_features::never_wanted_available, game_features::never_wanted_enabled,
        [](bool) { return game_features::toggle_never_wanted(); }},
    player_policy<PlayerPolicy::DisableWanted>("disable_wanted"),
    player_policy<PlayerPolicy::EveryoneIgnore>("everyone_ignore"),
    player_policy<PlayerPolicy::PoliceIgnore>("police_ignore"),
    // Teleport
    {"auto_waypoint", game_features::waypoint_teleport_available, game_features::auto_waypoint_enabled,
        game_features::set_auto_waypoint_enabled},
    // Vehicle
    trainer_toggle<Toggle::AutoRepair>("auto_repair"),
    trainer_toggle<Toggle::VehicleInvincible>("vehicle_invincible"),
    trainer_toggle<Toggle::VehicleInvisible>("vehicle_invisible"),
    trainer_toggle<Toggle::BulletproofTyres>("bulletproof_tyres"),
    trainer_toggle<Toggle::Nitro>("nitro"),
    {"infinite_fuel", game_features::infinite_fuel_available, game_features::infinite_fuel_enabled,
        game_features::set_infinite_fuel_enabled},
    {"auto_upright", game_features::auto_upright_available, game_features::auto_upright_enabled,
        game_features::set_auto_upright_enabled},
    {"vehicle_no_gravity", game_features::vehicle_no_gravity_available,
        game_features::vehicle_no_gravity_enabled, game_features::set_vehicle_no_gravity_enabled},
    // Weapons
    {"keep_weapons_on_death", game_features::keep_weapons_on_death_available,
        game_features::keep_weapons_on_death_enabled, game_features::set_keep_weapons_on_death_enabled},
    {"auto_refill_ammo", game_features::auto_refill_available, game_features::auto_refill_enabled,
        game_features::set_auto_refill_enabled},
    {"infinite_ammo_clip", game_features::infinite_ammo_available, game_features::infinite_ammo_enabled,
        game_features::set_infinite_ammo},
    {"infinite_ammo", game_features::reference_infinite_ammo_available,
        game_features::reference_infinite_ammo_enabled, game_features::set_reference_infinite_ammo_enabled},
    // World
    {"follow_system_clock", world_features::clock_sync_available, world_features::clock_sync_enabled,
        world_features::set_clock_sync_enabled},
    {"pause_clock", world_features::clock_pause_available, world_features::clock_pause_enabled,
        world_features::set_clock_paused},
    {"pause_game", world_features::game_pause_available, world_features::game_paused,
        world_features::set_game_paused},
    {"blackout", world_features::far_lights_available, world_features::far_lights_disabled,
        world_features::set_far_lights_disabled},
    {"random_peds_flee", game_features::random_peds_flee_available, game_features::random_peds_flee_enabled,
        game_features::set_random_peds_flee_enabled},
    {"game_speed", world_features::time_scale_available, world_features::time_scale_enabled,
        world_features::set_time_scale_enabled},
    world_density<WorldDensity::Traffic>("traffic_density"),
    world_density<WorldDensity::Pedestrians>("pedestrian_density"),
    world_density<WorldDensity::AmbientPedestrians>("ambient_density"),
    random_world<RandomWorldFeature::Police>("random_police"),
    random_world<RandomWorldFeature::Trains>("random_trains"),
    random_world<RandomWorldFeature::Boats>("random_boats"),
    {"hold_clock", world_features::clock_available, world_features::clock_hold_enabled,
        [](bool value) { return world_features::set_clock_hold(value, 0, 0); }, hold_clock},
    {"hold_weather", world_features::weather_hold_available, world_features::weather_hold_enabled,
        [](bool value) { return world_features::set_weather_hold_enabled(value, 0); }, hold_weather},
    {"infinite_focus", game_features::infinite_focus_available, game_features::infinite_focus_enabled,
        game_features::set_infinite_focus_enabled},
    {"disable_strength_decay", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableStrengthDecay); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableStrengthDecay, value); }},
    {"disable_cardio_decay", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableCardioDecay); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableCardioDecay, value); }},
    {"disable_hunger", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableHunger); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableHunger, value); }},
    {"disable_tiredness", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableTiredness); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableTiredness, value); }},
    {"disable_strength_cooldown", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableStrengthCooldown); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableStrengthCooldown, value); }},
    {"disable_cardio_cooldown", fitness_features::toggles_available,
        [] { return fitness_features::toggle_enabled(fitness_features::Toggle::DisableCardioCooldown); },
        [](bool value) { return fitness_features::set_toggle(fitness_features::Toggle::DisableCardioCooldown, value); }},
    {"auto_skip_journey", ride_skip::available, ride_skip::enabled, ride_skip::set_enabled},
    {"scooter_bros_credits", scooter_bros::available, scooter_bros::enabled, scooter_bros::set_enabled},
    {"better_scooter_delivery", scooter_delivery::available, scooter_delivery::enabled,
        scooter_delivery::set_enabled},
    {"scooter_bros_boats", [] { return watercraft::available() && loadout_anywhere::available(); },
        [] { return loadout_anywhere::enabled(loadout_anywhere::Toggle::ScooterBoats); },
        [](bool value) { return loadout_anywhere::set_enabled(loadout_anywhere::Toggle::ScooterBoats, value); }},
    {"no_bret_pickup_cooldown", bret_pickup::available, bret_pickup::enabled, bret_pickup::set_enabled},
    {"bret_pickups_as_lucia", bret_lucia::available, bret_lucia::enabled, bret_lucia::set_enabled},
    {"save_during_missions", mission_save::available, mission_save::enabled, mission_save::set_enabled},
    {"lock_lucia_profile", player_progress::criminal_record_available, [] { return player_progress::criminal_lock_enabled(0); },
        [](bool value) { return player_progress::set_criminal_lock(0, value); }},
    {"lock_jason_profile", player_progress::criminal_record_available, [] { return player_progress::criminal_lock_enabled(1); },
        [](bool value) { return player_progress::set_criminal_lock(1, value); }},
    {"lock_relationship", player_progress::relationship_available, player_progress::relationship_lock_enabled,
        player_progress::set_relationship_lock},
};

const TrainerOption* find_trainer_option(lua_State* state, int index) {
    const auto name = lua_string_view(state, index);
    for (const auto& option : kTrainerOptions) {
        if (name == option.name) return &option;
    }
    return nullptr;
}

int api_trainer_list(lua_State* state) {
    lua_createtable(state, static_cast<int>(std::size(kTrainerOptions)), 0);
    lua_Integer index = 0;
    for (const auto& option : kTrainerOptions) {
        lua_pushstring(state, option.name);
        lua_rawseti(state, -2, ++index);
    }
    return 1;
}

int api_trainer_available(lua_State* state) {
    const auto* option = find_trainer_option(state, 1);
    if (!option) return api_error(state, "unknown trainer option");
    lua_pushboolean(state, option->available());
    return 1;
}

int api_trainer_enabled(lua_State* state) {
    const auto* option = find_trainer_option(state, 1);
    if (!option) return api_error(state, "unknown trainer option");
    lua_pushboolean(state, option->enabled());
    return 1;
}

int api_trainer_set(lua_State* state) {
    const auto* option = find_trainer_option(state, 1);
    if (!option) return api_error(state, "unknown trainer option");
    if (!lua_isboolean(state, 2)) return api_error(state, "set expects an option name and a boolean");
    const bool value = lua_toboolean(state, 2) != 0;
    const bool has_values = !lua_isnoneornil(state, 3);
    // Skip requests that would not change anything, so scripts can reassert a state on
    // every tick without occupying the single shared player-action slot. New values for a
    // hold (another time or weather) are always applied.
    if (option->enabled() == value && !(value && has_values)) {
        lua_pushboolean(state, true);
        return 1;
    }
    // Like the menu, allow switching an option off even when its handlers are unavailable.
    if (value && !option->available()) return api_error(state, "trainer option is unavailable");
    if (value && option->enable_with) {
        if (const char* error = option->enable_with(state, 3)) return api_error(state, error);
        lua_pushboolean(state, true);
        return 1;
    }
    if (has_values) return api_error(state, "this trainer option takes no values");
    if (!option->set(value)) {
        return api_error(state, "trainer option request was rejected; another action may be pending");
    }
    lua_pushboolean(state, true);
    return 1;
}

// The menu's Remove tracker button: queues removal of the current vehicle's tracker. The result
// (removed, none fitted, not removable, cancelled) goes to the menu status and the log.
int api_trainer_remove_tracker(lua_State* state) {
    if (!trainer_features::tracker_available()) return api_error(state, "tracker removal is unavailable");
    if (trainer_features::tracker_pending()) return api_error(state, "a tracker removal is in progress");
    if (!trainer_features::remove_vehicle_tracker()) {
        return api_error(state, "tracker removal was rejected; another action may be pending");
    }
    lua_pushboolean(state, true);
    return 1;
}

int api_trainer_tracker_pending(lua_State* state) {
    lua_pushboolean(state, trainer_features::tracker_pending());
    return 1;
}

// ---- One-off actions: the menu's buttons (and its sliders that apply at once) by name. ----
// Every function called here queues its work for the game script thread or stores an atomic,
// like the switches above, so actions may run from timers, events and tabs.

// Reads an action's Lua arguments in order. The first problem is kept as the error, and the
// action is not run.
class ActionArgs {
public:
    ActionArgs(lua_State* state, int first) : state_(state), index_(first) {}
    [[nodiscard]] bool failed() const noexcept { return !error_.empty(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] lua_State* state() const noexcept { return state_; }
    int take() noexcept { return index_++; }
    void fail(std::string message) { if (!failed()) error_ = std::move(message); }

    double number(const char* name, double minimum, double maximum, std::optional<double> fallback = {}) {
        const int index = take();
        if (failed()) return minimum;
        if (lua_isnoneornil(state_, index) && fallback) return *fallback;
        const double value = lua_isnumber(state_, index) ? lua_tonumber(state_, index) : std::nan("");
        if (!(value >= minimum && value <= maximum)) {
            char text[160];
            std::snprintf(text, sizeof(text), "%s must be a number from %g to %g", name, minimum, maximum);
            fail(text);
            return minimum;
        }
        return value;
    }
    float real(const char* name, double minimum, double maximum, std::optional<double> fallback = {}) {
        return static_cast<float>(number(name, minimum, maximum, fallback));
    }
    int integer(const char* name, int minimum, int maximum, std::optional<int> fallback = {}) {
        const int index = take();
        if (failed()) return minimum;
        if (lua_isnoneornil(state_, index) && fallback) return *fallback;
        int is_integer{};
        const auto value = lua_tointegerx(state_, index, &is_integer);
        if (!is_integer || value < minimum || value > maximum) {
            fail(std::string(name) + " must be a whole number from " + std::to_string(minimum) + " to " +
                std::to_string(maximum));
            return minimum;
        }
        return static_cast<int>(value);
    }
    bool boolean(const char* name, std::optional<bool> fallback = {}) {
        const int index = take();
        if (failed()) return false;
        if (lua_isnoneornil(state_, index) && fallback) return *fallback;
        if (!lua_isboolean(state_, index)) {
            fail(std::string(name) + " must be true or false");
            return false;
        }
        return lua_toboolean(state_, index) != 0;
    }
    std::string text(const char* name) {
        const int index = take();
        if (failed()) return {};
        const auto value = lua_string_view(state_, index);
        if (value.empty()) fail(std::string(name) + " must be a non-empty string");
        return std::string(value);
    }

private:
    lua_State* state_;
    int index_;
    std::string error_;
};

struct WeaponEntry {
    std::uint32_t key;
    const char* name;
    int category;
};
constexpr WeaponEntry kWeapons[]{
#include "weapon_catalog.inc"
};
constexpr int kExplosiveCategory = 9;  // The menu caps explosive ammo at 99.

const WeaponEntry* weapon_argument(ActionArgs& args) {
    const int index = args.take();
    if (args.failed()) return nullptr;
    if (lua_isinteger(args.state(), index)) {
        const auto key = lua_tointeger(args.state(), index);
        for (const auto& weapon : kWeapons) if (weapon.key == key) return &weapon;
    } else if (const auto name = lua_string_view(args.state(), index); !name.empty()) {
        for (const auto& weapon : kWeapons) if (same_name(weapon.name, name)) return &weapon;
    }
    args.fail("weapon must be a weapon name or key from catalog(\"weapons\")");
    return nullptr;
}

// An entry of a named game catalogue (ammo types, weapon collections) by name.
std::optional<std::size_t> catalogue_argument(ActionArgs& args, const char* what, std::size_t count,
                                              std::string_view (*name_of)(std::size_t)) {
    const int index = args.take();
    if (args.failed()) return std::nullopt;
    const auto name = lua_string_view(args.state(), index);
    for (std::size_t i = 0; i < count && !name.empty(); ++i) if (same_name(name_of(i), name)) return i;
    args.fail(std::string(what));
    return std::nullopt;
}

// A vehicle model by internal or English display name; omitted, "" or "current": the model the
// player is in, as the menu's first entry.
std::optional<std::size_t> vehicle_argument(ActionArgs& args) {
    const int index = args.take();
    if (args.failed()) return std::nullopt;
    if (lua_isnoneornil(args.state(), index)) return 0;
    const auto name = lua_string_view(args.state(), index);
    if (lua_type(args.state(), index) == LUA_TSTRING && (name.empty() || same_name(name, "current"))) return 0;
    for (std::size_t i = 1; i < vehicle_spawn::preset_count() && !name.empty(); ++i) {
        if (same_name(vehicle_spawn::preset_internal_name(i), name) ||
            same_name(vehicle_spawn::preset_name(i), name)) return i;
    }
    args.fail("model must be a vehicle name from catalog(\"vehicles\"), or \"current\"");
    return std::nullopt;
}

int character_argument(ActionArgs& args) {
    const int index = args.take();
    if (args.failed()) return 0;
    const auto name = lua_string_view(args.state(), index);
    if (same_name(name, "lucia") || (lua_isinteger(args.state(), index) && lua_tointeger(args.state(), index) == 0))
        return 0;
    if (same_name(name, "jason") || (lua_isinteger(args.state(), index) && lua_tointeger(args.state(), index) == 1))
        return 1;
    args.fail("character must be \"lucia\" or \"jason\"");
    return 0;
}

fitness_features::Skill fitness_skill_argument(ActionArgs& args) {
    const int index = args.take();
    if (args.failed()) return fitness_features::Skill::Strength;
    const auto name = lua_string_view(args.state(), index);
    if (same_name(name, "strength")) return fitness_features::Skill::Strength;
    if (same_name(name, "cardio")) return fitness_features::Skill::Cardio;
    if (same_name(name, "focus")) return fitness_features::Skill::Focus;
    args.fail("skill must be \"strength\", \"cardio\", or \"focus\"");
    return fitness_features::Skill::Strength;
}

struct TrainerAction {
    const char* name;
    const char* arguments;     // shown by action_args(); "" when it takes none
    bool (*available)();
    bool (*run)(ActionArgs&);  // false: the trainer refused the request
};

bool always() noexcept { return true; }

using game_features::PositionStep;
using world_features::WorldDensity;

#define GF game_features
#define WF world_features
#define TF trainer_features
#define VS vehicle_spawn
#define PP player_progress
// An action with no arguments: the call's result is the action's result.
#define SIMPLE(name, available, call) {name, "", available, [](ActionArgs&) { return call; }}

constexpr TrainerAction kTrainerActions[]{
    // Teleport and saved locations
    SIMPLE("teleport_to_waypoint", GF::waypoint_teleport_available, GF::teleport_to_waypoint()),
    SIMPLE("undo_teleport", [] { return GF::teleport_undo_available() && !TF::teleport_busy(); },
        GF::undo_last_teleport()),
    SIMPLE("cancel_teleport", TF::teleport_busy, TF::cancel_teleport()),
    SIMPLE("clear_waypoint", GF::clear_waypoint_available, GF::clear_waypoint()),
    {"teleport_forward", "[metres 1-500, default 5]", [] { return GF::position_step_available(PositionStep::Forward); },
        [](ActionArgs& a) { const auto d = a.real("metres", 1, 500, 5);
            return !a.failed() && GF::step_current_target(PositionStep::Forward, d); }},
    {"teleport_up", "[metres 1-500, default 5]", [] { return GF::position_step_available(PositionStep::Up); },
        [](ActionArgs& a) { const auto d = a.real("metres", 1, 500, 5);
            return !a.failed() && GF::step_current_target(PositionStep::Up, d); }},
    {"teleport_down", "[metres 1-500, default 5]", [] { return GF::position_step_available(PositionStep::Down); },
        [](ActionArgs& a) { const auto d = a.real("metres", 1, 500, 5);
            return !a.failed() && GF::step_current_target(PositionStep::Down, d); }},
    {"teleport_to", "x, y, z", GF::coordinate_teleport_available, [](ActionArgs& a) {
        const auto x = a.real("x", -20000, 20000), y = a.real("y", -20000, 20000), z = a.real("z", -500, 5000);
        return !a.failed() && GF::teleport_current_target(x, y, z); }},
    {"set_heading", "degrees 0-359", GF::set_target_heading_available, [](ActionArgs& a) {
        const auto degrees = a.real("degrees", 0, 359);
        return !a.failed() && GF::set_current_target_heading(degrees); }},
    {"save_location", "name", GF::location_controls_available, [](ActionArgs& a) {
        auto name = a.text("name");
        return !a.failed() && GF::save_current_location(std::move(name)); }},
    {"teleport_to_location", "name", GF::location_controls_available, [](ActionArgs& a) {
        const auto name = a.text("name");
        if (a.failed()) return false;
        std::vector<saved_locations::Location> locations;
        saved_locations::load(locations);
        for (const auto& location : locations)
            if (same_name(location.name, name)) return GF::teleport_to_location(location);
        a.fail("no saved location named " + name + " (see catalog(\"locations\"))");
        return false; }},
    {"delete_location", "name", always, [](ActionArgs& a) {
        auto name = a.text("name");
        return !a.failed() && GF::remove_saved_location(std::move(name)); }},

    // Weapons
    {"acquire_weapon", "weapon (name or key), [ammo 1-999 (explosives 1-99), default 30]",
        [] { return GF::weapon_acquisition_available() && !GF::weapon_acquisition_pending(); },
        [](ActionArgs& a) {
            const auto* weapon = weapon_argument(a);
            const int ammo = a.integer("ammo", 1, weapon && weapon->category == kExplosiveCategory ? 99 : 999, 30);
            return !a.failed() && GF::acquire_weapon(weapon->key, static_cast<std::uint32_t>(ammo)); }},
    {"equip_weapon", "weapon (name or key)",
        [] { return GF::weapon_equip_available() && !GF::weapon_acquisition_pending(); },
        [](ActionArgs& a) { const auto* weapon = weapon_argument(a); return !a.failed() && GF::equip_weapon(weapon->key); }},
    {"set_ammo_by_type", "ammo type (name), amount 0-9999", GF::set_ammo_by_type_available, [](ActionArgs& a) {
        const auto type = catalogue_argument(a, "ammo type must be a name from catalog(\"ammo_types\")",
            GF::ammo_type_count(), GF::ammo_type_name);
        const int amount = a.integer("amount", 0, 9999);
        return !a.failed() && GF::set_ammo_by_type(*type, amount); }},
    {"give_weapon_collection", "collection (name)", GF::give_weapon_collection_available, [](ActionArgs& a) {
        const auto collection = catalogue_argument(a, "collection must be a name from catalog(\"weapon_collections\")",
            GF::weapon_collection_count(), GF::weapon_collection_name);
        return !a.failed() && GF::give_weapon_collection(*collection); }},
    SIMPLE("give_largest_weapon_collection",
        [] { return GF::weapon_collection_scan_available() && !GF::weapon_collection_scan_pending(); },
        GF::give_largest_weapon_collection()),
    SIMPLE("refill_current_weapon", GF::ammo_refill_available, GF::refill_current_weapon()),
    SIMPLE("fill_best_weapon_clip", GF::fill_best_weapon_clip_available, GF::fill_best_weapon_clip()),
    SIMPLE("drop_current_weapon", GF::weapon_drop_available, GF::drop_current_weapon()),
    SIMPLE("remove_all_ammo", GF::remove_all_ammo_available, GF::remove_all_ammo()),
    SIMPLE("hide_carried_weapons", GF::hide_carried_weapons_available, GF::hide_carried_weapons()),

    // World: clock, weather and effects
    {"set_clock", "hour 0-23, minute 0-59", WF::clock_available, [](ActionArgs& a) {
        const int hour = a.integer("hour", 0, 23), minute = a.integer("minute", 0, 59);
        return !a.failed() && WF::set_clock(hour, minute); }},
    {"clock_add_hours", "[hours -23 to 23, default 1]", WF::clock_available, [](ActionArgs& a) {
        const int hours = a.integer("hours", -23, 23, 1);
        if (a.failed()) return false;
        const auto world = world_state();
        if (!world || world->hour < 0) {
            a.fail("the game clock has not been read yet; retry");
            return false;
        }
        return WF::set_clock(((world->hour + hours) % 24 + 24) % 24, std::max(world->minute, 0)); }},
    {"set_clock_speed", "multiplier 0.1-30", WF::clock_speed_available, [](ActionArgs& a) {
        const auto speed = a.real("multiplier", 0.1, 30); return !a.failed() && WF::set_clock_speed(speed); }},
    SIMPLE("restore_clock_speed", WF::clock_speed_available, WF::restore_clock_speed()),
    {"set_time_scale", "scale 0.1-2 (sets the game speed and turns game_speed on)", WF::time_scale_available,
        [](ActionArgs& a) {
            const auto scale = a.real("scale", WF::kMinTimeScale, WF::kMaxTimeScale);
            if (a.failed()) return false;
            WF::set_time_scale_target(static_cast<float>(scale));
            return WF::set_time_scale_enabled(true); }},
    SIMPLE("restore_time_scale", WF::time_scale_available, WF::set_time_scale_enabled(false)),
    {"set_traffic_density", "multiplier 0-3 (used while traffic_density is on)",
        [] { return WF::world_density_available(WorldDensity::Traffic); }, [](ActionArgs& a) {
            const auto value = a.real("multiplier", 0, 3);
            if (!a.failed()) WF::set_world_density_multiplier(WorldDensity::Traffic, value);
            return !a.failed(); }},
    {"set_pedestrian_density", "multiplier 0-3 (used while pedestrian_density is on)",
        [] { return WF::world_density_available(WorldDensity::Pedestrians); }, [](ActionArgs& a) {
            const auto value = a.real("multiplier", 0, 3);
            if (!a.failed()) WF::set_world_density_multiplier(WorldDensity::Pedestrians, value);
            return !a.failed(); }},
    {"set_weather", "weather (name from catalog(\"weather\"), or hash)", WF::weather_available, [](ActionArgs& a) {
        std::uint32_t hash{};
        if (!weather_hash(a.state(), a.take(), hash)) a.fail("weather must be a name from catalog(\"weather\"), or a hash");
        return !a.failed() && WF::set_weather(hash); }},
    SIMPLE("restore_weather", WF::weather_available, WF::restore_weather()),
    SIMPLE("random_weather", WF::random_weather_available, WF::set_random_weather()),
    SIMPLE("clear_weather_override", WF::clear_weather_override_available, WF::clear_weather_override()),
    {"set_wind_direction", "radians 0-6.28", WF::wind_direction_available, [](ActionArgs& a) {
        const auto direction = a.real("radians", 0, 6.28); return !a.failed() && WF::set_wind_direction(direction); }},
    {"set_gravity_level", "level: 0 normal, 1 low, 2 very low, 3 none", WF::gravity_level_available,
        [](ActionArgs& a) { const int level = a.integer("level", 0, 3); return !a.failed() && WF::set_gravity_level(level); }},
    {"clear_area", "[radius 5-300, default 30]", GF::world_clear_area_available, [](ActionArgs& a) {
        const auto r = a.real("radius", 5, 300, 30); return !a.failed() && GF::clear_area_around_player(r); }},
    {"stop_fires", "[radius 5-300, default 30]", GF::stop_fires_available, [](ActionArgs& a) {
        const auto r = a.real("radius", 5, 300, 30); return !a.failed() && GF::stop_fires_around_player(r); }},
    {"repair_nearby_vehicles", "[radius 5-300, default 30]", GF::repair_nearby_vehicles_available, [](ActionArgs& a) {
        const auto r = a.real("radius", 5, 300, 30); return !a.failed() && GF::repair_nearby_vehicles(r); }},
    {"launch_nearby_vehicles", "[radius 5-300, default 30]", GF::launch_nearby_vehicles_available, [](ActionArgs& a) {
        const auto r = a.real("radius", 5, 300, 30); return !a.failed() && GF::launch_nearby_vehicles(r); }},
    {"explode_nearby_vehicles", "[radius 5-300, default 30]", GF::explode_nearby_vehicles_available, [](ActionArgs& a) {
        const auto r = a.real("radius", 5, 300, 30); return !a.failed() && GF::explode_nearby_vehicles(r); }},
    {"set_camera_shake", "amplitude 0-5", GF::set_camera_shake_available, [](ActionArgs& a) {
        const auto amplitude = a.real("amplitude", 0, 5); return !a.failed() && GF::set_camera_shake(amplitude); }},
    SIMPLE("stop_camera_shake", GF::stop_camera_shaking_available, GF::stop_camera_shaking()),
    {"set_timecycle_strength", "strength 0-2", GF::set_timecycle_strength_available, [](ActionArgs& a) {
        const auto strength = a.real("strength", 0, 2); return !a.failed() && GF::set_timecycle_strength(strength); }},
    SIMPLE("clear_screen_effects", GF::clear_screen_effects_available, GF::clear_screen_effects()),
    SIMPLE("skip_radio_station", GF::skip_radio_station_available, GF::skip_radio_station()),
    {"explosion_ahead", "[type 0-80, default 0]", GF::create_explosion_ahead_available, [](ActionArgs& a) {
        const int type = a.integer("type", 0, 80, 0); return !a.failed() && GF::create_explosion_ahead(type); }},

    // Player
    SIMPLE("restore_health", GF::health_available, GF::restore_health()),
    SIMPLE("restore_vitals", GF::vitals_available, GF::restore_vitals()),
    {"set_vital", "index 0-5, fraction 0-1", GF::set_player_vital_available, [](ActionArgs& a) {
        const int index = a.integer("index", 0, 5);
        const auto fraction = a.real("fraction", 0, 1);
        return !a.failed() && GF::set_player_vital(index, fraction); }},
    {"set_max_health", "health 100-10000", GF::set_player_max_health_available, [](ActionArgs& a) {
        const int health = a.integer("health", 100, 10000); return !a.failed() && GF::set_player_max_health(health); }},
    {"set_health_recharge", "multiplier 0-20", GF::set_health_recharge_multiplier_available, [](ActionArgs& a) {
        const auto value = a.real("multiplier", 0, 20); return !a.failed() && GF::set_health_recharge_multiplier(value); }},
    {"set_opacity", "alpha 0-255", GF::set_player_opacity_available, [](ActionArgs& a) {
        const int alpha = a.integer("alpha", 0, 255); return !a.failed() && GF::set_player_opacity(alpha); }},
    SIMPLE("clean_player", GF::player_clean_available, GF::clean_player()),
    SIMPLE("activate_special_ability", GF::special_ability_activate_available, GF::activate_special_ability()),
    SIMPLE("launch_upward", GF::launch_upward_available, GF::launch_upward()),
    SIMPLE("jump", GF::jump_player_available, GF::jump_player()),
    SIMPLE("suicide", GF::suicide_player_available, GF::suicide_player()),
    SIMPLE("extinguish_player", GF::extinguish_player_available, GF::extinguish_player()),
    {"set_accuracy", "accuracy 0-100", GF::player_accuracy_available, [](ActionArgs& a) {
        const int accuracy = a.integer("accuracy", 0, 100); return !a.failed() && GF::set_player_accuracy(accuracy); }},
    {"set_sweat", "sweat 0-100", GF::player_sweat_available, [](ActionArgs& a) {
        const auto sweat = a.real("sweat", 0, 100); return !a.failed() && GF::set_player_sweat(sweat); }},
    {"set_move_rate", "multiplier 0.2-5 (used while fast_run is on)", always, [](ActionArgs& a) {
        const auto rate = a.real("multiplier", 0.2, 5);
        if (!a.failed()) GF::set_move_rate_multiplier(rate);
        return !a.failed(); }},
    SIMPLE("refill_armour", TF::armour_available, TF::refill_armour()),
    SIMPLE("clone_player", [] { return TF::spawn_player_clone_available() && !TF::ped_spawn_pending(); },
        TF::spawn_player_clone()),
    {"spawn_ped", "model key (hexadecimal)", [] { return TF::ped_spawn_available() && !TF::ped_spawn_pending(); },
        [](ActionArgs& a) { const auto model = a.text("model key"); return !a.failed() && TF::spawn_ped(model); }},
    SIMPLE("delete_spawned_peds",
        [] { return TF::ped_spawn_available() && (TF::ped_spawn_pending() || TF::spawned_ped_count() != 0); },
        TF::delete_spawned_peds()),
    SIMPLE("restore_stamina", GF::stamina_available, GF::restore_stamina()),
    SIMPLE("get_unstuck", GF::get_unstuck_available, GF::get_unstuck()),
    {"bring_secondary_player", "[distance 1-50, default 6]", GF::secondary_player_available, [](ActionArgs& a) {
        const auto distance = a.real("distance", 1, 50, 6); return !a.failed() && GF::bring_secondary_player(distance); }},
    SIMPLE("teleport_to_secondary_player", GF::secondary_player_available, GF::teleport_to_secondary_player()),
    {"set_stamina_modifiers", "depletion 0-5, recharge 0-5", GF::stamina_modifiers_available, [](ActionArgs& a) {
        const auto depletion = a.real("depletion", 0, 5), recharge = a.real("recharge", 0, 5);
        return !a.failed() && GF::set_stamina_modifiers(depletion, recharge); }},
    SIMPLE("reset_stamina_modifiers", GF::stamina_modifiers_available, GF::reset_stamina_modifiers()),
    {"set_focus_depletion", "depletion 0-5", GF::focus_depletion_available, [](ActionArgs& a) {
        const auto depletion = a.real("depletion", 0, 5);
        return !a.failed() && GF::set_focus_depletion(depletion); }},
    SIMPLE("reset_focus_depletion", GF::focus_depletion_available, GF::reset_focus_depletion()),

    // Wanted level and progress
    SIMPLE("clear_wanted_level", GF::wanted_level_available, GF::clear_wanted_level()),
    {"set_wanted_level", "level 0-5", GF::wanted_level_available, [](ActionArgs& a) {
        const int level = a.integer("level", 0, 5); return !a.failed() && GF::set_wanted_level(level); }},
    {"set_max_wanted_level", "level 0-6", GF::wanted_level_available, [](ActionArgs& a) {
        const int level = a.integer("level", 0, 6); return !a.failed() && GF::set_max_wanted_level(level); }},
    {"add_cash", "amount 1-10000000", [] { return PP::cash_transactions_available() && !PP::cash_busy(); },
        [](ActionArgs& a) { const auto amount = a.number("amount", 1, 10000000);
            return !a.failed() && PP::add_cash(static_cast<std::int64_t>(amount)); }},
    {"add_bank", "amount 1-999999999", [] { return PP::bank_available() && !PP::cash_busy(); },
        [](ActionArgs& a) { const auto amount = a.number("amount", 1, 999999999);
            return !a.failed() && PP::add_bank(static_cast<std::int64_t>(amount)); }},
    {"set_bank", "amount 1-999999999", [] { return PP::bank_available() && !PP::cash_busy(); },
        [](ActionArgs& a) { const auto amount = a.number("amount", 1, 999999999);
            return !a.failed() && PP::set_bank(static_cast<std::int64_t>(amount)); }},
    SIMPLE("deposit_all_cash", [] { return PP::deposit_all_available() && !PP::cash_busy(); }, PP::deposit_all_cash()),
    {"set_attributes", "character (\"lucia\" or \"jason\"), four ranks 0-100", PP::attributes_available,
        [](ActionArgs& a) {
            const int character = character_argument(a);
            int ranks[4]{};
            for (auto& rank : ranks) rank = a.integer("rank", 0, 100);
            return !a.failed() && PP::set_attributes(character, ranks); }},
    {"set_criminal_record", "character (\"lucia\" or \"jason\"), level 0-3 (0 Psycho, 1 Violent, 2 Hardened, 3 Professional)", PP::criminal_record_available,
        [](ActionArgs& a) {
            const int character = character_argument(a);
            const int level = a.integer("level", 0, 3);
            return !a.failed() && PP::set_criminal_record(character, level); }},
    {"set_criminal_profile", "character (\"lucia\" or \"jason\"), profile 0-4 (Professional, Hardened, Violent, Psycho, "
        "Irredeemable)", PP::criminal_record_available, [](ActionArgs& a) {
            const int character = character_argument(a);
            const int profile = a.integer("profile", 0, PP::criminal_profile_count - 1);
            return !a.failed() && PP::set_criminal_profile(character, profile); }},
    {"set_criminal_score", "character (\"lucia\" or \"jason\"), score -100-10", PP::criminal_record_available,
        [](ActionArgs& a) {
            const int character = character_argument(a);
            const int score = a.integer("score", PP::criminal_score_min, PP::criminal_score_max);
            return !a.failed() && PP::set_criminal_score(character, score); }},
    {"set_relationship", "points 0-100", PP::relationship_available, [](ActionArgs& a) {
        const int points = a.integer("points", 0, 100); return !a.failed() && PP::set_relationship(points); }},
    {"increase_fitness_level", "character (\"lucia\" or \"jason\"), skill (\"strength\", \"cardio\", or \"focus\")",
        fitness_features::level_up_available, [](ActionArgs& a) {
            const int character = character_argument(a);
            const auto skill = fitness_skill_argument(a);
            return !a.failed() && fitness_features::increase_level(character, skill); }},
    {"set_fitness_multiplier", "skill (\"strength\", \"cardio\", or \"focus\"), multiplier (1, 2, 4, 8, or 16)",
        fitness_features::multiplier_available, [](ActionArgs& a) {
            const auto skill = fitness_skill_argument(a);
            const int multiplier = a.integer("multiplier", 1, 16);
            if (a.failed()) return false;
            if (!fitness_features::valid_multiplier(multiplier)) {
                a.fail("multiplier must be 1, 2, 4, 8, or 16");
                return false;
            }
            return fitness_features::set_multiplier(skill, multiplier); }},

    // Vehicles
    SIMPLE("refresh_vehicle_catalog",
        [] { return VS::runtime_catalog_available() && !VS::runtime_catalog_refresh_pending() && !VS::busy(); },
        VS::refresh_runtime_catalog()),
    SIMPLE("collect_nearby_vehicle_models", VS::collect_nearby_vehicle_models_available,
        VS::collect_nearby_vehicle_models()),
    {"spawn_vehicle", "[model (name, default: the current model)], [distance 1-50, default 6], "
        "[enter false], [unlocked false], [game placement false]",
        [] { return VS::available() && !VS::busy() && !VS::unlock_pending(); }, [](ActionArgs& a) {
            const auto preset = vehicle_argument(a);
            const auto distance = a.real("distance", 1, 50, 6);
            const bool enter = a.boolean("enter", false), unlocked = a.boolean("unlocked", false),
                by_game = a.boolean("game placement", false);
            if (enter && !VS::seat_available()) a.fail("entering the spawned vehicle is unavailable");
            if (unlocked && !VS::unlocked_spawn_available()) a.fail("unlocked spawning is unavailable");
            if (by_game && !VS::game_placement_available()) a.fail("the game's spawn placement is unavailable");
            return !a.failed() && VS::spawn(*preset, distance, enter && !by_game, unlocked && !by_game, by_game); }},
    SIMPLE("cancel_vehicle_spawn", VS::busy, VS::cancel()),
    SIMPLE("repair_vehicle", GF::vehicle_repair_available, GF::repair_current_vehicle()),
    SIMPLE("burst_tyres", GF::burst_vehicle_tyres_available, GF::burst_current_vehicle_tyres()),
    SIMPLE("explode_vehicle", GF::explode_vehicle_available, GF::explode_current_vehicle()),
    SIMPLE("remove_tracker", [] { return TF::tracker_available() && !TF::tracker_pending(); },
        TF::remove_vehicle_tracker()),
    SIMPLE("unlock_vehicle", [] { return VS::unlocked_spawn_available() && !VS::unlock_pending() && !VS::busy(); },
        VS::unlock_current_vehicle()),
    SIMPLE("warp_into_nearest_vehicle",
        [] { return VS::warp_nearest_available() && !VS::warp_nearest_pending() && !VS::busy(); },
        VS::warp_into_nearest_vehicle()),
    {"boost_vehicle", "[speed 5-150 m/s, default: the last one set, 40 at first]", GF::vehicle_boost_available,
        [](ActionArgs& a) {
            if (!lua_isnoneornil(a.state(), 2)) {
                const auto speed = a.real("speed", 5, 150);
                if (!a.failed()) GF::set_vehicle_boost_speed(speed);
            }
            return !a.failed() && GF::boost_current_vehicle(); }},
    SIMPLE("stop_vehicle", GF::vehicle_boost_available, GF::stop_current_vehicle()),
    {"set_power_increase", "value 0.5-10", GF::set_vehicle_power_increase_available, [](ActionArgs& a) {
        const auto value = a.real("value", 0.5, 10); return !a.failed() && GF::set_vehicle_power_increase(value); }},
    {"set_max_speed", "speed 5-300 m/s", GF::set_vehicle_max_speed_available, [](ActionArgs& a) {
        const auto speed = a.real("speed", 5, 300); return !a.failed() && GF::set_vehicle_max_speed(speed); }},
    {"set_steer_bias", "bias -1 to 1", GF::set_vehicle_steer_bias_available, [](ActionArgs& a) {
        const auto bias = a.real("bias", -1, 1); return !a.failed() && GF::set_vehicle_steer_bias(bias); }},
    {"vehicle_engine", "on (true or false)", GF::vehicle_controls_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_engine(on); }},
    SIMPLE("kill_engine", GF::kill_vehicle_engine_available, GF::kill_current_vehicle_engine()),
    SIMPLE("fill_fuel", GF::vehicle_fuel_value_available, GF::set_current_vehicle_fuel_value(1.0f)),
    SIMPLE("empty_fuel", GF::vehicle_fuel_value_available, GF::set_current_vehicle_fuel_value(0.0f)),
    SIMPLE("clean_vehicle", GF::vehicle_controls_available, GF::clean_current_vehicle()),
    SIMPLE("dirty_vehicle", GF::vehicle_controls_available, GF::dirty_current_vehicle()),
    SIMPLE("upright_vehicle", GF::vehicle_controls_available, GF::upright_current_vehicle()),
    SIMPLE("launch_vehicle", GF::launch_vehicle_available, GF::launch_current_vehicle()),
    SIMPLE("mark_vehicle_owned", GF::mark_vehicle_owned_available, GF::mark_current_vehicle_owned()),
    SIMPLE("extinguish_vehicle", GF::extinguish_vehicle_available, GF::extinguish_current_vehicle()),
    {"vehicle_handbrake", "on (true or false)", GF::vehicle_handbrake_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_handbrake(on); }},
    {"vehicle_burnout", "on (true or false)", GF::vehicle_burnout_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_burnout(on); }},
    {"vehicle_alarm", "on (true or false)", GF::vehicle_alarm_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_alarm(on); }},
    {"vehicle_seatbelt", "on (true or false)", GF::vehicle_seatbelt_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_seatbelt(on); }},
    {"vehicle_hazards", "on (true or false)", GF::vehicle_hazards_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_hazards(on); }},
    {"vehicle_interior_light", "on (true or false)", GF::vehicle_interior_light_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_interior_light(on); }},
    {"vehicle_fullbeam", "on (true or false)", GF::set_vehicle_fullbeam_available, [](ActionArgs& a) {
        const bool on = a.boolean("on"); return !a.failed() && GF::set_vehicle_fullbeam(on); }},
    {"set_vehicle_lights", "mode: 0 normal, 1 off, 2 on, 3 on (mode 3)", GF::vehicle_lights_available,
        [](ActionArgs& a) { const int mode = a.integer("mode", 0, 3); return !a.failed() && GF::set_vehicle_lights(mode); }},
    {"set_door_lock", "status: 0 none, 1 unlocked, 2 locked, 3 locked for the player, 4 player locked inside",
        GF::set_vehicle_door_lock_available, [](ActionArgs& a) {
            const int status = a.integer("status", 0, 4); return !a.failed() && GF::set_vehicle_door_lock(status); }},
    SIMPLE("open_doors", GF::vehicle_doors_available, GF::open_vehicle_doors()),
    SIMPLE("close_doors", GF::vehicle_doors_available, GF::close_vehicle_doors()),
    SIMPLE("break_doors", GF::break_vehicle_doors_available, GF::break_current_vehicle_doors()),
    {"toggle_extra", "extra 0-14", GF::vehicle_extra_available, [](ActionArgs& a) {
        const int extra = a.integer("extra", 0, 14); return !a.failed() && GF::toggle_vehicle_extra(extra); }},
};

#undef SIMPLE
#undef GF
#undef WF
#undef TF
#undef VS
#undef PP

const TrainerAction* find_trainer_action(lua_State* state, int index) {
    const auto name = lua_string_view(state, index);
    for (const auto& action : kTrainerActions) if (name == action.name) return &action;
    return nullptr;
}

int api_trainer_actions(lua_State* state) {
    lua_createtable(state, static_cast<int>(std::size(kTrainerActions)), 0);
    lua_Integer index = 0;
    for (const auto& action : kTrainerActions) {
        lua_pushstring(state, action.name);
        lua_rawseti(state, -2, ++index);
    }
    return 1;
}

int api_trainer_action_args(lua_State* state) {
    const auto* action = find_trainer_action(state, 1);
    if (!action) return api_error(state, "unknown trainer action");
    lua_pushstring(state, action->arguments);
    return 1;
}

int api_trainer_action_available(lua_State* state) {
    const auto* action = find_trainer_action(state, 1);
    if (!action) return api_error(state, "unknown trainer action");
    lua_pushboolean(state, action->available());
    return 1;
}

int api_trainer_run(lua_State* state) {
    const auto* action = find_trainer_action(state, 1);
    if (!action) return api_error(state, "unknown trainer action");
    if (!action->available()) return api_error(state, "trainer action is unavailable");
    ActionArgs args(state, 2);
    const bool accepted = action->run(args);
    if (args.failed()) return api_error(state, args.error().c_str());
    if (!accepted) return api_error(state, "trainer action was rejected; another action may be pending");
    lua_pushboolean(state, true);
    return 1;
}

// Names scripts can pass to actions: catalog("weapons" | "ammo_types" | "weapon_collections" |
// "vehicles" | "locations" | "weather").
int api_trainer_catalog(lua_State* state) {
    const auto kind = lua_string_view(state, 1);
    std::vector<std::string> names;
    if (kind == "weapons") {
        for (const auto& weapon : kWeapons) names.emplace_back(weapon.name);
    } else if (kind == "ammo_types") {
        for (std::size_t i = 0; i < game_features::ammo_type_count(); ++i)
            names.emplace_back(game_features::ammo_type_name(i));
    } else if (kind == "weapon_collections") {
        for (std::size_t i = 0; i < game_features::weapon_collection_count(); ++i)
            names.emplace_back(game_features::weapon_collection_name(i));
    } else if (kind == "vehicles") {
        for (std::size_t i = 1; i < vehicle_spawn::preset_count(); ++i)
            names.emplace_back(vehicle_spawn::preset_internal_name(i));
    } else if (kind == "locations") {
        std::vector<saved_locations::Location> locations;
        saved_locations::load(locations);
        for (const auto& location : locations) names.push_back(location.name);
    } else if (kind == "weather") {
        // Empty until the game has been read (a couple of seconds after the runtime starts).
        if (const auto world = world_state())
            for (const auto type : world->weather_types) {
                if (const auto* name = world_features::weather_internal_name(type)) {
                    names.emplace_back(name);
                } else {
                    char hash[16];
                    std::snprintf(hash, sizeof(hash), "0x%08X", static_cast<unsigned>(type));
                    names.emplace_back(hash);
                }
            }
    } else {
        return api_error(state,
            "catalog expects weapons, ammo_types, weapon_collections, vehicles, locations or weather");
    }
    lua_createtable(state, static_cast<int>(names.size()), 0);
    lua_Integer index = 0;
    for (const auto& name : names) {
        lua_pushlstring(state, name.data(), name.size());
        lua_rawseti(state, -2, ++index);
    }
    return 1;
}

int ui_text(lua_State* state) {
    std::size_t length{};
    const char* value = luaL_checklstring(state, 1, &length);
    ImGui::TextUnformatted(value, value + length);
    return 0;
}

int ui_button(lua_State* state) {
    std::size_t length{};
    const char* label = luaL_checklstring(state, 1, &length);
    lua_pushboolean(state, ImGui::Button(std::string(label, length).c_str()));
    return 1;
}

int ui_checkbox(lua_State* state) {
    std::size_t length{};
    const char* label = luaL_checklstring(state, 1, &length);
    bool value = lua_toboolean(state, 2) != 0;
    const bool changed = ui_style::checkbox(std::string(label, length).c_str(), &value);
    lua_pushboolean(state, changed);
    lua_pushboolean(state, value);
    return 2;
}

int ui_slider_int(lua_State* state) {
    std::size_t length{};
    const char* label = luaL_checklstring(state, 1, &length);
    int value = static_cast<int>(luaL_checkinteger(state, 2));
    const int minimum = static_cast<int>(luaL_checkinteger(state, 3));
    const int maximum = static_cast<int>(luaL_checkinteger(state, 4));
    if (minimum > maximum) return luaL_error(state, "slider minimum exceeds maximum");
    const bool changed = ImGui::SliderInt(std::string(label, length).c_str(), &value, minimum, maximum);
    lua_pushboolean(state, changed);
    lua_pushinteger(state, value);
    return 2;
}

int ui_separator(lua_State*) {
    ImGui::Separator();
    return 0;
}

void add_api_function(lua_State* state, Script& script, const char* name,
                      lua_CFunction function) {
    push_script_closure(state, script, function);
    lua_setfield(state, -2, name);
}

void register_api(Script& script) {
    auto* state = script.state;
    lua_newtable(state);
    add_api_function(state, script, "log", api_log);
    add_api_function(state, script, "register_tab", api_register_tab);
    add_api_function(state, script, "on_tick", api_on_tick);
    add_api_function(state, script, "on_event", api_on_event);

    lua_newtable(state);
    add_api_function(state, script, "invoke", api_native_invoke);
    lua_setfield(state, -2, "native");

    lua_newtable(state);
    add_api_function(state, script, "find_pattern", api_find_pattern);
    add_api_function(state, script, "read", api_memory_read);
    add_api_function(state, script, "write", api_memory_write);
    lua_setfield(state, -2, "memory");

    lua_newtable(state);
    add_api_function(state, script, "list", api_trainer_list);
    add_api_function(state, script, "available", api_trainer_available);
    add_api_function(state, script, "enabled", api_trainer_enabled);
    add_api_function(state, script, "set", api_trainer_set);
    add_api_function(state, script, "remove_tracker", api_trainer_remove_tracker);
    add_api_function(state, script, "tracker_pending", api_trainer_tracker_pending);
    add_api_function(state, script, "actions", api_trainer_actions);
    add_api_function(state, script, "action_args", api_trainer_action_args);
    add_api_function(state, script, "action_available", api_trainer_action_available);
    add_api_function(state, script, "run", api_trainer_run);
    add_api_function(state, script, "catalog", api_trainer_catalog);
    lua_setfield(state, -2, "trainer");

    lua_setglobal(state, "gta6master");
}

void register_ui_api(lua_State* state) {
    lua_newtable(state);
    lua_pushcfunction(state, ui_text);
    lua_setfield(state, -2, "text");
    lua_pushcfunction(state, ui_button);
    lua_setfield(state, -2, "button");
    lua_pushcfunction(state, ui_checkbox);
    lua_setfield(state, -2, "checkbox");
    lua_pushcfunction(state, ui_slider_int);
    lua_setfield(state, -2, "slider_int");
    lua_pushcfunction(state, ui_separator);
    lua_setfield(state, -2, "separator");
}

void remove_global(lua_State* state, const char* name) {
    lua_pushnil(state);
    lua_setglobal(state, name);
}

bool load_script(std::unique_ptr<Script>& script) {
    script->state = lua_newstate(script_allocator, script.get());
    if (!script->state) {
        script->error = "could not create Lua state within the memory limit";
        return false;
    }
    luaL_requiref(script->state, "_G", luaopen_base, 1);
    lua_pop(script->state, 1);
    luaL_requiref(script->state, "table", luaopen_table, 1);
    lua_pop(script->state, 1);
    luaL_requiref(script->state, "string", luaopen_string, 1);
    lua_pop(script->state, 1);
    luaL_requiref(script->state, "math", luaopen_math, 1);
    lua_pop(script->state, 1);
    luaL_requiref(script->state, "utf8", luaopen_utf8, 1);
    lua_pop(script->state, 1);
    for (const char* name : {"io", "os", "package", "require", "debug", "dofile",
                              "loadfile", "loadstring", "load", "coroutine"}) {
        remove_global(script->state, name);
    }
    register_api(*script);

    std::ifstream file(script->path, std::ios::binary);
    if (!file) {
        script->error = "could not open script file";
        return false;
    }
    file.seekg(0, std::ios::end);
    const auto length = file.tellg();
    if (length < 0 || static_cast<std::uint64_t>(length) > kScriptFileLimit) {
        script->error = "script file exceeds the 1 MiB limit";
        return false;
    }
    std::string source(static_cast<std::size_t>(length), '\0');
    file.seekg(0, std::ios::beg);
    if (!source.empty() && !file.read(source.data(), static_cast<std::streamsize>(source.size()))) {
        script->error = "could not read script file";
        return false;
    }
    script->loading = true;
    if (luaL_loadbufferx(script->state, source.data(), source.size(), script->name.c_str(), "t") != 0 ||
        !run_protected(*script, 0, 0)) {
        script->loading = false;
        if (script->error.empty()) {
            const char* message = lua_tostring(script->state, -1);
            script->error = message ? message : "script could not be compiled";
            lua_pop(script->state, 1);
        }
        return false;
    }
    script->loading = false;
    gta6master_log::write("Loaded Lua script " + script->name + " (" +
        std::to_string(script->tabs.size()) + " tab(s), " +
        std::to_string(script->ticks.size()) + " timer(s), " +
        std::to_string(script->events.size()) + " event(s)).");
    return true;
}

void load_all_scripts() {
    for (auto& script : g_scripts) script->accepting_memory_requests = false;
    cancel_queued_memory_requests();
    g_scripts.clear();
    std::error_code error;
    std::filesystem::directory_iterator entry(g_script_directory, error);
    if (error) {
        gta6master_log::write("Lua scripts directory could not be read.");
        return;
    }
    for (const auto& file : entry) {
        if (!file.is_regular_file(error) || error || file.path().extension() != L".lua") continue;
        auto script = std::make_unique<Script>();
        script->id = ++g_next_script_id;
        script->path = file.path();
        script->name = path_utf8(file.path().filename());
        load_script(script);
        if (!script->error.empty()) {
            gta6master_log::write("Lua " + script->name + " failed to load: " + script->error);
        }
        g_scripts.push_back(std::move(script));
    }
}

void invoke_tab(Script& script, const ScriptTab& tab) {
    lua_rawgeti(script.state, LUA_REGISTRYINDEX, tab.callback_ref);
    register_ui_api(script.state);
    if (!run_protected(script, 1, 0)) return;
}

void invoke_tick(Script& script, const ScriptTick& tick) {
    lua_rawgeti(script.state, LUA_REGISTRYINDEX, tick.callback_ref);
    run_protected(script, 0, 0);
}

void invoke_event(Script& script, const ScriptEvent& event) {
    lua_rawgeti(script.state, LUA_REGISTRYINDEX, event.callback_ref);
    lua_pushlstring(script.state, event.name.data(), event.name.size());
    run_protected(script, 1, 0);
}

void push_typed_result(lua_State* state, NativeType type, const void* data) {
    const auto push_integer = [&](auto tag) {
        using Value = decltype(tag);
        Value value{};
        std::memcpy(&value, data, sizeof(value));
        lua_pushinteger(state, static_cast<lua_Integer>(value));
    };
    switch (type) {
        case NativeType::Boolean: {
            lua_pushboolean(state, *static_cast<const unsigned char*>(data) != 0);
            break;
        }
        case NativeType::Int8: push_integer(std::int8_t{}); break;
        case NativeType::UInt8: push_integer(std::uint8_t{}); break;
        case NativeType::Int16: push_integer(std::int16_t{}); break;
        case NativeType::UInt16: push_integer(std::uint16_t{}); break;
        case NativeType::Int32: push_integer(std::int32_t{}); break;
        case NativeType::UInt32: push_integer(std::uint32_t{}); break;
        case NativeType::Int64: push_integer(std::int64_t{}); break;
        case NativeType::UInt64: push_integer(std::uint64_t{}); break;
        case NativeType::Pointer:
        case NativeType::String: push_integer(std::uintptr_t{}); break;
        case NativeType::Float: {
            float value{};
            std::memcpy(&value, data, sizeof(value));
            lua_pushnumber(state, value);
            break;
        }
        case NativeType::Double: {
            double value{};
            std::memcpy(&value, data, sizeof(value));
            lua_pushnumber(state, value);
            break;
        }
        case NativeType::Guid:
        case NativeType::Ped: {
            NativePed guid{};
            std::memcpy(&guid, data, sizeof(guid));
            lua_createtable(state, 2, 0);
            lua_pushinteger(state, static_cast<lua_Integer>(guid.Low));
            lua_rawseti(state, -2, 1);
            lua_pushinteger(state, static_cast<lua_Integer>(guid.High));
            lua_rawseti(state, -2, 2);
            break;
        }
        case NativeType::Vector3: {
            NativeVector3 value{};
            std::memcpy(&value, data, sizeof(value));
            lua_createtable(state, 3, 0);
            lua_pushnumber(state, value.x);
            lua_rawseti(state, -2, 1);
            lua_pushnumber(state, value.y);
            lua_rawseti(state, -2, 2);
            lua_pushnumber(state, value.z);
            lua_rawseti(state, -2, 3);
            break;
        }
        case NativeType::Void: break;
    }
}

// What a script's callback gets as its error when the Native faulted. The log has the same hash and
// code from native_invoker::call_guarded. The second sentence is for the script's author: every
// Native handler takes the engine's Native mutex and releases it only after its worker returns, so
// a fault caught here can leave that (or a lock of the Native's own) held by the script thread.
constexpr std::size_t kNativeFaultMessageSize = 192;
void native_fault_message(char* out, std::size_t size, std::uint64_t hash, std::uint32_t code) {
    std::snprintf(out, size,
        "Native 0x%016llX faulted (0x%08lX); call skipped. Fix the script: a faulted Native can leave a game lock held.",
        static_cast<unsigned long long>(hash), static_cast<unsigned long>(code));
}

int deliver_native_completion(lua_State* state) {
    const auto& completion = *static_cast<const NativeCompletion*>(lua_touserdata(state, 1));
    const auto callback_ref = lua_tointeger(state, 2);
    lua_rawgeti(state, LUA_REGISTRYINDEX, callback_ref);
    lua_pushboolean(state, completion.error == nullptr && completion.fault_code == 0);
    int argument_count = 1;
    if (completion.fault_code) {
        char message[kNativeFaultMessageSize];
        native_fault_message(message, sizeof(message), completion.fault_hash, completion.fault_code);
        lua_pushstring(state, message);
        ++argument_count;
    } else if (completion.error) {
        lua_pushstring(state, completion.error);
        ++argument_count;
    } else if (completion.result_type != NativeType::Void) {
        push_typed_result(state, completion.result_type, completion.result.data());
        ++argument_count;
    }
    lua_call(state, argument_count, 0);
    return 0;
}

void process_native_completions() {
    std::array<NativeCompletion, kMaximumPendingNativeCalls> completions;
    std::size_t count{};
    {
        std::lock_guard lock(g_native_completion_mutex);
        count = g_native_completion_count;
        for (std::size_t i = 0; i < count; ++i) {
            const auto index = (g_native_completion_head + i) % g_native_completions.size();
            completions[i] = std::move(g_native_completions[index]);
            g_native_completions[index] = NativeCompletion{};
        }
        g_native_completion_head = (g_native_completion_head + count) %
            g_native_completions.size();
        g_native_completion_count = 0;
    }

    for (std::size_t i = 0; i < count; ++i) {
        auto& completion = completions[i];
        g_outstanding_native_calls.fetch_sub(1, std::memory_order_acq_rel);
        const auto script_it = std::find_if(g_scripts.begin(), g_scripts.end(),
            [&](const auto& script) { return script->id == completion.script_id; });
        if (script_it == g_scripts.end()) continue;
        auto& script = **script_it;
        const auto request_it = script.native_requests.find(completion.request_id);
        if (request_it == script.native_requests.end()) continue;
        const int callback_ref = request_it->second.callback_ref;
        script.native_requests.erase(request_it);
        if (script.enabled && script.state) {
            lua_pushcfunction(script.state, deliver_native_completion);
            lua_pushlightuserdata(script.state, &completion);
            lua_pushinteger(script.state, callback_ref);
            run_protected(script, 2, 0);
        }
        if (script.state) luaL_unref(script.state, LUA_REGISTRYINDEX, callback_ref);
    }
}

int deliver_memory_completion(lua_State* state) {
    const auto& request = *static_cast<const MemoryRequest*>(lua_touserdata(state, 1));
    lua_rawgeti(state, LUA_REGISTRYINDEX, request.callback_ref);
    lua_pushboolean(state, request.error == nullptr);
    int argument_count = 2;
    if (request.error) {
        lua_pushstring(state, request.error);
    } else if (request.operation == MemoryOperation::Scan) {
        lua_pushinteger(state, static_cast<lua_Integer>(request.address));
    } else if (request.operation == MemoryOperation::Write) {
        argument_count = 1;
    } else if (request.type == NativeType::Void) {
        lua_pushlstring(state, request.bytes.data(), request.bytes.size());
    } else {
        push_typed_result(state, request.type, request.bytes.data());
    }
    lua_call(state, argument_count, 0);
    return 0;
}

void process_memory_completions() {
    std::list<MemoryRequest> completions;
    {
        std::lock_guard lock(g_memory_mutex);
        for (const auto& request : g_memory_completions) --memory_queue(request.operation).outstanding;
        completions.splice(completions.end(), g_memory_completions);
    }
    for (auto& request : completions) {
        const auto script_it = std::find_if(g_scripts.begin(), g_scripts.end(),
            [&](const auto& script) { return script->id == request.script_id; });
        if (script_it == g_scripts.end()) continue;
        auto& script = **script_it;
        if (script.enabled && script.state && script.error.empty()) {
            lua_pushcfunction(script.state, deliver_memory_completion);
            lua_pushlightuserdata(script.state, &request);
            run_protected(script, 1, 0);
        }
        if (script.state) luaL_unref(script.state, LUA_REGISTRYINDEX, request.callback_ref);
    }
}

void scheduler_loop() {
    std::unique_lock lock(g_scripts_mutex);
    while (!g_scheduler_stop.load(std::memory_order_acquire)) {
        process_native_completions();
        process_memory_completions();
        while (!g_pending_events.empty()) {
            auto event_name = std::move(g_pending_events.front());
            g_pending_events.pop_front();
            for (auto& script : g_scripts) {
                if (!script->enabled || !script->state) continue;
                for (const auto& event : script->events) {
                    if (event.name == event_name) invoke_event(*script, event);
                    if (!script->enabled) break;
                }
            }
        }

        const auto now = std::chrono::steady_clock::now();
        for (auto& script : g_scripts) {
            if (!script->enabled || !script->state) continue;
            for (auto& tick : script->ticks) {
                if (now >= tick.next_run) {
                    tick.next_run = now + tick.interval;
                    invoke_tick(*script, tick);
                    if (!script->enabled) break;
                }
            }
        }

        g_scheduler_wakeup.wait_for(lock, std::chrono::milliseconds(5), [] {
            if (g_scheduler_stop.load(std::memory_order_acquire) || !g_pending_events.empty()) return true;
            std::lock_guard memory_lock(g_memory_mutex);
            return !g_memory_completions.empty();
        });
    }
}

} // namespace

bool initialize() {
    if (g_initialized) return true;
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size || size > 32768) return false;
    std::wstring local(size, L'\0');
    size = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), size);
    if (!size) return false;
    local.resize(size);
    g_script_directory = std::filesystem::path(local) / L"gta6master" / L"scripts";
    std::error_code error;
    std::filesystem::create_directories(g_script_directory, error);
    if (error) {
        gta6master_log::write("Lua scripts directory could not be created.");
        return false;
    }
    start_memory_workers();
    load_all_scripts();
    g_initialized = true;
    g_scheduler_stop.store(false, std::memory_order_release);
    g_scheduler = std::thread(scheduler_loop);
    gta6master_log::write("Lua scripts directory: " + path_utf8(g_script_directory));
    return true;
}

void shutdown() {
    g_scheduler_stop.store(true, std::memory_order_release);
    g_scheduler_wakeup.notify_all();
    if (g_scheduler.joinable()) g_scheduler.join();
    stop_memory_workers();
    std::lock_guard lock(g_scripts_mutex);
    g_scripts.clear();
    g_pending_events.clear();
    g_initialized = false;
}

// Places the next item `unscaled` px below the one above, like Menu::gap.
static void gap(float unscaled) {
    const auto& style = ImGui::GetStyle();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - style.ItemSpacing.y + unscaled * style.FontScaleDpi);
}

// The manager page. The caller holds g_scripts_mutex.
static void draw_manager_locked() {
    using i18n::Text;
    const auto text = [](Text key) { return i18n::utf8(key); };
    if (!g_initialized) {
        ImGui::TextDisabled("%s", text(Text::LuaUnavailable));
        return;
    }
    const auto directory = path_utf8(g_script_directory);
    ImGui::TextWrapped(text(Text::ScriptsDirectory), directory.c_str());
    gap(ui_style::kSpaceM);
    if (ImGui::Button(text(Text::ReloadScripts))) load_all_scripts();
    gap(ui_style::kSpaceM);
    if (g_scripts.empty()) ImGui::TextDisabled("%s", text(Text::NoLuaFiles));
    for (auto& script : g_scripts) {
        ImGui::PushID(script->name.c_str());
        ui_style::checkbox(script->name.c_str(), &script->enabled);
        ImGui::SameLine();
        if (!script->error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.38f, 1.0f), "%s", script->error.c_str());
        else ImGui::TextDisabled("%s", text(script->enabled ? Text::Loaded : Text::ScriptDisabled));
        ImGui::PopID();
    }
}

// A script page scrolls on its own but sits in the tab's already bordered page, so it has no border
// or padding of its own. The caller always calls EndChild.
static bool begin_script_page() {
    gap(ui_style::kSpaceM); // Below the line of the tab bar.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool open = ImGui::BeginChild("ScriptPage", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
    ImGui::PopStyleVar();
    return open;
}

// The Scripts tab: the manager, plus a nested tab bar when scripts registered tabs. Each sub-tab
// scrolls in its own child, so the bar stays put. While indexing for search only the manager is
// drawn: script tab callbacks never run then.
void draw_scripts_page(bool indexing, bool select_manager, float tab_padding_x) {
    std::lock_guard lock(g_scripts_mutex);
    const bool has_tabs = std::any_of(g_scripts.begin(), g_scripts.end(), [](const auto& script) {
        return script->enabled && script->error.empty() && script->state && !script->tabs.empty();
    });
    if (indexing || !g_initialized || !has_tabs) {
        draw_manager_locked();
        return;
    }
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, tab_padding_x);
    const bool bar = ImGui::BeginTabBar("ScriptTabs", ImGuiTabBarFlags_FittingPolicyScroll);
    ImGui::PopStyleVar();
    if (!bar) return;
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, tab_padding_x);
    const bool manager_open = ImGui::BeginTabItem(i18n::utf8(i18n::Text::ScriptsTab), nullptr,
        select_manager ? ImGuiTabItemFlags_SetSelected : 0);
    ImGui::PopStyleVar();
    if (manager_open) {
        if (begin_script_page()) draw_manager_locked();
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    for (auto& script : g_scripts) {
        if (!script->enabled || !script->error.empty() || !script->state) continue;
        for (const auto& tab : script->tabs) {
            const std::string label = script->name + " / " + tab.title;
            ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, tab_padding_x);
            const bool open = ImGui::BeginTabItem(label.c_str());
            ImGui::PopStyleVar();
            if (open) {
                if (begin_script_page()) {
                    ImGui::PushID(script->name.c_str());
                    ImGui::PushID(tab.title.c_str());
                    invoke_tab(*script, tab);
                    ImGui::PopID();
                    ImGui::PopID();
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (!script->enabled) break;
        }
    }
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, tab_padding_x);
    ImGui::EndTabBar();
    ImGui::PopStyleVar();
}

void emit_event(std::string_view name) {
    if (name != "menu.open" && name != "menu.close") return;
    {
        std::lock_guard lock(g_scripts_mutex);
        if (!g_initialized || g_pending_events.size() >= kMaximumPendingEvents) return;
        g_pending_events.emplace_back(name);
    }
    g_scheduler_wakeup.notify_one();
}

} // namespace lua_scripts
