#include "script_code.hpp"

#include "game_memory.hpp"

#include <Windows.h>

#include <cstring>

namespace script_code {
namespace {

// A write of `size` bytes with a fault guard (no C++ objects here, so __try is allowed).
bool guarded_write_bytes(std::uintptr_t address, const std::uint8_t* value, std::size_t size) noexcept {
#if defined(_MSC_VER)
    __try {
        for (std::size_t i = 0; i < size; ++i) reinterpret_cast<volatile std::uint8_t*>(address)[i] = value[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), value, size, &written) &&
        written == size;
#endif
}

}  // namespace

const char* protect_name(std::uint32_t protect) noexcept {
    switch (protect & 0xFFu) {
    case kPageNoAccess: return "PAGE_NOACCESS";
    case kPageReadOnly: return "PAGE_READONLY";
    case kPageReadWrite: return "PAGE_READWRITE";
    case kPageWriteCopy: return "PAGE_WRITECOPY";
    case kPageExecute: return "PAGE_EXECUTE";
    case kPageExecuteRead: return "PAGE_EXECUTE_READ";
    case kPageExecuteReadWrite: return "PAGE_EXECUTE_READWRITE";
    case kPageExecuteWriteCopy: return "PAGE_EXECUTE_WRITECOPY";
    default: return "other";
    }
}

CodeByteWrite write_code(std::uintptr_t address, const std::uint8_t* expected, const std::uint8_t* value,
                         std::size_t size) noexcept {
    CodeByteWrite w;
    if (size == 0 || size > kMaxCodeWrite) {
        w.failure = "bad size";
        return w;
    }
    MEMORY_BASIC_INFORMATION mbi{}, last{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi)) ||
        !VirtualQuery(reinterpret_cast<const void*>(address + size - 1), &last, sizeof(last))) {
        w.failure = "VirtualQuery failed";
        return w;
    }
    w.state = mbi.State;
    w.protect_before = mbi.Protect;
    const auto plan = code_protect_plan(mbi.State, mbi.Protect);
    if (plan.plan == ProtectPlan::Refuse || last.State != mbi.State || last.Protect != mbi.Protect) {
        w.failure = "the page is not committed, or its protection does not allow the write";
        return w;
    }
    std::uint8_t current[kMaxCodeWrite]{};
    if (!game_memory::read(address, current, size) || std::memcmp(current, expected, size) != 0) {
        w.failure = "the bytes changed before the write";
        return w;
    }
    DWORD old = 0;
    if (plan.plan == ProtectPlan::Change) {
        w.protect_temporary = plan.temporary;
        if (!VirtualProtect(reinterpret_cast<void*>(address), size, plan.temporary, &old)) {
            w.failure = "VirtualProtect (make writable) failed";
            return w;
        }
        w.changed = true;
    }
    w.wrote = guarded_write_bytes(address, value, size);
    if (w.changed) {
        DWORD ignored = 0;
        MEMORY_BASIC_INFORMATION back{}, back_last{};
        w.restored = VirtualProtect(reinterpret_cast<void*>(address), size, old, &ignored) &&
            VirtualQuery(reinterpret_cast<const void*>(address), &back, sizeof(back)) && back.Protect == old &&
            VirtualQuery(reinterpret_cast<const void*>(address + size - 1), &back_last, sizeof(back_last)) &&
            back_last.Protect == old;
        w.protect_after = back.Protect;
    } else {
        w.restored = true;
        w.protect_after = mbi.Protect;
    }
    w.after_read = game_memory::read(address, w.after);
    if (!w.wrote && !w.failure) w.failure = "the write faulted";
    return w;
}

}  // namespace script_code
