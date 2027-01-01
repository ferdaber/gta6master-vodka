#include "script_heap.hpp"

#include "game_memory.hpp"
#include "process_memory.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace script_heap {
namespace {

// Same pattern as fitness_features / cheat_features: P_YOUNG_SPACE at +3, P_OLD_SPACE at +39.
constexpr const char* kGcCheckPattern =
    "48 8B 05 ?? ?? ?? ?? 48 89 1E 48 8D 88 FF FF 1F 00 48 39 D8 0F 96 C0 48 39 D9 0F 93 C1 "
    "20 C1 80 F9 01 75 ?? 48 2B 35 ?? ?? ?? ??";
constexpr std::size_t kScanBudget = 128u * 1024u * 1024u;
constexpr std::size_t kChunk = 64 * 1024;

// A Program's table of its TypeRecords.
constexpr std::size_t kProgramTypeCount = 0x28;
constexpr std::size_t kProgramTypes = 0x30;
constexpr std::size_t kTypeRecordSize = 0x88;
constexpr std::uint32_t kMaxTypes = 1u << 20;

std::atomic<std::uintptr_t> g_young_space_global{};
std::atomic<std::uintptr_t> g_old_space_global{};

bool resolve_rip_relative(std::uintptr_t instruction, std::size_t disp_offset, std::size_t insn_size,
                          std::uintptr_t& out) noexcept {
    std::int32_t disp{};
    if (!game_memory::read(instruction + disp_offset, disp)) return false;
    out = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(instruction + insn_size) + disp);
    return true;
}

// Remembers the last readable and unreadable VirtualQuery region, so that checking many candidate
// type records does not fault (a caught fault is slow) or query the system for every one.
struct ReadableRanges {
    std::uintptr_t ok_start{}, ok_end{}, bad_start{}, bad_end{};

    bool readable(std::uintptr_t address, std::size_t size) noexcept {
        if (!game_memory::plausible(address, size)) return false;
        const std::uintptr_t end = address + size;
        if (address >= ok_start && end <= ok_end) return true;
        if (address >= bad_start && end <= bad_end) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) return false;
        const auto start = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto stop = start + mbi.RegionSize;
        const bool ok = mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
        if (ok) {
            ok_start = start;
            ok_end = stop;
            return end <= stop;
        }
        bad_start = start;
        bad_end = stop;
        return false;
    }

    template <typename T>
    bool read(std::uintptr_t address, T& out) noexcept {
        return readable(address, sizeof(T)) && game_memory::read(address, out);
    }
};

bool record_matches(std::uintptr_t record, const Type& type, ReadableRanges& ranges, std::uintptr_t& program) {
    std::uint64_t hash{};
    std::uint32_t program_hash{};
    return ranges.read(record + kTypeRecordHash, hash) && hash == type.type_hash &&
        ranges.read(record + kTypeRecordProgram, program) && program >= 0x10000 &&
        (!type.program || program == type.program) &&
        ranges.read(program + kProgramHash, program_hash) && program_hash == type.program_hash;
}

// The type's record in its program's table, or 0 when it is not there exactly once. Records of some
// engine types live in the game image instead.
std::uintptr_t record_in_table(const Type& type) noexcept {
    std::uint32_t program_hash{}, count{};
    std::uintptr_t table{}, owner{};
    if (!type.program || !game_memory::read(type.program + kProgramHash, program_hash) ||
        program_hash != type.program_hash || !game_memory::read(type.program + kProgramTypeCount, count) ||
        count > kMaxTypes || !game_memory::read(type.program + kProgramTypes, table))
        return 0;
    table &= static_cast<std::uintptr_t>(kHeaderMask);
    if ((table & 7u) != 0 || !game_memory::plausible(table, count * kTypeRecordSize)) return 0;
    std::uintptr_t found{};
    std::size_t matches{};
    const bool complete = fault_guard::guarded([&] {
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto record = table + i * kTypeRecordSize;
            if (*reinterpret_cast<const std::uint64_t*>(record + kTypeRecordHash) != type.type_hash) continue;
            found = record;
            ++matches;
        }
    });
    return complete && matches == 1 && game_memory::read(found + kTypeRecordProgram, owner) && owner == type.program
        ? found : 0;
}

