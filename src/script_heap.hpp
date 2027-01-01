#pragma once

#include <cstddef>
#include <cstdint>

// Finds a live script object on the script VM's GC heap by its type: the object header's low 56 bits
// are its TypeRecord*, whose +0x10 is the 64-bit type hash and whose +0x50 is the owning Program*
// (program hash at +0x10). The heaps are P_OLD_SPACE and P_YOUNG_SPACE, found once through the same
// .text pattern fitness_features and cheat_features use. Both can name the same memory, which is then
// read once.
//
// The GC can move objects between frames, so callers keep the object only as a hint: check it with
// still_there() before each use, and scan again when it fails. A scan allocates and calls
// VirtualQuery, so it must never run inside the script VM lock (script_call's callbacks).
namespace script_heap {

inline constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;
inline constexpr std::size_t kTypeRecordHash = 0x10;
inline constexpr std::size_t kTypeRecordProgram = 0x50;
inline constexpr std::size_t kProgramHash = 0x10;
inline constexpr std::uintptr_t kFieldBase = 8;  // VM field +N is at object + 8 + N

struct Type {
    std::uint64_t type_hash{};
    std::uint32_t program_hash{};
    std::uintptr_t program{};  // when set, only types this Program owns; also makes the scan much faster
};

struct Found {
    std::uintptr_t object{};
    std::uintptr_t record{};   // the type's TypeRecord
    std::uintptr_t program{};  // its Program*, as script_call wants it
};

// Resolves the two heap globals. Called from native_invoker::initialize.
void prepare(std::uintptr_t text_start, std::uintptr_t text_end) noexcept;
[[nodiscard]] bool available() noexcept;

// Game script thread only, outside the VM lock. Scans the old space, then the young space, for the
// first object of `type`. Logs nothing.
[[nodiscard]] bool find_first(const Type& type, Found& out) noexcept;

// Tests one object of the searched type, in the order the scan meets them. Runs outside the VM lock, on
// the script thread; it may read game memory (use game_memory::read) and must not throw. Return true to
// take the object, false to go on to the next one.
using Accept = bool (*)(void* user, std::uintptr_t object) noexcept;

// Like find_first, but the first object that `accept` takes (many objects of one type can exist and only
// one is wanted). With a null `accept` it is find_first. Same rules: script thread, outside the VM lock,
// logs nothing. On failure `out` is empty.
[[nodiscard]] bool find_matching(const Type& type, Accept accept, void* user, Found& out) noexcept;

// No allocation, no system calls: true while the header at `object` still names `record`. Safe in
// script_call's callbacks.
[[nodiscard]] bool still_there(std::uintptr_t object, std::uintptr_t record) noexcept;

}  // namespace script_heap
