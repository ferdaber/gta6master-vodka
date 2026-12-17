#include "native_invoker.hpp"
#include "logger.hpp"
#include "process_memory.hpp"
#include "game_features.hpp"
#include "script_call.hpp"
#include "game_speed_hook.hpp"
#include "fitness_features.hpp"
#include "cheat_features.hpp"
#include "fault_guard.hpp"
#include "script_context.hpp"
#include "script_tls.hpp"

#include <Windows.h>
#include <TlHelp32.h>
#include <MinHook.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace native_invoker {
namespace {

constexpr DWORD kGameTimestamp = 0x6AF783D4;
constexpr DWORD kGameImageSize = 0x0B06D000;
constexpr std::size_t kMaxQueuedActions = 256;
constexpr std::size_t kActionsPerScriptTick = 64;

struct NativeHandlerEntry {
    DWORD thread_id;
    DWORD padding;
    void* thread;
};
static_assert(sizeof(NativeHandlerEntry) == 16);

struct ScriptThreadHolder {
    void* reserved;
    void* active_thread;
};

using UpdateAllFunction = void(*)(void*);

struct RuntimeState {
    std::uintptr_t update_all{};
    std::uint32_t tls_holder_offset{};
    script_tls::Site tls_site{};
    std::uint32_t* thread_hash_count{};
    void** thread_hash_table{};
    std::uintptr_t image_base{};
    std::uintptr_t text_start{};
    std::uintptr_t text_end{};
    UpdateAllFunction original_update_all{};
    bool hook_installed{};
};

RuntimeState g_runtime;
std::unordered_map<std::uint64_t, Handler> g_handlers;
std::shared_mutex g_handlers_mutex;
std::mutex g_queue_mutex;
std::mutex g_execution_mutex;
std::deque<std::function<void()>> g_queue;
std::array<std::function<void()>, kActionsPerScriptTick> g_drain_batch;
std::mutex g_status_mutex;
std::wstring g_status = L"Native runtime is not initialized.";
std::atomic<bool> g_ready{};
std::mutex g_game_image_mutex;
std::uintptr_t g_game_image_base{};
std::atomic<bool> g_hook_active{};
std::atomic<std::size_t> g_handler_count{};
std::atomic<std::uint32_t> g_active_hook_calls{};
std::mutex g_initialize_mutex;

void hooked_update_all(void* thread_collection);

void set_status(std::wstring status) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, status.c_str(), -1,
        nullptr, 0, nullptr, nullptr);
    if (size > 1) {
        std::string text(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, status.c_str(), -1,
            text.data(), size, nullptr, nullptr);
        text.resize(static_cast<std::size_t>(size - 1));
        gta6master_log::write(text);
    }
    std::lock_guard lock(g_status_mutex);
    g_status = std::move(status);
}

void clear_handlers() {
    std::unique_lock lock(g_handlers_mutex);
    g_handlers.clear();
}

bool read_pointer(std::uintptr_t address, void** value) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
        region.State != MEM_COMMIT) return false;
    *value = *reinterpret_cast<void* const*>(address);
    return true;
}

bool read_integer(std::uintptr_t address, std::uint32_t* value) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
        region.State != MEM_COMMIT) return false;
    *value = *reinterpret_cast<const std::uint32_t*>(address);
    return true;
}

bool matches_game_image(std::uintptr_t base) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(base), &region, sizeof(region)) ||
        region.State != MEM_COMMIT || region.AllocationBase != reinterpret_cast<void*>(base)) return false;
    // PAGE_NOACCESS and PAGE_GUARD would fault on the header read below.
    if ((region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0xF00) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE &&
        nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt->FileHeader.TimeDateStamp == kGameTimestamp &&
        nt->OptionalHeader.SizeOfImage == kGameImageSize;
}

