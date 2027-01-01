#pragma once

#include <cstddef>
#include <cstdint>

// Writing loaded script bytecode, shared by the features that patch it. A program's code is one
// contiguous block at u64[program + 0xE8], addressed by code offset, and holds the file's encoded
// bytes. Callers write only inside script_call::invoke_scope, after checking the program and the
// bytes there.
namespace script_code {

inline constexpr std::uintptr_t kProgramCodeOffset = 0xE8;      // program: u64 loaded code base
inline constexpr std::uintptr_t kProgramCodeSizeOffset = 0xF8;  // program: u32 code size

// Page protection for a code write (Windows PAGE_* and MEM_COMMIT values, so the header does not
// need <Windows.h>). Writable pages are written directly; read-only ones are made writable for the
// write and restored right after; anything else is refused.
inline constexpr std::uint32_t kMemCommit = 0x1000;
inline constexpr std::uint32_t kPageNoAccess = 0x01, kPageReadOnly = 0x02, kPageReadWrite = 0x04,
    kPageWriteCopy = 0x08, kPageExecute = 0x10, kPageExecuteRead = 0x20, kPageExecuteReadWrite = 0x40,
    kPageExecuteWriteCopy = 0x80, kPageGuard = 0x100;
enum class ProtectPlan : std::uint8_t { Direct, Change, Refuse };
struct ProtectDecision {
    ProtectPlan plan{ProtectPlan::Refuse};
    std::uint32_t temporary{};  // Change: the protection to set for the write
};
[[nodiscard]] constexpr ProtectDecision code_protect_plan(std::uint32_t state, std::uint32_t protect) noexcept {
    if (state != kMemCommit || (protect & kPageGuard) != 0) return {};
    switch (protect & 0xFFu) {
    case kPageReadWrite:
    case kPageWriteCopy:
    case kPageExecuteReadWrite:
    case kPageExecuteWriteCopy:
        return {ProtectPlan::Direct, 0};
    case kPageReadOnly: return {ProtectPlan::Change, kPageReadWrite};
    case kPageExecuteRead: return {ProtectPlan::Change, kPageExecuteReadWrite};
    default: return {};
    }
}

[[nodiscard]] const char* protect_name(std::uint32_t protect) noexcept;

// A write of loaded script code (1 to kMaxCodeWrite bytes). The page protection of the first and the last byte
// is queried first: writable pages are written directly; read-only ones are made writable for the
// write and their protection restored and checked right after; pages that differ, or anything
// else, are refused. `expected` is read again just before the write.
inline constexpr std::size_t kMaxCodeWrite = 96;
struct CodeByteWrite {
    bool wrote{};
    std::uint32_t state{};
    std::uint32_t protect_before{};
    bool changed{};
    std::uint32_t protect_temporary{};
    bool restored{};
    std::uint32_t protect_after{};
    bool after_read{};
    std::uint8_t after{};  // the first byte after the write
    const char* failure{};
};
[[nodiscard]] CodeByteWrite write_code(std::uintptr_t address, const std::uint8_t* expected, const std::uint8_t* value,
                                       std::size_t size) noexcept;

}  // namespace script_code
