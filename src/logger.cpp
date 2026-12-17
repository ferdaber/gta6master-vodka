#include "logger.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

namespace gta6master_log {
namespace {

constexpr std::size_t kMaximumPendingLines = 4096;
constexpr std::size_t kMaximumVisibleLines = 240;

std::mutex g_mutex;
std::condition_variable g_has_pending;
std::deque<std::string> g_pending;
std::deque<std::string> g_history;
std::wstring g_path;
// Never destroyed: the process can exit while the writer runs (a mod in a runner without a window),
// and destroying a running std::thread terminates the process with a crash code.
std::thread& g_writer = *new std::thread;
bool g_stopping{};
bool g_initialized{};

void write_file() {
    HANDLE file = CreateFileW(g_path.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    for (;;) {
        std::string line;
        {
            std::unique_lock lock(g_mutex);
            g_has_pending.wait(lock, [] { return g_stopping || !g_pending.empty(); });
            if (g_pending.empty() && g_stopping) break;
            line = std::move(g_pending.front());
            g_pending.pop_front();
        }
        DWORD written{};
        WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        FlushFileBuffers(file);
    }
    CloseHandle(file);
}

std::string timestamp() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    char value[40]{};
    sprintf_s(value, "[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
        time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    return value;
}

// Exception reporter state. The handler runs on whatever thread faulted, possibly with the
// heap or the logger mutex held, so it formats into a stack buffer and writes with its own
// file handle: no allocation and no locks.
// One line per faulting instruction address, so a fault the runner raises and handles on
// every frame cannot flood the log or use up the reports before a real crash.
constexpr std::size_t kMaximumExceptionReports = 48;
std::atomic<std::uintptr_t> g_game_base{};
std::atomic<std::size_t> g_game_size{};
std::atomic<HANDLE> g_exception_file{INVALID_HANDLE_VALUE};
std::atomic<std::uintptr_t> g_reported_addresses[kMaximumExceptionReports]{};
std::atomic<long> g_handlers_running{};
void* g_exception_handler{};

// Claims the address's report slot. False when it was already reported or the table is full.
bool first_report(std::uintptr_t address) noexcept {
    if (!address) address = 1;
    for (auto& slot : g_reported_addresses) {
        auto current = slot.load(std::memory_order_acquire);
        while (!current) {
            if (slot.compare_exchange_weak(current, address, std::memory_order_acq_rel)) return true;
        }
        if (current == address) return false;
    }
    return false;
}

bool reportable(DWORD code) noexcept {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: case 0xC0000374: // heap corruption
        return true;
    default:
        return false;
    }
}

void describe_address(std::uintptr_t address, char* out, std::size_t size) noexcept {
    const auto base = g_game_base.load(std::memory_order_acquire);
    const auto image = g_game_size.load(std::memory_order_acquire);
    if (base && address >= base && address - base < image) {
        sprintf_s(out, size, "game+0x%llX", static_cast<unsigned long long>(address - base));
        return;
    }
    HMODULE module{};
    wchar_t path[MAX_PATH]{};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address), &module) && module &&
        GetModuleFileNameW(module, path, MAX_PATH)) {
        const wchar_t* name = path;
        for (const wchar_t* c = path; *c; ++c) if (*c == L'\\' || *c == L'/') name = c + 1;
        sprintf_s(out, size, "%ls+0x%llX", name, static_cast<unsigned long long>(
            address - reinterpret_cast<std::uintptr_t>(module)));
        return;
    }
    sprintf_s(out, size, "0x%llX", static_cast<unsigned long long>(address));
}

