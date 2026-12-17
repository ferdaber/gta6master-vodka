#pragma once

#include "fault_guard.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// How the game reaches its per-thread script TLS block, and how we reach the same block.
//
// The game's own access (RVA 0x04F61F00 and every other site) is `mov rax, gs:[0x58]` followed by
// `mov rax, [rax]`: slot 0 of the TLS array. That is only right when the game is the main
// executable. Under vodka/larp/victory the runner maps the game into its own process and rewrites
// every `mov reg, gs:[0x58]` (9 bytes: 65 48 8B 04 25 58 00 00 00) into `call rel32` + the 4-byte
// nop (E8 rel32 0F 1F 40 00). The call goes to a per-register stub in the page below the image
// (the rax stub is `mov rax, gs:[0x58]; lea rax, [rax+0x68]; ret`), and the code then reads [rax],
// so the game's block is another TLS slot (13 under the runner seen so far, not slot 0).
//
// We therefore never read gs:[0x58][0] ourselves. The load site next to the game's "TLS holder"
// pattern is classified once at startup, and the block of the current thread is obtained through
// that same site on every use (it is per thread).
namespace script_tls {

enum class Form {
    Unknown,  // neither form: script_call is unavailable
    Direct,   // 65 48 8B 04 25 58 00 00 00: the unpatched load
    Stub,     // E8 rel32 0F 1F 40 00: the runner's call to its per-register stub
};

inline constexpr std::size_t kSiteBytes = 9;

struct Site {
    Form form{Form::Unknown};
    std::uintptr_t stub{};                 // call target, for Form::Stub
    std::uint8_t bytes[kSiteBytes]{};      // as found, for the log
};

// `bytes` are the kSiteBytes at `address`, the load into rax that precedes `mov rax, [rax]`.
inline Site classify(const std::uint8_t* bytes, std::uintptr_t address) noexcept {
    static constexpr std::uint8_t kDirect[kSiteBytes] = {0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00};
    Site site;
    std::memcpy(site.bytes, bytes, kSiteBytes);
    if (std::memcmp(bytes, kDirect, kSiteBytes) == 0) {
        site.form = Form::Direct;
    } else if (bytes[0] == 0xE8 && bytes[5] == 0x0F && bytes[6] == 0x1F && bytes[7] == 0x40 && bytes[8] == 0x00) {
        std::int32_t rel = 0;
        std::memcpy(&rel, bytes + 1, sizeof(rel));
        site.stub = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(address + 5) + rel);
        site.form = Form::Stub;
    }
    return site;
}

// The game's TLS block for the CURRENT thread, or 0. `read_gs58` returns gs:[0x58] (used for the
// direct form only). The stub is called as `void*(*)()` like the code it replaced: it takes no
// arguments and returns in rax. A fault gives 0.
inline std::uintptr_t block(const Site& site, std::uintptr_t (*read_gs58)()) noexcept {
    std::uintptr_t result = 0;
    fault_guard::guarded([&] {
        std::uintptr_t base = 0;
        if (site.form == Form::Direct) {
            if (read_gs58) base = read_gs58();
        } else if (site.form == Form::Stub && site.stub) {
            base = reinterpret_cast<std::uintptr_t (*)()>(site.stub)();
        } else {
            return;
        }
        if (base) result = *reinterpret_cast<const volatile std::uintptr_t*>(base);
    });
    return result;
}

}  // namespace script_tls
