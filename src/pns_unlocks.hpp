#pragma once

#include "i18n.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// Pay 'n' Spray unlocks (Progress page, "Pay 'n' Spray"): two one-time buttons that give the save what the
// story unlocks at Pay 'n' Spray shops, in the game's order. Spec and evidence:
// re-kit/reports/spray-and-pay-tracker-unlock.md ("Earn path decode" and "Result").
//
// Each stage is an entry of the game's unlock registry (manager M = *(void**)(base + 0x0A922F90), entry =
// one flags byte; "set" means both 0x02 and 0x04 are set):
//   0xC5148B35 registration (the Register row), 0x9DEA54FB selling, 0x9E77F306 standard tracker,
//   0x74113C00 advanced tracker.
// "Unlock registration and selling" sets the first three, "Unlock advanced trackers" all four. Each flag is
// set by the game's own earn function
//   void Unlock_Earn(void* M, const EarnRecord* rec, std::uint32_t ctx)   at base + 0x0093E830
// called once, with rec = {hash, (old & 0x18) | 0x06, 0x06} and ctx 0, which writes (old & 1) | newFlags,
// inside script_call::invoke_scope in the main story context. The game saves it with the save.
//
// Everything that touches game memory runs on the game script thread, from tick(); the menu only reads the
// cached state and queues a request. Log prefix "PNS:". The pure logic below is tested in
// tests/pns_unlocks.cpp.
namespace pns_unlocks {

inline constexpr std::uint32_t kHashRegistration = 0xC5148B35u;  // Register row
inline constexpr std::uint32_t kHashSelling = 0x9DEA54FBu;       // unlock_paynspray_sell_vehicles
inline constexpr std::uint32_t kHashStandard = 0x9E77F306u;      // standard tracker
inline constexpr std::uint32_t kHashAdvanced = 0x74113C00u;      // advanced tracker
inline constexpr std::size_t kHashCount = 4;
inline constexpr std::uint32_t kHashes[kHashCount] = {kHashRegistration, kHashSelling, kHashStandard, kHashAdvanced};

// Index of `hash` in kHashes, or kHashCount when it is not one of ours.
[[nodiscard]] constexpr std::size_t hash_index(std::uint32_t hash) noexcept {
    for (std::size_t i = 0; i < kHashCount; ++i)
        if (kHashes[i] == hash) return i;
    return kHashCount;
}

// Build 1.0.2.1 RVAs (relative to the game image base).
inline constexpr std::uintptr_t kUnlockManagerGlobalRva = 0x0A922F90;
inline constexpr std::uintptr_t kEarnRva = 0x0093E830;
inline constexpr std::uintptr_t kRestrictedByteRva = 0x07453DBE;

// First 16 bytes of Unlock_Earn in the retail exe (SHA-256 E95020B2...D5A08993), read offline:
//   56 push rsi; 57 push rdi; 55 push rbp; 53 push rbx; 48 83 EC 28 sub rsp,28h; 44 89 C3 mov ebx,r8d;
//   48 89 D7 mov rdi,rdx; 48 89 (CE) mov rsi,rcx
inline constexpr std::size_t kPrologueSize = 16;
inline constexpr std::uint8_t kEarnPrologue[kPrologueSize] = {
    0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7, 0x48, 0x89,
};

// Unlock flag bits.
inline constexpr std::uint8_t kFlagNew = 0x01;
inline constexpr std::uint8_t kFlagUnlocked = 0x02;
inline constexpr std::uint8_t kFlagVisible = 0x04;
inline constexpr std::uint8_t kFlagPurchasable = 0x08;
inline constexpr std::uint8_t kFlagUnknown10 = 0x10;
inline constexpr std::uint8_t kFlagNotSaved = 0x80;
inline constexpr std::uint8_t kFlagsWanted = kFlagUnlocked | kFlagVisible;            // 0x06
inline constexpr std::uint8_t kFlagsKept = kFlagPurchasable | kFlagUnknown10;         // 0x18

// Restricted-mode byte: bit 0x04 set makes Earn ignore all but three whitelisted hashes.
inline constexpr std::uint8_t kRestrictedBit = 0x04;
// M+0x48 bit 0: "suppress", set by the game while it loads or rebuilds the registry. Earn overwrites
// this bit and clears it on return, so a call while it is set would clear the game's own flag.
inline constexpr std::uintptr_t kModeOffset = 0x48;
inline constexpr std::uint32_t kModeSuppressBit = 0x01;

struct EarnRecord {
    std::uint32_t hash;
    std::uint32_t new_flags;     // low byte used
    std::uint32_t changed_mask;
};
static_assert(sizeof(EarnRecord) == 12, "Unlock_Earn reads a 12-byte record");
static_assert(offsetof(EarnRecord, new_flags) == 4 && offsetof(EarnRecord, changed_mask) == 8);

[[nodiscard]] constexpr bool fully_unlocked(std::uint8_t flags) noexcept {
    return (flags & kFlagsWanted) == kFlagsWanted;
}

// newFlags for the record: keep PURCHASABLE and 0x10, add UNLOCKED and VISIBLE. NEW is kept by Earn
// itself; 0x80 ("not saved") is dropped so the grant is saved.
[[nodiscard]] constexpr std::uint32_t earn_new_flags(std::uint8_t old_flags) noexcept {
    return static_cast<std::uint32_t>((old_flags & kFlagsKept) | kFlagsWanted);
}
[[nodiscard]] constexpr EarnRecord make_record(std::uint32_t hash, std::uint8_t old_flags) noexcept {
    return EarnRecord{hash, earn_new_flags(old_flags), kFlagsWanted};
}
// What Earn writes: (old & 1) | (newFlags & 0xFF).
[[nodiscard]] constexpr std::uint8_t expected_after(std::uint8_t old_flags) noexcept {
    return static_cast<std::uint8_t>((old_flags & kFlagNew) | (earn_new_flags(old_flags) & 0xFFu));
}
// Success is judged only by the re-read flags.
[[nodiscard]] constexpr bool earn_succeeded(std::uint8_t flags_after) noexcept { return fully_unlocked(flags_after); }

// The state of one entry as read from the table.
struct EntryView {
    bool table_readable{};
    bool registered{};
    bool flags_readable{};
    std::uint8_t flags{};
};

enum class Decision : std::uint8_t {
    Proceed,
    TableUnreadable,
    NotRegistered,         // never let Earn create an entry
    FlagsUnreadable,
    RestrictedUnreadable,
    Restricted,            // bit 0x04 of the restricted byte is set: Earn would silently ignore the hash
    ModeUnreadable,
    ModeSuppressed,        // the game is loading/rebuilding the registry right now
    AlreadyUnlocked,
};

// Checks in order: table, registered, flags, restricted byte, the manager's suppress bit, then "already
// unlocked".
[[nodiscard]] constexpr Decision decide_unlock(const EntryView& entry, bool restricted_readable,
                                               std::uint8_t restricted, bool mode_readable,
                                               std::uint32_t mode) noexcept {
    if (!entry.table_readable) return Decision::TableUnreadable;
    if (!entry.registered) return Decision::NotRegistered;
    if (!entry.flags_readable) return Decision::FlagsUnreadable;
    if (!restricted_readable) return Decision::RestrictedUnreadable;
    if ((restricted & kRestrictedBit) != 0) return Decision::Restricted;
    if (!mode_readable) return Decision::ModeUnreadable;
    if ((mode & kModeSuppressBit) != 0) return Decision::ModeSuppressed;
    if (fully_unlocked(entry.flags)) return Decision::AlreadyUnlocked;
    return Decision::Proceed;
}

[[nodiscard]] constexpr const char* describe(Decision decision) noexcept {
    switch (decision) {
    case Decision::Proceed: return "proceed";
    case Decision::TableUnreadable: return "the unlock table could not be read";
    case Decision::NotRegistered: return "the hash is not registered in this save's unlock table (Earn would create an entry; refused)";
    case Decision::FlagsUnreadable: return "the entry's flags byte could not be read";
    case Decision::RestrictedUnreadable: return "the restricted-mode byte could not be read";
    case Decision::Restricted: return "restricted mode is on (bit 0x04): Earn would ignore the hash";
    case Decision::ModeUnreadable: return "the manager's mode bits (M+0x48) could not be read";
    case Decision::ModeSuppressed: return "the manager's suppress bit (M+0x48 bit 0) is set: the game is loading the registry";
    case Decision::AlreadyUnlocked: return "already unlocked";
    }
    return "?";
}

// The Earn target must lie inside the image's .text with room for the prologue.
[[nodiscard]] constexpr bool earn_in_text(std::uintptr_t address, std::uintptr_t text_start,
                                          std::uintptr_t text_end) noexcept {
    return text_start != 0 && text_end > text_start && address >= text_start && address <= text_end &&
           text_end - address >= kPrologueSize;
}
[[nodiscard]] inline bool prologue_matches(const std::uint8_t (&bytes)[kPrologueSize]) noexcept {
    return std::memcmp(bytes, kEarnPrologue, kPrologueSize) == 0;
}

// The cached state of one hash, as the last status read saw it.
enum class HashState : std::uint8_t { NotRead, TableUnreadable, NotRegistered, Flags };
struct HashStatus {
    HashState state{HashState::NotRead};
    bool flags_readable{};
    std::uint8_t flags{};
    friend constexpr bool operator==(const HashStatus&, const HashStatus&) = default;
};
[[nodiscard]] constexpr HashStatus to_status(const EntryView& view) noexcept {
    HashStatus out;
    if (!view.table_readable) { out.state = HashState::TableUnreadable; return out; }
    if (!view.registered) { out.state = HashState::NotRegistered; return out; }
    out.state = HashState::Flags;
    out.flags_readable = view.flags_readable;
    out.flags = view.flags;
    return out;
}

// The two buttons follow the game's progression. Hashes are processed in this order.
enum class Group : std::uint8_t {
    RegistrationAndSelling,   // registration, selling, standard tracker
    AdvancedTrackers,         // the same three, then the advanced tracker
};
inline constexpr std::size_t kGroupCount = 2;
struct GroupList {
    std::size_t count{};
    std::uint32_t hashes[kHashCount]{};
};
[[nodiscard]] constexpr GroupList group_list(Group group) noexcept {
    GroupList out;
    out.hashes[0] = kHashRegistration;
    out.hashes[1] = kHashSelling;
    out.hashes[2] = kHashStandard;
    out.count = 3;
    if (group == Group::AdvancedTrackers) out.hashes[out.count++] = kHashAdvanced;
    return out;
}
[[nodiscard]] constexpr const char* describe(Group group) noexcept {
    return group == Group::AdvancedTrackers ? "advanced trackers" : "registration and selling";
}

// What a row knows from the four cached entries: Unlocked only when every flag of its group is set,
// NotUnlocked when every flag of its group was read and one is not set, else Unknown (not read yet, the
// table or a flags byte could not be read, or an entry is not registered in this save: a job would refuse).
enum class RowState : std::uint8_t { Unknown, NotUnlocked, Unlocked };
[[nodiscard]] constexpr RowState row_state(const HashStatus (&hashes)[kHashCount], Group group) noexcept {
    const GroupList list = group_list(group);
    bool all = true;
    for (std::size_t i = 0; i < list.count; ++i) {
        const std::size_t index = hash_index(list.hashes[i]);
        if (index >= kHashCount) return RowState::Unknown;
        const HashStatus& hash = hashes[index];
        if (hash.state != HashState::Flags || !hash.flags_readable) return RowState::Unknown;
        if (!fully_unlocked(hash.flags)) all = false;
    }
    return all ? RowState::Unlocked : RowState::NotUnlocked;
}

// What one single-hash unlock ended in.
enum class Step : std::uint8_t { Unlocked, AlreadyUnlocked, Refused, NotChanged, Faulted };

struct GroupProgress {
    std::size_t newly{};
    std::size_t already{};
    bool stopped{};
    Step stop_step{Step::Unlocked};
    std::uint32_t stop_hash{};
    std::string reason;     // filled by the caller on a stop
};
// Records a step; returns true when the group goes on with the next hash (already set flags are skipped,
// the first failure stops the group).
constexpr bool apply_step(GroupProgress& progress, std::uint32_t hash, Step step) {
    switch (step) {
    case Step::Unlocked: ++progress.newly; return true;
    case Step::AlreadyUnlocked: ++progress.already; return true;
    default:
        progress.stopped = true;
        progress.stop_step = step;
        progress.stop_hash = hash;
        return false;
    }
}
[[nodiscard]] constexpr const char* describe(Step step) noexcept {
    switch (step) {
    case Step::Unlocked: return "unlocked";
    case Step::AlreadyUnlocked: return "already unlocked";
    case Step::Refused: return "refused";
    case Step::NotChanged: return "not changed";
    case Step::Faulted: return "faulted";
    }
    return "?";
}

// What a whole group job ended in.
enum class Outcome : std::uint8_t {
    Unlocked,        // at least one flag newly set, none failed
    AlreadyUnlocked, // every flag was already set
    NotChanged,      // Earn returned but the re-read does not show both bits
    Refused,         // a check failed before Earn was called
    Faulted,         // the scope body faulted; unlocks are off for the session
};
[[nodiscard]] constexpr Outcome group_outcome(const GroupProgress& progress) noexcept {
    if (progress.stopped) {
        switch (progress.stop_step) {
        case Step::Faulted: return Outcome::Faulted;
        case Step::NotChanged: return Outcome::NotChanged;
        default: return Outcome::Refused;
        }
    }
    return progress.newly > 0 ? Outcome::Unlocked : Outcome::AlreadyUnlocked;
}
[[nodiscard]] constexpr bool succeeded(Outcome outcome) noexcept {
    return outcome == Outcome::Unlocked || outcome == Outcome::AlreadyUnlocked;
}
// The menu footer line for a finished job.
[[nodiscard]] constexpr i18n::Text footer_text(Group group, Outcome outcome) noexcept {
    switch (outcome) {
    case Outcome::Unlocked:
        return group == Group::AdvancedTrackers ? i18n::Text::PnsAdvancedUnlocked : i18n::Text::PnsBasicUnlocked;
    case Outcome::AlreadyUnlocked: return i18n::Text::PnsAlreadyUnlocked;
    case Outcome::NotChanged: return i18n::Text::PnsNotChanged;
    case Outcome::Refused: return i18n::Text::PnsRefused;
    case Outcome::Faulted: return i18n::Text::PnsFaulted;
    }
    return i18n::Text::PnsRefused;
}
// One line for the log.
[[nodiscard]] inline std::string summarize(const GroupProgress& progress, std::size_t total) {
    char head[96];
    std::snprintf(head, sizeof(head), "%zu newly unlocked, %zu already unlocked (of %zu)", progress.newly,
                  progress.already, total);
    std::string out = head;
    if (progress.stopped) {
        char hash[16];
        std::snprintf(hash, sizeof(hash), "0x%08X", progress.stop_hash);
        out += std::string("; stopped at ") + hash + " (" + describe(progress.stop_step) + ")";
        if (!progress.reason.empty()) out += ": " + progress.reason;
    }
    return out;
}

// The trainer's own action state of a row, and what the row shows.
enum class Job : std::uint8_t { Idle, Running, Failed };
enum class Display : std::uint8_t { Unavailable, NotUnlocked, Unlocked, Checking, Failed };

[[nodiscard]] constexpr Display display(RowState row, Job job) noexcept {
    if (job == Job::Running) return Display::Checking;
    if (row == RowState::Unknown) return Display::Unavailable;
    if (row == RowState::Unlocked) return Display::Unlocked;
    return job == Job::Failed ? Display::Failed : Display::NotUnlocked;
}
// Only a row that is not unlocked can be unlocked (also after a failed try). An unlocked row's button is
// disabled, as an owned tool's is.
[[nodiscard]] constexpr bool can_unlock(Display shown) noexcept {
    return shown == Display::NotUnlocked || shown == Display::Failed;
}

// The four flags are re-read only while the Progress page keeps asking (the page calls status() every frame
// it is drawn), at most every kStatusIntervalMs. A time of 0 means "never".
inline constexpr std::uint64_t kStatusIntervalMs = 2000;
inline constexpr std::uint64_t kStatusWantedMs = 3000;
[[nodiscard]] constexpr bool status_poll_due(std::uint64_t now, std::uint64_t last_asked, std::uint64_t last_polled) noexcept {
    if (last_asked == 0 || now - last_asked >= kStatusWantedMs) return false;
    return last_polled == 0 || now - last_polled >= kStatusIntervalMs;
}

// Menu thread. What a row shows, from the cached flags and the row's action state. Reading it tells the
// game script thread (tick) that the page is open, so it refreshes the flags; a page that is not drawn
// costs nothing.
[[nodiscard]] Display status(Group group) noexcept;
// True while a job is queued or running (the buttons wait for it).
[[nodiscard]] bool busy() noexcept;
// False before the game is ready, when the script call or the unlock manager is missing, and for the rest
// of the session after a fault.
[[nodiscard]] bool available() noexcept;
// Menu thread: asks the game script thread to run the group's job. False when it was not accepted.
bool request_unlock(Group group);

// Game script thread only, from game_features::tick: a queued job and the status refresh.
void tick() noexcept;
void shutdown() noexcept;

}  // namespace pns_unlocks
