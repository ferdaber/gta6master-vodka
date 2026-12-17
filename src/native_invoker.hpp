#pragma once

#include "script_context.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>

namespace native_invoker {

struct alignas(16) scrGuid {
    std::uint64_t Low{};
    std::uint64_t High{};

    [[nodiscard]] bool IsValid() const noexcept { return Low != 0 || High != 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] bool operator==(const scrGuid&) const noexcept = default;
};
static_assert(sizeof(scrGuid) == 16 && alignof(scrGuid) == 16);

using Entity = scrGuid;
using Ped = scrGuid;

class CallContext {
public:
    static constexpr std::size_t max_argument_slots = 32;

    CallContext() noexcept { reset(); }

    void reset() noexcept {
        arguments_ = argument_slots_;
        return_value_ = return_slots_;
        argument_count_ = 0;
        reserved_ = 0;
        valid_ = true;
        std::memset(argument_slots_, 0, sizeof(argument_slots_));
        std::memset(return_slots_, 0, sizeof(return_slots_));
    }

    template<typename T>
    void push(T value) noexcept {
        if (!valid_) return;
        using Value = std::decay_t<T>;
        static_assert(sizeof(Value) <= 16);
        constexpr auto slot_count = (sizeof(Value) + sizeof(std::uint64_t) - 1) /
            sizeof(std::uint64_t);
        if constexpr (slot_count > 1) {
            if (static_cast<std::size_t>(argument_count_) + slot_count > max_argument_slots) {
                valid_ = false;
                return;
            }
            std::memset(&argument_slots_[argument_count_], 0,
                slot_count * sizeof(std::uint64_t));
            std::memcpy(&argument_slots_[argument_count_], &value, sizeof(value));
            argument_count_ += static_cast<std::int32_t>(slot_count);
        } else if constexpr (std::is_same_v<Value, bool>) {
            if (static_cast<std::size_t>(argument_count_) + 1 > max_argument_slots) {
                valid_ = false;
                return;
            }
            argument_slots_[argument_count_++] = value ? 1 : 0;
        } else {
            if (static_cast<std::size_t>(argument_count_) + 1 > max_argument_slots) {
                valid_ = false;
                return;
            }
            std::uint64_t slot = 0;
            std::memcpy(&slot, &value, sizeof(value));
            argument_slots_[argument_count_++] = slot;
        }
    }

    template<typename T>
    [[nodiscard]] T result() const noexcept {
        if constexpr (std::is_same_v<T, bool>) {
            return *static_cast<const std::uint8_t*>(return_value_) != 0;
        }
        T value{};
        std::memcpy(&value, return_value_, sizeof(value));
        return value;
    }

    [[nodiscard]] std::uint64_t* argument_data() noexcept { return argument_slots_; }
    [[nodiscard]] void* return_data() noexcept { return return_slots_; }
    [[nodiscard]] std::int32_t argument_count() const noexcept { return argument_count_; }
    [[nodiscard]] bool valid() const noexcept { return valid_; }

private:
    std::uint64_t* arguments_{};
    void* return_value_{};
    std::int32_t argument_count_{};
    std::uint32_t reserved_{};
    bool valid_{true};
    alignas(16) std::uint64_t argument_slots_[max_argument_slots]{};
    alignas(16) std::uint64_t return_slots_[4]{};
};

using Handler = void(*)(CallContext*);
Handler find_handler(std::uint64_t hash) noexcept;
// Runs a handler under fault_guard: a Native fed a stale or half-built entity (a pool slot being
// created or freed) faults inside the game; this turns that into a failed call, not a crash.
bool call_guarded(Handler handler, CallContext* context, std::uint64_t hash) noexcept;
// Hardware exception code of this thread's most recent guarded Native call, or 0 if it returned.
[[nodiscard]] std::uint32_t last_call_fault() noexcept;

// Natives that create script-owned entities (CREATE_PED) register the entity with the game's
// active script thread, read from the TLS block at +0x1478. The UpdateAll hook runs between
// scripts, where that slot is null, so those Natives fault. This scope does what the game's
// own call path at RVA 0x3DE2041 does: save the slot, point it at a running script thread for
// the scope, and restore it. Use it only inside queued callbacks (the game script thread).
// Known issue: the table it searches holds script contexts, not threads (script_context.hpp), so
// it can never find a thread. It is therefore switched off: it never writes the slot and active()
// is always false (see the note above valid_script_thread in native_invoker.cpp).
class ScriptThreadScope {
public:
    ScriptThreadScope() noexcept;
    ~ScriptThreadScope();
    ScriptThreadScope(const ScriptThreadScope&) = delete;
    ScriptThreadScope& operator=(const ScriptThreadScope&) = delete;
    // False when no registered script thread passed validation; the slot is unchanged then.
    [[nodiscard]] bool active() const noexcept { return slot_ != nullptr; }
    [[nodiscard]] std::uint32_t thread_id() const noexcept { return thread_id_; }

private:
    std::uintptr_t* slot_{};
    std::uintptr_t previous_{};
    std::uint32_t thread_id_{};
};

bool initialize();
bool shutdown();
[[nodiscard]] bool ready() noexcept;
[[nodiscard]] std::uintptr_t game_image_base();
[[nodiscard]] std::size_t handler_count() noexcept;
[[nodiscard]] std::wstring status();
// Finds the script context (not a thread: story contexts own none) of the running script whose
// root program is program_hash or imports it, for script_call::invoke. The lowest id wins and
// there is no fallback to another context: on failure `context` is 0 and one log line says why.
// Must be called on the game script thread.
// The context must be (or import) every program in `hashes`; fitness passes gamemodes, the cheats
// pass the cheat script and gamemodes, which selects the main story context.
[[nodiscard]] script_context::Selection find_script_context_for_programs(const std::uint32_t* hashes,
                                                                         std::size_t count) noexcept;
[[nodiscard]] inline script_context::Selection find_script_context_for_programs(
    std::initializer_list<std::uint32_t> hashes) noexcept {
    return find_script_context_for_programs(hashes.begin(), hashes.size());
}
// The game's script TLS block of the calling thread, or 0. It is found through the game's own
// access site (script_tls.hpp), NOT as gs:[0x58][0]: under the runner the game's block is another
// TLS slot. Resolved per call because it is per thread. Script thread only.
[[nodiscard]] std::uintptr_t script_tls_block() noexcept;
// True when the access site next to the "TLS holder" signature was recognised at startup.
[[nodiscard]] bool script_tls_known() noexcept;
// Address of the active script thread slot (block + 0x1478) of the calling thread, or null when
// the game TLS block is not available. Script thread only.
[[nodiscard]] std::uintptr_t* active_script_slot() noexcept;
bool queue(std::function<void()> callback);

template<typename Return, typename... Arguments>
Return invoke(std::uint64_t hash, Arguments&&... arguments) noexcept {
    static_assert(!std::is_reference_v<Return>);
    thread_local CallContext context;
    context.reset();
    (context.push(std::forward<Arguments>(arguments)), ...);
    if (!context.valid()) {
        if constexpr (!std::is_void_v<Return>) return Return{};
        else return;
    }
    auto handler = find_handler(hash);
    if (!handler) {
        if constexpr (!std::is_void_v<Return>) return Return{};
        else return;
    }
    if (!call_guarded(handler, &context, hash)) {
        if constexpr (!std::is_void_v<Return>) return Return{};
        else return;
    }
    if constexpr (!std::is_void_v<Return>) return context.result<Return>();
}

} // namespace native_invoker