// Runners that map the Xbox image into their own process instead of loading it
// through the Windows loader do not always expose it in the module snapshot.
// Walk the address space and accept a single memory region whose header matches
// the supported build, so the DLL can still start under those runners.
std::uintptr_t scan_game_image() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    auto address = reinterpret_cast<std::uintptr_t>(info.lpMinimumApplicationAddress);
    const auto maximum = reinterpret_cast<std::uintptr_t>(info.lpMaximumApplicationAddress);
    std::uintptr_t found{};
    MEMORY_BASIC_INFORMATION region{};
    while (address < maximum) {
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region))) break;
        const auto base = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        const auto next = base + region.RegionSize;
        if (region.State == MEM_COMMIT &&
            base == reinterpret_cast<std::uintptr_t>(region.AllocationBase) &&
            matches_game_image(base)) {
            if (found) {
                gta6master_log::write("Two mapped game images were found; none is used.");
                return 0;
            }
            found = base;
        }
        if (next <= address) break;
        address = next;
    }
    if (found) {
        gta6master_log::write("Game image found at 0x" + std::to_string(found) +
            " by scanning the address space.");
    }
    return found;
}

std::uintptr_t find_game_image() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return scan_game_image();

    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    std::uintptr_t found{};
    for (BOOL more = Module32FirstW(snapshot, &module); more; more = Module32NextW(snapshot, &module)) {
        const auto base = reinterpret_cast<std::uintptr_t>(module.modBaseAddr);
        if (!matches_game_image(base)) continue;
        if (found) {
            found = 0;
            break;
        }
        found = base;
    }
    CloseHandle(snapshot);
    if (found) return found;
    return scan_game_image();
}

std::uintptr_t unique_match(std::uintptr_t start, std::size_t size, std::string_view text,
                            const wchar_t* description) {
    const auto pattern = process_memory::parse_pattern(text);
    if (!pattern) {
        set_status(std::wstring(L"Invalid ") + description + L" signature.");
        return 0;
    }
    const auto matches = process_memory::find_matches(
        {reinterpret_cast<const std::uint8_t*>(start), size}, *pattern);
    if (matches.count != 1) {
        set_status(std::wstring(L"Expected one ") + description +
            L" signature, found " + std::to_wstring(matches.count) + L'.');
        return 0;
    }
    return start + matches.first;
}

bool resolve_rip_target(std::uintptr_t instruction, std::size_t displacement_offset,
                        std::size_t instruction_size, std::uintptr_t& target) {
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(instruction + displacement_offset),
        sizeof(displacement));
    const auto next = instruction + instruction_size;
    target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(next) + displacement);
    return true;
}

bool extract_stub_hash(const std::uint8_t* function, std::uint32_t function_size,
                       const std::uint8_t* text_start, const std::uint8_t* text_end,
                       std::uint64_t& hash) {
    const std::uint32_t scan_size = (std::min)(function_size, 64u);
    for (std::uint32_t i = 0; i + 10 < scan_size; ++i) {
        if (function[i] != 0x83 || function[i + 1] != 0x79 ||
            function[i + 2] != 0x10 || function[i + 3] != 0x00) continue;

        const std::uint32_t branch_end = (std::min)(scan_size, i + 16);
        const std::uint8_t* branch_target{};
        for (std::uint32_t j = i + 4; j + 2 <= branch_end; ++j) {
            if (function[j] == 0x78) {
                branch_target = function + j + 2 + static_cast<std::int8_t>(function[j + 1]);
                break;
            }
            if (j + 6 <= scan_size && function[j] == 0x0F && function[j + 1] == 0x88) {
                std::int32_t relative{};
                std::memcpy(&relative, function + j + 2, sizeof(relative));
                branch_target = function + j + 6 + relative;
                break;
            }
        }
        if (!branch_target || branch_target < text_start ||
            branch_target + 16 > text_end) return false;

        for (std::uint32_t j = 0; j < 16 && branch_target + j + 10 <= text_end; ++j) {
            if (branch_target[j] == 0x48 &&
                branch_target[j + 1] >= 0xB8 && branch_target[j + 1] <= 0xBF) {
                std::memcpy(&hash, branch_target + j + 2, sizeof(hash));
                return hash != 0;
            }
        }
        return false;
    }
    return false;
}

