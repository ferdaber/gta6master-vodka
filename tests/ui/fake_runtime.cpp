// Stands in for src/native_invoker.cpp in the UI preview: every Native "exists", and nothing runs.
// The real feature modules link against this, so a new option whose available() only checks its
// Native handlers shows up enabled in the preview without any extra work here.
#include "fake_runtime.hpp"

#include "native_invoker.hpp"

namespace {

bool g_ready = true;

void unused_handler(native_invoker::CallContext*) {}

} // namespace

namespace ui_preview {

void set_game_ready(bool ready) noexcept { g_ready = ready; }
bool game_ready() noexcept { return g_ready; }

} // namespace ui_preview

namespace native_invoker {

Handler find_handler(std::uint64_t) noexcept { return g_ready ? &unused_handler : nullptr; }
// Queued callbacks are dropped, so nothing should get here; report a failed call if it does.
bool call_guarded(Handler, CallContext*, std::uint64_t) noexcept { return false; }
std::uint32_t last_call_fault() noexcept { return 0; }

ScriptThreadScope::ScriptThreadScope() noexcept = default;
ScriptThreadScope::~ScriptThreadScope() = default;

bool initialize() { return g_ready; }
bool shutdown() { return true; }
bool ready() noexcept { return g_ready; }
// No image: anything that reads game memory directly reports itself unavailable. shims.hpp covers those.
std::uintptr_t game_image_base() { return 0; }
std::size_t handler_count() noexcept { return g_ready ? 6000 : 0; }
std::wstring status() { return g_ready ? L"Ready" : L"Waiting for the game"; }
script_context::Selection find_script_context_for_programs(const std::uint32_t*, std::size_t) noexcept { return {}; }
std::uintptr_t script_tls_block() noexcept { return 0; }
bool script_tls_known() noexcept { return false; }
std::uintptr_t* active_script_slot() noexcept { return nullptr; }
bool queue(std::function<void()>) { return g_ready; }

} // namespace native_invoker