LONG CALLBACK report_exception(EXCEPTION_POINTERS* pointers) {
    g_handlers_running.fetch_add(1, std::memory_order_acq_rel);
    const auto* record = pointers ? pointers->ExceptionRecord : nullptr;
    const HANDLE file = g_exception_file.load(std::memory_order_acquire);
    if (record && file != INVALID_HANDLE_VALUE && reportable(record->ExceptionCode) &&
        first_report(reinterpret_cast<std::uintptr_t>(record->ExceptionAddress))) {
        SYSTEMTIME time{};
        GetLocalTime(&time);
        char where[160]{}, target[64]{};
        describe_address(reinterpret_cast<std::uintptr_t>(record->ExceptionAddress), where, sizeof(where));
        if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
            const auto kind = record->ExceptionInformation[0];
            sprintf_s(target, "; %s 0x%llX", kind == 0 ? "read" : kind == 1 ? "write" : "execute",
                static_cast<unsigned long long>(record->ExceptionInformation[1]));
        }
        char line[512]{};
        const int length = sprintf_s(line,
            "[%04u-%02u-%02u %02u:%02u:%02u.%03u] Exception 0x%08lX at %s (thread %lu%s). "
            "Logged once per address; a guarded Native call or the game may still recover.\n",
            time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond,
            time.wMilliseconds, static_cast<unsigned long>(record->ExceptionCode), where,
            GetCurrentThreadId(), target);
        if (length > 0) {
            DWORD written{};
            WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
        }
    }
    g_handlers_running.fetch_sub(1, std::memory_order_acq_rel);
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void set_game_image(std::uintptr_t base, std::size_t size) noexcept {
    g_game_size.store(size, std::memory_order_release);
    g_game_base.store(base, std::memory_order_release);
}

void install_exception_reporter() noexcept {
    if (g_exception_handler) return;
    std::wstring path;
    {
        std::lock_guard lock(g_mutex);
        if (!g_initialized) return;
        path = g_path;
    }
    // FILE_APPEND_DATA makes every WriteFile an atomic append next to the writer thread's lines.
    const HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    for (auto& slot : g_reported_addresses) slot.store(0, std::memory_order_release);
    g_exception_file.store(file, std::memory_order_release);
    g_exception_handler = AddVectoredExceptionHandler(1, report_exception);
    if (!g_exception_handler) {
        g_exception_file.store(INVALID_HANDLE_VALUE, std::memory_order_release);
        CloseHandle(file);
    }
}

void remove_exception_reporter() noexcept {
    if (!g_exception_handler) return;
    RemoveVectoredExceptionHandler(g_exception_handler);
    g_exception_handler = nullptr;
    // A handler call already in progress on another thread must finish before the code unloads.
    while (g_handlers_running.load(std::memory_order_acquire) != 0) Sleep(1);
    const HANDLE file = g_exception_file.exchange(INVALID_HANDLE_VALUE, std::memory_order_acq_rel);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

bool initialize() {
    std::lock_guard lock(g_mutex);
    if (g_initialized) return true;
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size || size > 32768) return false;
    std::wstring local(size, L'\0');
    size = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), size);
    if (!size) return false;
    local.resize(size);

    const std::wstring root = local + L"\\gta6master";
    const std::wstring directory = root + L"\\logs";
    if (!CreateDirectoryW(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;

    g_path = directory + L"\\gta6master-" + std::to_wstring(GetCurrentProcessId()) + L".log";
    g_stopping = false;
    g_initialized = true;
    g_writer = std::thread(write_file);
    return true;
}

void shutdown() {
    {
        std::lock_guard lock(g_mutex);
        if (!g_initialized) return;
        g_stopping = true;
    }
    g_has_pending.notify_one();
    if (g_writer.joinable()) g_writer.join();
    std::lock_guard lock(g_mutex);
    g_initialized = false;
}

void write(std::string_view message) {
    if (message.empty()) return;
    std::string line = timestamp();
    line.append(message);
    if (line.back() != '\n') line.push_back('\n');
    {
        std::lock_guard lock(g_mutex);
        g_history.push_back(line);
        if (g_history.size() > kMaximumVisibleLines) g_history.pop_front();
        if (g_initialized && g_pending.size() < kMaximumPendingLines) {
            g_pending.push_back(line);
        }
    }
    g_has_pending.notify_one();
}

std::vector<std::string> recent(std::size_t limit) {
    std::lock_guard lock(g_mutex);
    const auto count = (std::min)(limit, g_history.size());
    std::vector<std::string> lines;
    lines.reserve(count);
    auto begin = g_history.end() - static_cast<std::ptrdiff_t>(count);
    for (auto it = begin; it != g_history.end(); ++it) lines.push_back(*it);
    return lines;
}

std::wstring file_path() {
    std::lock_guard lock(g_mutex);
    return g_path;
}

} // namespace gta6master_log