std::size_t resolve_handlers(std::uintptr_t image_base, std::uintptr_t text_start,
                             std::uintptr_t text_end) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image_base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image_base + dos->e_lfanew);
    const auto& exception_table =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!exception_table.VirtualAddress || exception_table.Size < sizeof(RUNTIME_FUNCTION)) return 0;

    const auto* functions =
        reinterpret_cast<const RUNTIME_FUNCTION*>(image_base + exception_table.VirtualAddress);
    const auto count = exception_table.Size / sizeof(RUNTIME_FUNCTION);
    std::unordered_map<std::uint64_t, Handler> resolved_handlers;
    resolved_handlers.reserve(6818);

    for (std::size_t i = 0; i < count; ++i) {
        const auto& function = functions[i];
        if (function.EndAddress <= function.BeginAddress) continue;
        const auto address = image_base + function.BeginAddress;
        const auto length = function.EndAddress - function.BeginAddress;
        if (address < text_start || address + length > text_end) continue;

        std::uint64_t hash{};
        if (extract_stub_hash(reinterpret_cast<const std::uint8_t*>(address), length,
                              reinterpret_cast<const std::uint8_t*>(text_start),
                              reinterpret_cast<const std::uint8_t*>(text_end), hash)) {
            resolved_handlers.emplace(hash, reinterpret_cast<Handler>(address));
        }
    }
    const auto resolved_count = resolved_handlers.size();
    {
        std::unique_lock lock(g_handlers_mutex);
        g_handlers.swap(resolved_handlers);
    }
    return resolved_count;
}

// The 9 bytes before the TLS-holder signature are the load of the game's TLS array into rax:
// `mov rax, gs:[0x58]`, or the runner's `call stub` + nop in its place (see script_tls.hpp).
void resolve_tls_site(std::uintptr_t image_base, std::uintptr_t holder) {
    std::uint8_t bytes[script_tls::kSiteBytes]{};
    const auto site = holder - script_tls::kSiteBytes;
    if (!fault_guard::guarded([&] { std::memcpy(bytes, reinterpret_cast<const void*>(site), sizeof(bytes)); })) {
        gta6master_log::write("Script TLS access: the load before the TLS holder could not be read.");
        g_runtime.tls_site = {};
        return;
    }
    g_runtime.tls_site = script_tls::classify(bytes, site);
    char hex[3 * script_tls::kSiteBytes + 1]{};
    for (std::size_t i = 0; i < sizeof(bytes); ++i) std::snprintf(hex + i * 3, 4, "%02X ", bytes[i]);
    char line[384];
    switch (g_runtime.tls_site.form) {
    case script_tls::Form::Direct:
        std::snprintf(line, sizeof(line), "Script TLS access: the game's own `mov rax, gs:[0x58]` at RVA 0x%llX (unpatched); "
                      "the game's TLS block is read through slot 0.", static_cast<unsigned long long>(site - image_base));
        break;
    case script_tls::Form::Stub: {
        const auto stub = g_runtime.tls_site.stub;
        std::uint8_t code[17]{};
        const bool read = fault_guard::guarded([&] { std::memcpy(code, reinterpret_cast<const void*>(stub), sizeof(code)); });
        char stub_hex[3 * sizeof(code) + 1]{};
        if (read) for (std::size_t i = 0; i < sizeof(code); ++i) std::snprintf(stub_hex + i * 3, 4, "%02X ", code[i]);
        const bool below = stub < image_base;
        std::snprintf(line, sizeof(line),
            "Script TLS access: the runner rewrote the load at RVA 0x%llX into a call to a stub at image base %s 0x%llX "
            "(0x%llX); stub bytes: %s", static_cast<unsigned long long>(site - image_base), below ? "-" : "+",
            static_cast<unsigned long long>(below ? image_base - stub : stub - image_base),
            static_cast<unsigned long long>(stub), read ? stub_hex : "unreadable");
        break;
    }
    default:
        std::snprintf(line, sizeof(line), "Script TLS access: unknown load form before the TLS holder at RVA 0x%llX: %s"
                      "(script_call is unavailable).", static_cast<unsigned long long>(site - image_base), hex);
        break;
    }
    gta6master_log::write(line);
}

