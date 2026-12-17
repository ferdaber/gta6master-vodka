#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// Choosing a script CONTEXT for script_call (Scarlett 1.0.2.1).
//
// The table at RVA 0x098C1840 (capacity) / 0x098C1848 (entries) maps a script id to a script
// context, not to a thread: the engine's own lookup (RVA 0x04F61F30, hash of the id into 16-byte
// {u32 id, u32 pad, void* context} entries) returns the context, and the story contexts own no
// thread. The engine borrows one for the duration of a call (see script_call.hpp).
//
// This header is pure logic over a MemoryReader so the choice can be tested on fake memory.
namespace script_context {

// Context object (all offsets confirmed in the game's code, RVAs in parentheses):
inline constexpr std::uintptr_t kRootProgramOffset = 0x270;  // Program* (RVA 0x01C1821D)
inline constexpr std::uintptr_t kRootHashOffset = 0x2B8;     // u32, root program hash
inline constexpr std::uintptr_t kStatusOffset = 0x344;       // u8 (RVA 0x0073A368)
inline constexpr std::uintptr_t kIdOffset = 0x348;           // u32, equals the table id
// Program object: +0x10 hash, +0x144 import count, +0x148 import table of 24-byte entries.
inline constexpr std::uintptr_t kProgramHashOffset = 0x10;
inline constexpr std::uintptr_t kImportCountOffset = 0x144;
inline constexpr std::uintptr_t kImportTableOffset = 0x148;
inline constexpr std::uintptr_t kImportEntrySize = 24;
// Import entry: +0 is a Program* (RVA 0x04BEC428 loads [entry] and indexes its +0x30; RVA
// 0x01C18263 loads [entry] as a Program). The hash of the imported program is at program+0x10.
// The older code read a hash at entry+8; that is still accepted as a second form of evidence.
inline constexpr std::uintptr_t kImportProgramOffset = 0;
inline constexpr std::uintptr_t kImportLegacyHashOffset = 8;
inline constexpr std::uint32_t kMaxImports = 512;
inline constexpr std::uint32_t kMaxTableEntries = 4096;

// Status byte: 1 starting, 2 set after its init ran, 3 -> 4 and then 5, 6, 7 on shutdown. The
// engine refuses 4, 5, 6 and 7 (RVA 0x0073A368..0x0073A3A5); a context that has not run its init
// (1) is not used either.
inline constexpr std::uint8_t kStatusInitDone = 2;
inline constexpr std::uint8_t kStatusRunning = 3;

constexpr bool status_usable(std::uint8_t status) noexcept {
    return status == kStatusInitDone || status == kStatusRunning;
}

class MemoryReader {
public:
    virtual ~MemoryReader() = default;
    // Copies `size` bytes; false when any of them is unreadable. Must not fault.
    virtual bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept = 0;
};

struct ImageRange {
    std::uintptr_t base{};
    std::size_t size{};
    [[nodiscard]] bool contains(std::uintptr_t address) const noexcept {
        return base && address >= base && address - base < size;
    }
};

enum class MatchKind : std::uint8_t { None, Root, Import };

struct Selection {
    std::uintptr_t context{};  // 0: nothing was chosen
    std::uint32_t id{};
    std::uint8_t status{};
    std::uint32_t root_hash{};  // hash of the context's root program (ctx+0x2B8)
    MatchKind kind{MatchKind::None};
    bool import_by_program{};   // for Import: matched through entry+0 (else entry+8)
};

struct Stats {
    std::uint32_t entries{};         // table entries with an id and a context
    std::uint32_t unreadable{};      // the entry or the context fields could not be read
    std::uint32_t bad_vtable{};      // the context's vtable is not inside the game image
    std::uint32_t id_mismatch{};     // ctx+0x348 differs from the table id
    std::uint32_t bad_status{};      // status is not 2 or 3
    std::uint32_t no_match{};        // right kind of context, but not the target program
};

template <typename T>
bool read_value(const MemoryReader& reader, std::uintptr_t address, T& out) noexcept {
    return address >= 0x10000 && reader.read(address, &out, sizeof(T));
}

namespace detail {

inline bool program_hash(const MemoryReader& reader, std::uintptr_t program, std::uint32_t& hash) noexcept {
    return program >= 0x10000 && read_value(reader, program + kProgramHashOffset, hash);
}

// True when the context's root program is `target` or imports it. Unreadable program data is
// "no match", never a guess.
inline bool matches_program(const MemoryReader& reader, std::uintptr_t context, std::uint32_t target,
                            Selection& out) noexcept {
    std::uint32_t root_hash = 0;
    if (!read_value(reader, context + kRootHashOffset, root_hash)) return false;
    std::uintptr_t program = 0;
    const bool have_program = read_value(reader, context + kRootProgramOffset, program) && program >= 0x10000;
    std::uint32_t program_hash_value = 0;
    const bool have_hash = have_program && program_hash(reader, program, program_hash_value);
    out.root_hash = root_hash;
    if (root_hash == target || (have_hash && program_hash_value == target)) {
        out.kind = MatchKind::Root;
        return true;
    }
    if (!have_program) return false;
    std::uint32_t count = 0;
    std::uintptr_t table = 0;
    if (!read_value(reader, program + kImportCountOffset, count) ||
        !read_value(reader, program + kImportTableOffset, table) || !table || count == 0 || count > kMaxImports)
        return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uintptr_t entry = table + i * kImportEntrySize;
        std::uintptr_t imported = 0;
        std::uint32_t hash = 0;
        // Entry 0 of the table has hash 0 and no program: skip null and zero entries.
        if (read_value(reader, entry + kImportProgramOffset, imported) && imported >= 0x10000 &&
            program_hash(reader, imported, hash) && hash == target) {
            out.kind = MatchKind::Import;
            out.import_by_program = true;
            return true;
        }
        if (read_value(reader, entry + kImportLegacyHashOffset, hash) && hash != 0 && hash == target) {
            out.kind = MatchKind::Import;
            out.import_by_program = false;
            return true;
        }
    }
    return false;
}

}  // namespace detail

