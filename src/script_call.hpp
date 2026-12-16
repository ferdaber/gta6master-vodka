#pragma once

#include <cstdint>

// The engine's script_call: runs one function of a loaded script program on a script thread.
// Shared by fitness_features (controller Add*Points methods) and builtin_cheats (the game's own
// cheat handlers). Everything here runs on the game script thread.
namespace script_call {

// Finds script_call in .text by byte pattern. Called from native_invoker::initialize.
void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept;

// True when the pattern matched exactly once and no earlier call failed.
[[nodiscard]] bool available() noexcept;
// True after a call faulted or did not finish cleanly: script_call stays off for the session.
[[nodiscard]] bool suspect() noexcept;
[[nodiscard]] bool usable() noexcept;

enum class Result { Ok, Unavailable, NoThread, BadThreadState, Faulted, NotFinished };

// Calls the function at `code_offset` of `program` (a Program object pointer) on `thread`, with
// `argc` 8-byte argument slots. The thread's state byte is set to running for the call and
// restored afterwards. A fault or an unfinished call latches suspect().
Result invoke(std::uintptr_t thread, std::uint32_t code_offset, std::uint64_t program,
              std::uint32_t argc, const std::uint64_t* args, const char* caller) noexcept;
[[nodiscard]] const char* describe(Result result) noexcept;

} // namespace script_call