bool find_runtime_signatures(std::uintptr_t image_base) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image_base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image_base + dos->e_lfanew);
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    std::uintptr_t text_start{};
    std::size_t text_size{};

    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sections[i].Name, ".text", 5) == 0) {
            text_start = image_base + sections[i].VirtualAddress;
            text_size = sections[i].Misc.VirtualSize
                ? sections[i].Misc.VirtualSize : sections[i].SizeOfRawData;
            break;
        }
    }
    if (!text_start || !text_size) {
        set_status(L"The game image has no executable .text section.");
        return false;
    }
    g_runtime.text_start = text_start;
    g_runtime.text_end = text_start + text_size;

    // VIctory and vodka (larp) patch the first nine TLS-signature bytes while mapping this
    // build. The remaining instruction sequence still carries the same offset.
    const auto tls = unique_match(text_start, text_size,
        "48 8B 00 48 8B 90 ?? ?? ?? ?? 31 C0 48 85 D2 75 03 89 01 C3",
        L"TLS holder");
    const auto count = unique_match(text_start, text_size,
        "44 8B 05 ?? ?? ?? ?? 45 85 C0 0F 84 ?? ?? ?? ?? 89 F0 41 FF C8 C1 E8 10 31 F0 69 C0 6B CA EB 85",
        L"thread hash count");
    const auto update = unique_match(text_start, text_size,
        "41 57 41 56 56 57 55 53 48 83 EC 28 48 8D B1 10 07 00 00",
        L"script update");
    if (!tls || !count || !update) return false;
    gta6master_log::write("Native runtime signatures matched uniquely.");

    std::memcpy(&g_runtime.tls_holder_offset, reinterpret_cast<const void*>(tls + 6),
        sizeof(g_runtime.tls_holder_offset));
    resolve_tls_site(image_base, tls);
    std::uintptr_t count_target{};
    resolve_rip_target(count, 3, 7, count_target);
    g_runtime.thread_hash_count = reinterpret_cast<std::uint32_t*>(count_target);

    const auto ptr = unique_match(count, 0x80,
        "48 8B 15 ?? ?? ?? ?? 44 21 C0 49 89 C1 49 C1 E1 04",
        L"thread hash table pointer");
    if (!ptr) return false;
    std::uintptr_t table_target{};
    resolve_rip_target(ptr, 3, 7, table_target);
    g_runtime.thread_hash_table = reinterpret_cast<void**>(table_target);
    g_runtime.update_all = update;

    std::uint32_t thread_count{};
    void* thread_table{};
    if (g_runtime.tls_holder_offset != 0x1478 ||
        !read_integer(count_target, &thread_count) ||
        !read_pointer(table_target, &thread_table) ||
        thread_count > 4096 || (thread_count != 0 && !thread_table)) {
        set_status(L"The game thread context did not pass validation.");
        return false;
    }
    gta6master_log::write("Script thread state validated. Registered thread count: " +
        std::to_string(thread_count) + ".");
    return true;
}

bool initialize_hook() {
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        set_status(L"MinHook could not initialize.");
        return false;
    }

    void* original{};
    const auto create = MH_CreateHook(reinterpret_cast<void*>(g_runtime.update_all),
        reinterpret_cast<void*>(&hooked_update_all), &original);
    if (create != MH_OK) {
        set_status(L"The game script-update hook could not be created.");
        MH_Uninitialize();
        return false;
    }
    g_runtime.original_update_all = reinterpret_cast<UpdateAllFunction>(original);
    const auto enabled = MH_EnableHook(reinterpret_cast<void*>(g_runtime.update_all));
    if (enabled != MH_OK) {
        set_status(L"The game script-update hook could not be enabled.");
        MH_RemoveHook(reinterpret_cast<void*>(g_runtime.update_all));
        MH_Uninitialize();
        g_runtime.original_update_all = nullptr;
        return false;
    }
    g_runtime.hook_installed = true;
    g_hook_active.store(true, std::memory_order_release);
    gta6master_log::write("Script UpdateAll hook installed.");
    return true;
}

void drain_queue() noexcept {
    std::size_t batch_size = 0;
    {
        std::lock_guard lock(g_queue_mutex);
        while (batch_size < g_drain_batch.size() && !g_queue.empty()) {
            g_drain_batch[batch_size++] = std::move(g_queue.front());
            g_queue.pop_front();
        }
    }
    for (std::size_t i = 0; i < batch_size; ++i) {
        try {
            g_drain_batch[i]();
        } catch (...) {
            set_status(L"A queued game action failed.");
        }
        g_drain_batch[i] = {};
    }
}

