#include "bret_script.hpp"

#include "game_memory.hpp"
#include "native_invoker.hpp"

namespace bret_script {
namespace {

constexpr std::uint64_t kSearchMs = 2000;

script_statics::Location g_script;
std::uint64_t g_last_search{};
script_heap::Found g_main;  // the GC may move it

}  // namespace

bool running() noexcept { return script_statics::address(game_memory::Reader{}, g_script, 0, 0) != 0; }

const script_statics::Location* locate(std::uint64_t now) noexcept {
    if (g_script.ok()) {
        if (running()) return &g_script;
        g_script = {};
        g_main = {};
        g_last_search = 0;
    }
    if (g_last_search && now - g_last_search < kSearchMs) return nullptr;
    g_last_search = now;
    const auto selection = native_invoker::find_script_context_for_programs({kProgramHash}, false);
    if (selection.context)
        g_script = script_statics::locate(game_memory::Reader{}, selection.context, kProgramHash);
    return g_script.ok() ? &g_script : nullptr;
}

const script_heap::Found* find_main(std::uint64_t now, scan_backoff::State& scan) noexcept {
    if (g_main.object && script_heap::still_there(g_main.object, g_main.record)) return &g_main;
    g_main = {};
    if (!scan_backoff::due(scan, now)) return nullptr;
    const auto set_up = [](void*, std::uintptr_t object) noexcept {
        Main m;
        return read_main([](std::uintptr_t address, auto& value) noexcept { return game_memory::read(address, value); },
                         object, m);
    };
    if (!script_heap::find_matching({kMainTypeHash, kProgramHash, g_script.program}, set_up, nullptr, g_main)) {
        scan_backoff::missed(scan, now);
        return nullptr;
    }
    // An object that moves is not searched for again at once.
    scan = {now, 0};
    return &g_main;
}

void forget_main() noexcept { g_main = {}; }

}  // namespace bret_script