// `scanned` is the allocation the previous space was in. With `out.record` set, only that type's objects count.
bool scan_space(std::uintptr_t space_global, const Type& type, Accept accept, void* user, std::size_t& budget,
                std::unordered_set<std::uintptr_t>& rejected, ReadableRanges& ranges, const void*& scanned, Found& out) {
    std::uintptr_t base{};
    if (!space_global || !game_memory::read(space_global, base) || base < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(base), &mbi, sizeof(mbi))) return false;
    const void* allocation = mbi.AllocationBase;
    if (allocation == scanned) return false;
    scanned = allocation;

    std::vector<std::pair<std::uintptr_t, std::size_t>> regions;
    std::uintptr_t heap_min = ~std::uintptr_t{0}, heap_max = 0;
    for (auto address = reinterpret_cast<std::uintptr_t>(allocation);
         VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi)) &&
         mbi.AllocationBase == allocation;) {
        const auto start = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        if (mbi.RegionSize == 0 || start + mbi.RegionSize <= address) break;
        if (mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0) {
            regions.emplace_back(start, mbi.RegionSize);
            heap_min = (std::min)(heap_min, start);
            heap_max = (std::max)(heap_max, start + mbi.RegionSize);
        }
        address = start + mbi.RegionSize;
    }

    std::vector<std::uint8_t> buffer(kChunk);
    for (const auto& [start, size] : regions) {
        if (budget == 0) break;
        const std::size_t to_read = (std::min)(size, budget);
        budget -= to_read;
        for (std::size_t offset = 0; offset < to_read; offset += kChunk) {
            const std::size_t length = (std::min)(kChunk, to_read - offset);
            if (!game_memory::read(start + offset, buffer.data(), length)) continue;
            for (std::size_t pos = 0; pos + 8 <= length; pos += 8) {
                std::uint64_t word{};
                std::memcpy(&word, buffer.data() + pos, sizeof(word));
                const auto record = static_cast<std::uintptr_t>(word & kHeaderMask);
                if (out.record) {
                    if (record != out.record) continue;
                } else {
                    // Type records live outside the GC heap; anything inside it is a field, not a header.
                    if (record < 0x10000 || (record & 7u) != 0 || (record >> 47) != 0) continue;
                    if (record >= heap_min && record < heap_max) continue;
                    if (rejected.count(record)) continue;
                    std::uintptr_t program{};
                    if (!record_matches(record, type, ranges, program)) {
                        rejected.insert(record);
                        continue;
                    }
                    out.record = record;
                    out.program = program;
                }
                const std::uintptr_t candidate = start + offset + pos;
                // The caller's test sees every object of the type in turn; a refusal moves on to the next.
                if (accept && !accept(user, candidate)) continue;
                out.object = candidate;
                return true;
            }
        }
    }
    return false;
}

}  // namespace

void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept {
    g_young_space_global.store(0, std::memory_order_release);
    g_old_space_global.store(0, std::memory_order_release);
    if (text_end <= text_start) return;
    const auto pattern = process_memory::parse_pattern(kGcCheckPattern);
    if (!pattern) return;
    const auto text = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text_start),
                                                    text_end - text_start);
    const auto matches = process_memory::find_matches(text, *pattern);
    if (matches.count != 1) return;
    const std::uintptr_t match = text_start + matches.first;
    std::uintptr_t young{}, old{};
    if (resolve_rip_relative(match, 3, 7, young) && resolve_rip_relative(match, 39, 43, old)) {
        g_young_space_global.store(young, std::memory_order_release);
        g_old_space_global.store(old, std::memory_order_release);
    }
}

bool available() noexcept {
    return g_old_space_global.load(std::memory_order_acquire) != 0 &&
        g_young_space_global.load(std::memory_order_acquire) != 0;
}

bool find_matching(const Type& type, Accept accept, void* user, Found& out) noexcept {
    out = {};
    if (!available()) return false;
    try {
        std::unordered_set<std::uintptr_t> rejected;
        rejected.reserve(2048);
        ReadableRanges ranges;
        std::size_t budget = kScanBudget;
        const void* scanned{};
        out.record = record_in_table(type);
        if (out.record) out.program = type.program;
        const auto scan = [&](const std::atomic<std::uintptr_t>& space) {
            return scan_space(space.load(std::memory_order_acquire), type, accept, user, budget, rejected, ranges, scanned, out);
        };
        const bool found = scan(g_old_space_global) || scan(g_young_space_global);
        if (!found) out = {};  // a scan that saw the type but no accepted object leaves no half answer
        return found;
    } catch (...) {
        out = {};
        return false;
    }
}

bool find_first(const Type& type, Found& out) noexcept { return find_matching(type, nullptr, nullptr, out); }

bool still_there(std::uintptr_t object, std::uintptr_t record) noexcept {
    std::uint64_t header{};
    return record && (object & 7u) == 0 && game_memory::read(object, header) &&
        static_cast<std::uintptr_t>(header & kHeaderMask) == record;
}

}  // namespace script_heap