void hooked_update_all(void* thread_collection) {
    g_active_hook_calls.fetch_add(1, std::memory_order_acq_rel);
    if (g_runtime.original_update_all) g_runtime.original_update_all(thread_collection);
    if (g_ready.load(std::memory_order_acquire)) {
        std::lock_guard lock(g_execution_mutex);
        drain_queue();
        game_features::tick();
    }
    g_active_hook_calls.fetch_sub(1, std::memory_order_acq_rel);
}

} // namespace

bool initialize() {
    std::lock_guard lock(g_initialize_mutex);
    if (g_ready.load(std::memory_order_acquire)) return true;

    set_status(L"Searching the mapped GTA VI image.");
    const auto image_base = game_image_base();
    if (!image_base) {
        set_status(L"The supported Scarlett 1.0.2.1 image was not found.");
        return false;
    }
    gta6master_log::write("Supported GTA VI image located at base 0x" +
        std::to_string(image_base) + ".");
    if (!find_runtime_signatures(image_base)) return false;

    set_status(L"Resolving Native handlers from the PE exception directory.");
    const auto handlers = resolve_handlers(image_base, g_runtime.text_start, g_runtime.text_end);
    g_handler_count.store(handlers, std::memory_order_release);
    gta6master_log::write("Resolved " + std::to_string(handlers) + " Native handlers.");
    if (handlers < 1000) {
        set_status(L"Native handler resolution did not return enough handlers.");
        clear_handlers();
        return false;
    }

    if (fault_guard::register_unwind_data(image_base))
        gta6master_log::write("Registered the game image's unwind data (the runner had not).");
    if (!initialize_hook()) {
        clear_handlers();
        g_handler_count.store(0, std::memory_order_release);
        return false;
    }
    game_speed_hook::prepare(image_base, g_runtime.text_start, g_runtime.text_end);
    script_call::prepare(g_runtime.text_start, g_runtime.text_end);
    fitness_features::prepare(image_base, g_runtime.text_start, g_runtime.text_end);
    cheat_features::prepare(image_base, g_runtime.text_start, g_runtime.text_end);
    gta6master_log::write(game_speed_hook::available() ? "Frame timer code verified; game speeds above 1x are available." :
        "Frame timer code did not match; game speeds above 1x are unavailable.");
    g_runtime.image_base = image_base;
    gta6master_log::set_game_image(image_base, kGameImageSize);
    g_ready.store(true, std::memory_order_release);
    set_status(L"Native runtime ready. " + std::to_wstring(handlers) + L" handlers.");
    return true;
}

bool shutdown() {
    std::lock_guard lock(g_initialize_mutex);
    {
        std::lock_guard image_lock(g_game_image_mutex);
        g_game_image_base = 0;
    }
    g_ready.store(false, std::memory_order_release);
    {
        std::lock_guard queue_lock(g_queue_mutex);
        g_queue.clear();
    }
    if (!game_speed_hook::disable_hook()) {
        set_status(L"The game speed hook could not be disabled. The DLL must remain loaded.");
        return false;
    }
    if (!fitness_features::disable_hook()) {
        set_status(L"The Fitness hook could not be disabled. The DLL must remain loaded.");
        return false;
    }
    if (!cheat_features::disable_hook()) {
        set_status(L"The Cheats hook could not be disabled. The DLL must remain loaded.");
        return false;
    }
    if (g_runtime.hook_installed) {
        const auto disabled = MH_DisableHook(reinterpret_cast<void*>(g_runtime.update_all));
        if (disabled != MH_OK) {
            set_status(L"The script-update hook could not be disabled. The DLL must remain loaded.");
            return false;
        }
        g_hook_active.store(false, std::memory_order_release);
        unsigned idle_samples = 0;
        while (idle_samples < 10) {
            if (g_active_hook_calls.load(std::memory_order_acquire) == 0 &&
                game_speed_hook::idle() && fitness_features::idle() && cheat_features::idle()) {
                ++idle_samples;
            } else {
                idle_samples = 0;
            }
            Sleep(10);
        }
        for (auto& callback : g_drain_batch) callback = {};
        const auto removed = MH_RemoveHook(reinterpret_cast<void*>(g_runtime.update_all));
        if (removed != MH_OK) {
            set_status(L"The script-update hook could not be removed. The DLL must remain loaded.");
            return false;
        }
        if (!game_speed_hook::remove_hook()) {
            set_status(L"The game speed hook could not be removed. The DLL must remain loaded.");
            return false;
        }
        if (!fitness_features::remove_hook()) {
            set_status(L"The Fitness hook could not be removed. The DLL must remain loaded.");
            return false;
        }
        if (!cheat_features::remove_hook()) {
            set_status(L"The Cheats hook could not be removed. The DLL must remain loaded.");
            return false;
        }
        g_runtime.hook_installed = false;
        MH_Uninitialize();
        gta6master_log::write("Script UpdateAll hook removed.");
    }
    fault_guard::unregister_unwind_data();
    g_runtime = {};
    clear_handlers();
    g_handler_count.store(0, std::memory_order_release);
    set_status(L"Native runtime stopped.");
    return true;
}

