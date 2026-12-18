#pragma once

#include "script_context.hpp"

#include <cstddef>
#include <cstdint>

// Finding a script program's static variables in a running script context (Scarlett 1.0.2.1).
//
// A context keeps the statics of its root program and of everything that program imports in one
// block. Each 24-byte import record of the root gives the offset of that program's part:
//     address = [context + 0x2C0] + u32[record + 0x0C] + offset
// Record 0 stands for the root program itself. The offsets differ between root programs, so they
// are read at run time. Evidence: VM opcodes 94, 96, 431, 446, 448 and 449, thread setup 0x04F67770
// and allocation 0x0167C170.
//
// Pure logic over a MemoryReader, so it can be tested on fake memory.
namespace script_statics {

using script_context::MemoryReader;
using script_context::read_value;

inline constexpr std::uintptr_t kContextStaticsOffset = 0x2C0;  // context: pointer to the block
inline constexpr std::uintptr_t kRecordBaseOffset = 0x0C;       // import record: u32 offset in the block

// Where one program's statics are in one context. Keep it and call address() for every read.
struct Location {
    std::uintptr_t context{};
    std::uint32_t context_id{};
    std::uintptr_t root{};     // root program of the context
    std::uintptr_t record{};   // the program's import record
    std::uintptr_t program{};
    std::uint32_t program_hash{};
    std::uint32_t size{};      // bytes of statics up to the next record, 0 when this is the last one
    const char* failure{};     // literal; null when the program was found
    [[nodiscard]] constexpr bool ok() const noexcept { return context != 0 && !failure; }
};

[[nodiscard]] inline Location locate(const MemoryReader& reader, std::uintptr_t context,
                                     std::uint32_t program_hash) noexcept {
    Location out;
    out.context = context;
    out.program_hash = program_hash;
    auto fail = [&out](const char* why) { out.failure = why; return out; };
    std::uint32_t root_hash = 0, count = 0;
    std::uintptr_t table = 0;
    if (!read_value(reader, context + script_context::kIdOffset, out.context_id) ||
        !read_value(reader, context + script_context::kRootProgramOffset, out.root) ||
        !read_value(reader, out.root + script_context::kProgramHashOffset, root_hash))
        return fail("the context's root program could not be read");
    if (!read_value(reader, out.root + script_context::kImportCountOffset, count) ||
        !read_value(reader, out.root + script_context::kImportTableOffset, table) || table < 0x10000 ||
        count == 0 || count > script_context::kMaxImports)
        return fail("the root program's import table could not be read");
    std::uint32_t index = 0;
    bool found = false;
    if (root_hash == program_hash) {
        out.program = out.root;
        found = true;
    } else {
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uintptr_t program = 0;
            std::uint32_t hash = 0;
            if (!read_value(reader, table + i * script_context::kImportEntrySize, program) ||
                !read_value(reader, program + script_context::kProgramHashOffset, hash) || hash != program_hash)
                continue;  // record 0 names no program
            if (found) return fail("more than one import record names the program");
            found = true;
            index = i;
            out.program = program;
        }
    }
    if (!found) return fail("the root program does not import the program");
    out.record = table + index * script_context::kImportEntrySize;
    if (index + 1 < count) {
        std::uint32_t base = 0, next = 0;
        if (!read_value(reader, out.record + kRecordBaseOffset, base) ||
            !read_value(reader, out.record + script_context::kImportEntrySize + kRecordBaseOffset, next) ||
            next <= base)
            return fail("the statics offsets in the import records make no sense");
        out.size = next - base;
    }
    return out;
}

// Address of a static of `bytes` bytes, or 0 when the context ended, was reused for another script
// or does not hold the program any more. Then locate() has to run again.
[[nodiscard]] inline std::uintptr_t address(const MemoryReader& reader, const Location& where,
                                            std::uint32_t offset, std::uint32_t bytes) noexcept {
    if (!where.ok() || (where.size && (offset > where.size || bytes > where.size - offset))) return 0;
    std::uint32_t id = 0, hash = 0, base = 0;
    std::uint8_t status = 0;
    std::uintptr_t root = 0, program = 0, statics = 0;
    if (!read_value(reader, where.context + script_context::kIdOffset, id) || id != where.context_id ||
        !read_value(reader, where.context + script_context::kStatusOffset, status) ||
        !script_context::status_usable(status) ||
        !read_value(reader, where.context + script_context::kRootProgramOffset, root) || root != where.root)
        return 0;
    if (where.program != where.root &&
        (!read_value(reader, where.record, program) || program != where.program)) return 0;
    if (!read_value(reader, where.program + script_context::kProgramHashOffset, hash) || hash != where.program_hash ||
        !read_value(reader, where.record + kRecordBaseOffset, base) ||
        !read_value(reader, where.context + kContextStaticsOffset, statics) || statics < 0x10000 ||
        (statics & 7u) != 0)
        return 0;
    return statics + base + offset;
}

} // namespace script_statics