// Walks the table and returns the matching context with the lowest id. An entry is accepted only
// if its vtable is inside the image, ctx+0x348 equals the entry id, the status is 2 or 3, and for
// EVERY hash in `targets` the root program is that program or imports it. There is no fallback to
// any other context (for example one that imports only some of the targets): with no match,
// Selection::context is 0 and `stats` says why. Selection::kind/import_by_program describe how
// targets[0] matched.
inline Selection select_context(const MemoryReader& reader, std::uintptr_t table, std::uint32_t capacity,
                                const ImageRange& image, const std::uint32_t* targets, std::size_t target_count,
                                Stats& stats) noexcept {
    Selection best;
    stats = {};
    if (!table || capacity == 0 || capacity > kMaxTableEntries || !targets || target_count == 0) return best;
    for (std::uint32_t i = 0; i < capacity; ++i) {
        struct Entry {
            std::uint32_t id;
            std::uint32_t pad;
            std::uint64_t context;
        } entry{};
        static_assert(sizeof(Entry) == 16);
        if (!reader.read(table + i * sizeof(Entry), &entry, sizeof(entry))) {
            ++stats.unreadable;
            break;  // the rest of the table is in the same unreadable block
        }
        if (!entry.id || !entry.context) continue;
        ++stats.entries;
        const auto context = static_cast<std::uintptr_t>(entry.context);
        std::uintptr_t vtable = 0;
        std::uint32_t id = 0;
        std::uint8_t status = 0;
        if (!read_value(reader, context, vtable) || !read_value(reader, context + kIdOffset, id) ||
            !read_value(reader, context + kStatusOffset, status)) {
            ++stats.unreadable;
            continue;
        }
        if (!image.contains(vtable)) { ++stats.bad_vtable; continue; }
        if (id != entry.id) { ++stats.id_mismatch; continue; }
        if (!status_usable(status)) { ++stats.bad_status; continue; }
        Selection candidate;
        candidate.context = context;
        candidate.id = entry.id;
        candidate.status = status;
        bool all = true;
        for (std::size_t t = 0; t < target_count && all; ++t) {
            Selection how = candidate;
            all = detail::matches_program(reader, context, targets[t], how);
            if (all && t == 0) candidate = how;
        }
        if (!all) { ++stats.no_match; continue; }
        if (!best.context || candidate.id < best.id) best = candidate;
    }
    return best;
}

// One log line for a failed search, with the number of entries and each rejection reason.
inline void format_failure(const Stats& stats, const std::uint32_t* targets, std::size_t target_count, char* out,
                           std::size_t size) noexcept {
    char names[64] = {};
    std::size_t used = 0;
    for (std::size_t i = 0; i < target_count && used + 12 < sizeof(names); ++i)
        used += static_cast<std::size_t>(std::snprintf(names + used, sizeof(names) - used, "%s%08x", i ? "+" : "",
                                                       targets[i]));
    std::snprintf(out, size,
        "no script context for program(s) %s: %u table entries; rejected: %u unreadable, %u vtable outside "
        "the image, %u id mismatch, %u status not 2 or 3, %u do not run all of the programs.",
        names, stats.entries, stats.unreadable, stats.bad_vtable, stats.id_mismatch, stats.bad_status,
        stats.no_match);
}

}  // namespace script_context