bool ready() noexcept {
    return g_ready.load(std::memory_order_acquire);
}

std::uintptr_t game_image_base() {
    std::lock_guard lock(g_game_image_mutex);
    if (!g_game_image_base) g_game_image_base = find_game_image();
    return g_game_image_base;
}

std::size_t handler_count() noexcept {
    return g_handler_count.load(std::memory_order_acquire);
}

std::wstring status() {
    std::lock_guard lock(g_status_mutex);
    return g_status;
}

bool queue(std::function<void()> callback) {
    if (!callback || !g_ready.load(std::memory_order_acquire) ||
        !g_hook_active.load(std::memory_order_acquire)) return false;
    bool full = false;
    {
        std::lock_guard lock(g_queue_mutex);
        // Shutdown can begin between the optimistic checks above and acquiring
        // the queue lock. Recheck here so an action cannot be appended after
        // shutdown has already drained the queue.
        if (!g_ready.load(std::memory_order_acquire) ||
            !g_hook_active.load(std::memory_order_acquire)) return false;
        full = g_queue.size() >= kMaxQueuedActions;
        if (!full) g_queue.push_back(std::move(callback));
    }
    if (full) set_status(L"The game action queue is full. Try again in a moment.");
    return !full;
}

Handler find_handler(std::uint64_t hash) noexcept {
    std::shared_lock lock(g_handlers_mutex);
    const auto found = g_handlers.find(hash);
    return found == g_handlers.end() ? nullptr : found->second;
}

namespace {
void log_native_fault(std::uint64_t hash, std::uint32_t code) {
    char text[96];
    std::snprintf(text, sizeof(text), "Native 0x%016llX faulted (0x%08lX); call skipped.",
        static_cast<unsigned long long>(hash), static_cast<unsigned long>(code));
    gta6master_log::write(text);
}
} // namespace

namespace {
thread_local std::uint32_t t_last_call_fault{};
} // namespace

bool call_guarded(Handler handler, CallContext* context, std::uint64_t hash) noexcept {
    struct Call { Handler handler; CallContext* context; } call{handler, context};
    std::uint32_t code{};
    t_last_call_fault = 0;
    if (fault_guard::run([](void* p) { auto* c = static_cast<Call*>(p); c->handler(c->context); },
            &call, &code)) return true;
    t_last_call_fault = code ? code : 0xFFFFFFFFu;
    log_native_fault(hash, code);
    return false;
}

std::uint32_t last_call_fault() noexcept { return t_last_call_fault; }

