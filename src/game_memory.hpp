#pragma once

#include "fault_guard.hpp"
#include "script_context.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// Fast reads and writes of the game's memory from inside the game process: a plain copy under
// fault_guard. Use these on paths that run repeatedly while the player is in the game.
//
// process_memory::read and write call VirtualQuery and Read/WriteProcessMemory on every access.
// Under the runner that cost 100 to 700 microseconds per read on the game script thread, so a
// poll of 20 to 30 reads made a visible stutter (re-kit/reports/skip-journey-re-report.md,
// section 9). A guarded copy of the same 24 reads took about 1 microsecond in total.
//
// What changes: an unmapped, no-access or read-only target faults and the fault is caught, so
// the call returns false as before. A PAGE_GUARD page is not caught by fault_guard (the address
// checks below keep null and kernel addresses out; game heap and image pointers never point
// into a guard page). Keep process_memory for addresses from outside the trainer (Lua scripts).
namespace game_memory {

inline bool plausible(std::uintptr_t address, std::size_t size) noexcept {
    return address >= 0x10000 && (address >> 47) == 0 && size <= (std::uintptr_t{1} << 47) - address;
}

inline bool read(std::uintptr_t address, void* out, std::size_t size) noexcept {
    return plausible(address, size) &&
        fault_guard::guarded([&] { std::memcpy(out, reinterpret_cast<const void*>(address), size); });
}

inline bool write(std::uintptr_t address, const void* in, std::size_t size) noexcept {
    return plausible(address, size) &&
        fault_guard::guarded([&] { std::memcpy(reinterpret_cast<void*>(address), in, size); });
}

template <typename T>
bool read(std::uintptr_t address, T& out) noexcept {
    return read(address, &out, sizeof(T));
}

template <typename T>
bool write(std::uintptr_t address, const T& value) noexcept {
    return write(address, &value, sizeof(T));
}

// For script_context / script_statics lookups.
class Reader final : public script_context::MemoryReader {
public:
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        return game_memory::read(address, out, size);
    }
};

} // namespace game_memory