namespace {
// NOTE: this block was written assuming the thread table's pointers are script THREADS. They are
// script CONTEXTS (see script_context.hpp): ctx+0x348 is the id and ctx+0x344 the status, and a
// story context owns no thread (the engine borrows one per call, see script_call.hpp). Only the
// ctx+0x348 id check below is valid for a context; the vtable+0x20 "handler getter" call and the
// +0x10 state byte read are of a thread layout and do not apply, so every table entry is rejected
// here ("read 0x388" faults in the log). ScriptThreadScope (CREATE_PED) therefore finds nothing
// until it is changed to select a context with script_context::select_context and to borrow a
// thread with the engine's enter/exit pair like script_call does.
// Thread layout, as seen from the active slot ([TLS block][0] + 0x1478): +0x00 vtable, whose
// +0x20 entry returns the thread's script program (CREATE_PED calls it at RVA 0x4BEC3C2),
// +0x10 state byte (2 once the thread is killed, RVA 0x3DE20BB), +0x11 nesting count.
constexpr std::size_t kThreadVtableHandlerGetter = 0x20;
constexpr std::size_t kThreadContextIdOffset = 0x348;
constexpr std::size_t kThreadStateOffset = 0x10;
constexpr std::uint8_t kThreadStateKilled = 2;

bool in_image(std::uintptr_t address, std::size_t size = 1) noexcept {
    const auto base = g_runtime.image_base;
    return base && address >= base && address - base + size <= kGameImageSize;
}

// Checks a thread-table entry with guarded reads. Calls the handler getter the same way
// CREATE_PED does, so a thread without a script handler is rejected here instead of there.
bool valid_script_thread(std::uintptr_t thread, std::uint32_t id, std::string& reason) noexcept {
    struct Check {
        std::uintptr_t thread; std::uint32_t id; std::uint32_t context_id{};
        std::uintptr_t vtable{}, getter{}, context{}, handler{}; std::uint8_t state{};
    } c{thread, id};
    const bool read = fault_guard::guarded([&c] {
        c.vtable = *reinterpret_cast<const std::uintptr_t*>(c.thread);
        c.context = *reinterpret_cast<const std::uintptr_t*>(c.thread + 8);
        c.state = *reinterpret_cast<const std::uint8_t*>(c.thread + kThreadStateOffset);
        if (!in_image(c.vtable, kThreadVtableHandlerGetter + 8) || !c.context) return;
        c.getter = *reinterpret_cast<const std::uintptr_t*>(c.vtable + kThreadVtableHandlerGetter);
        c.context_id = *reinterpret_cast<const std::uint32_t*>(c.context + kThreadContextIdOffset);
    });
    char text[160];
    if (!read) { reason = "unreadable"; return false; }
    if (!in_image(c.vtable)) { reason = "vtable outside the game image"; return false; }
    if (c.getter < g_runtime.text_start || c.getter >= g_runtime.text_end) {
        reason = "handler getter outside game code"; return false;
    }
    if (c.context_id != c.id) {
        std::snprintf(text, sizeof(text), "context id %u does not match", c.context_id);
        reason = text; return false;
    }
    if (c.state == kThreadStateKilled) { reason = "killed"; return false; }
    if (!fault_guard::guarded([&c] {
            c.handler = reinterpret_cast<std::uintptr_t(*)(std::uintptr_t)>(c.getter)(c.thread);
        })) { reason = "handler getter faulted"; return false; }
    if (!c.handler) { reason = "no script handler"; return false; }
    return true;
}

} // namespace

std::uintptr_t script_tls_block() noexcept {
    // The same access as the game's own code (RVA 0x4F61F00): the load before `mov rax,[rax]`,
    // whatever form the runner left it in. Slot 0 is only the game's block when the game is the
    // main executable.
    return script_tls::block(g_runtime.tls_site, [] { return static_cast<std::uintptr_t>(__readgsqword(0x58)); });
}

bool script_tls_known() noexcept { return g_runtime.tls_site.form != script_tls::Form::Unknown; }

std::uintptr_t* active_script_slot() noexcept {
    const auto block = script_tls_block();
    return block ? reinterpret_cast<std::uintptr_t*>(block + g_runtime.tls_holder_offset) : nullptr;
}

namespace {
// The scope searches a table of script CONTEXTS for a "thread". It can never find one, and now that
// active_script_slot() is the game's real slot (not a slot of some other block) a wrong match would
// write a context into the game's active-thread slot. It is therefore off until it is reworked
// (select a context, then domain + lock + enter/exit like script_call).
constexpr bool kScriptThreadScopeEnabled = false;
std::atomic<bool> g_scope_off_logged{};
}  // namespace

ScriptThreadScope::ScriptThreadScope() noexcept {
    if (!kScriptThreadScopeEnabled) {
        if (!g_scope_off_logged.exchange(true))
            gta6master_log::write("Script thread scope: switched off. The script table holds contexts, not threads, "
                                  "so no thread can be selected; the active slot is left alone.");
        return;
    }
    if (!g_ready.load(std::memory_order_acquire) || !g_runtime.thread_hash_count ||
        !g_runtime.thread_hash_table) return;
    auto* slot = active_script_slot();
    if (!slot) {
        gta6master_log::write("Script thread scope: the game TLS block is not available on this thread.");
        return;
    }
    std::uint32_t capacity{};
    void* table{};
    if (!read_integer(reinterpret_cast<std::uintptr_t>(g_runtime.thread_hash_count), &capacity) ||
        !read_pointer(reinterpret_cast<std::uintptr_t>(g_runtime.thread_hash_table), &table) ||
        !capacity || capacity > 4096 || !table) {
        gta6master_log::write("Script thread scope: the script thread table is empty or unreadable.");
        return;
    }
    // Prefer the lowest thread id: the earliest script started, which lives the longest.
    std::uintptr_t chosen{};
    std::uint32_t chosen_id{};
    std::string rejected;
    for (std::uint32_t i = 0; i < capacity; ++i) {
        NativeHandlerEntry entry{};
        if (!fault_guard::guarded([&] {
                entry = static_cast<const NativeHandlerEntry*>(table)[i];
            })) break;
        if (!entry.thread_id || !entry.thread || (chosen && entry.thread_id >= chosen_id)) continue;
        std::string reason;
        if (valid_script_thread(reinterpret_cast<std::uintptr_t>(entry.thread), entry.thread_id, reason)) {
            chosen = reinterpret_cast<std::uintptr_t>(entry.thread);
            chosen_id = entry.thread_id;
        } else if (rejected.size() < 400) {
            rejected += " " + std::to_string(entry.thread_id) + ":" + reason + ";";
        }
    }
    if (!chosen) {
        gta6master_log::write("Script thread scope: no registered script thread passed validation." +
            (rejected.empty() ? std::string(" The table has no entries.") : " Rejected:" + rejected));
        return;
    }
    std::uintptr_t previous{};
    if (!fault_guard::guarded([&] { previous = *slot; *slot = chosen; })) {
        gta6master_log::write("Script thread scope: the active script slot could not be written.");
        return;
    }
    slot_ = slot;
    previous_ = previous;
    thread_id_ = chosen_id;
}

ScriptThreadScope::~ScriptThreadScope() {
    if (!slot_) return;
    auto* slot = slot_;
    const auto previous = previous_;
    fault_guard::guarded([slot, previous] { *slot = previous; });
}

namespace {
// Guarded reads of game memory for script_context::select_context.
class GuardedReader final : public script_context::MemoryReader {
public:
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        return fault_guard::guarded([&] { std::memcpy(out, reinterpret_cast<const void*>(address), size); });
    }
};
} // namespace

script_context::Selection find_script_context_for_programs(const std::uint32_t* hashes, std::size_t count) noexcept {
    script_context::Selection none;
    if (!g_ready.load(std::memory_order_acquire) || !g_runtime.thread_hash_count ||
        !g_runtime.thread_hash_table) return none;
    std::uint32_t capacity{};
    void* table{};
    if (!read_integer(reinterpret_cast<std::uintptr_t>(g_runtime.thread_hash_count), &capacity) ||
        !read_pointer(reinterpret_cast<std::uintptr_t>(g_runtime.thread_hash_table), &table) ||
        !capacity || capacity > script_context::kMaxTableEntries || !table) {
        gta6master_log::write("Script context search: the script table is empty or unreadable.");
        return none;
    }
    script_context::Stats stats;
    const auto chosen = script_context::select_context(GuardedReader{}, reinterpret_cast<std::uintptr_t>(table),
        capacity, {g_runtime.image_base, kGameImageSize}, hashes, count, stats);
    if (!chosen.context) {
        char line[256];
        script_context::format_failure(stats, hashes, count, line, sizeof(line));
        gta6master_log::write(line);
    }
    return chosen;
}

} // namespace native_invoker
