#pragma once

#include "script_context.hpp"
#include "script_heap.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

// Tool unlocks (Progress page, "Tools"): gives the player's character the slim jim, the key cloner or the
// snap gun before the story hands them out, and shows which of them the character already has. Spec and
// evidence: re-kit/reports/snap-gun-early-unlock.md and car-tools-early-unlock.md, "Result" sections.
//
// The game keeps each tool as an item in the player's tools component, 08d17348:T8361 (type hash
// 0x4937F08DD64A43A0). Field +0 of that component refers to a per-entity object S (T422, or its subclass
// T14017); many T8361 exist (one per entity, prototypes, stale copies the GC has not freed yet). S's handle
// is the game's own entity handle, made by native 0x5C09919CEC2DCB5D(ped), NOT the ped GUID; the live S is
// the one the game's entity registry holds for that handle. The shared program's functions are called with
// script_call:
//   f_19ddd9(component, tool)   has-tool, returns a bool
//   f_5ca918(0, S)              the game's restore routine; with the tool's unlock "earned" it issues the
//                               tool's award request
//   f_79dee8(M, request, 1, awards, 0, 0, 3, 0, 0, 0)   the award itself, on S's request manager M
//
// Everything in this header is pure logic over a MemoryReader (tests/tool_unlocks.cpp). VM field +N is at
// object + 8 + N.
namespace tool_unlocks {

inline constexpr std::uint32_t kSharedProgramHash = 0x08D17348u;
inline constexpr std::uint64_t kComponentTypeHash = 0x4937F08DD64A43A0ull;       // T8361
inline constexpr std::uint64_t kEntityTypeHash = 0x038FA463B2307109ull;          // T422
inline constexpr std::uint64_t kEntitySubTypeHash = 0x7B3115A08EE7C802ull;       // T14017

// The programs that select the main story context, as for the game's cheats.
inline constexpr std::uint32_t kCheatsProgramHash = 0xC3607FD5u;
inline constexpr std::uint32_t kGamemodesProgramHash = 0x17CA1D94u;

// The game's entity registry: T22179 (subclass T12325) holds a dictionary at VM +112 mapping the i32 entity
// handle to S. The game derives the handle from an entity with native 0x5C09919CEC2DCB5D(entity) and reads
// the dictionary with f_44e238(dictionary, handle), which returns S or null and changes nothing.
inline constexpr std::uint64_t kRegistryTypeHash = 0xC1DE79A91C5261C8ull;        // T22179
inline constexpr std::uint64_t kRegistrySubTypeHash = 0x6C56DD94BBB86EB9ull;     // T12325
inline constexpr std::uint64_t kEntityToHandleNative = 0x5C09919CEC2DCB5Dull;
inline constexpr std::uint32_t kRegistryGetFunction = 0x44E238u;
inline constexpr std::uintptr_t kRegistryDictionary = 8 + 112;  // ref: T21728

inline constexpr std::uint32_t kHasToolFunction = 0x19DDD9u;
// The restore routine: f_5ca918(this, entity), `this` is unused. Its block 10 asks the tool's unlock
// (native 0x49FBF18A3B499F38) and, when earned and the tool is not held, issues the award request.
inline constexpr std::uint32_t kRestoreFunction = 0x5CA918u;

// The request manager the game's award calls go through: entity.s59 is S+40 (VM field), a T11073.
// f_79dee8(M, request, notify, category, 0, 0, 3, 0, 0, 0) is its slot 37 (10 cells with `this`).
inline constexpr std::uint32_t kAwardFunction = 0x79DEE8u;
inline constexpr std::uint64_t kRequestManagerTypeHash = 0x6178C7A6516D3812ull;
inline constexpr std::uint32_t kAwardsSourceHash = 0x43B7248Bu;  // joaat("awards")

inline constexpr std::uintptr_t kFieldBase = 8;
inline constexpr std::uintptr_t kComponentEntity = kFieldBase + 0;   // ref: S
inline constexpr std::uintptr_t kEntityHandle = kFieldBase + 0;      // i32: the entity's handle
inline constexpr std::uintptr_t kEntityHost = kFieldBase + 24;       // ref: component host
inline constexpr std::uintptr_t kEntityRequests = kFieldBase + 40;   // ref: request manager (T11073)

inline constexpr std::uint64_t kHeaderMask = 0x00FFFFFFFFFFFFFFull;
inline constexpr std::uintptr_t kTypeRecordHash = 0x10;

// Script integer arguments are 64-bit slots filled the way the VM's push.i32 does: sign-extended.
[[nodiscard]] constexpr std::uint64_t script_int(std::uint32_t value) noexcept {
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(value)));
}

enum class Verdict : std::uint8_t {
    Accepted,        // a tools component of an entity with a host and a request manager
    Unreadable,      // a read failed
    NoEntity,        // field +0 is null: a prototype
    BadEntity,       // S is not an aligned pointer, or its header does not name a type record
    WrongEntityType, // S is neither T422 nor T14017
    NoHost,          // S +24 is null
    NoRequests,      // S +40 is null
};

struct Inspection {
    Verdict verdict{Verdict::Unreadable};
    std::uintptr_t entity{};        // S, when it was read
    std::int32_t handle{};          // S's entity handle, when the verdict is Accepted
    std::uint64_t entity_type{};    // S's type hash, when it was read
};

// Looks at one candidate tools component. No allocation and no logging: also used inside script_call's
// argument callback. Never claims a match on a failed read.
[[nodiscard]] inline Inspection inspect(const script_context::MemoryReader& reader, std::uintptr_t component) noexcept {
    using script_context::read_value;
    Inspection out;
    std::uintptr_t entity{};
    if ((component & 7u) != 0 || !read_value(reader, component + kComponentEntity, entity)) return out;
    if (entity == 0) { out.verdict = Verdict::NoEntity; return out; }
    out.entity = entity;
    std::uint64_t header{};
    if ((entity & 7u) != 0 || entity < 0x10000 || !read_value(reader, entity, header)) {
        out.verdict = Verdict::BadEntity;
        return out;
    }
    const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
    if (record < 0x10000 || (record & 7u) != 0 || (record >> 47) != 0) {
        out.verdict = Verdict::BadEntity;
        return out;
    }
    if (!read_value(reader, record + kTypeRecordHash, out.entity_type)) return out;
    if (out.entity_type != kEntityTypeHash && out.entity_type != kEntitySubTypeHash) {
        out.verdict = Verdict::WrongEntityType;
        return out;
    }
    std::uintptr_t host{}, requests{};
    std::int32_t handle{};
    if (!read_value(reader, entity + kEntityHost, host) || !read_value(reader, entity + kEntityRequests, requests) ||
        !read_value(reader, entity + kEntityHandle, handle))
        return out;
    if (host == 0) { out.verdict = Verdict::NoHost; return out; }
    if (requests == 0) { out.verdict = Verdict::NoRequests; return out; }
    out.verdict = Verdict::Accepted;
    out.handle = handle;
    return out;
}

// The request manager of entity S: S+40 must be an object whose type is T11073 and whose owner (VM +0)
// is S. No allocation, no logging (used inside script_call's argument callback). False on any failed read.
[[nodiscard]] inline bool request_manager_of(const script_context::MemoryReader& reader, std::uintptr_t entity,
                                             std::uintptr_t& manager) noexcept {
    using script_context::read_value;
    manager = 0;
    std::uintptr_t m{};
    std::uint64_t header{}, type{};
    std::uintptr_t owner{};
    if ((entity & 7u) != 0 || !read_value(reader, entity + kEntityRequests, m) || m < 0x10000 || (m & 7u) != 0 ||
        (m >> 47) != 0 || !read_value(reader, m, header))
        return false;
    const auto record = static_cast<std::uintptr_t>(header & kHeaderMask);
    if (record < 0x10000 || (record & 7u) != 0 || (record >> 47) != 0 ||
        !read_value(reader, record + kTypeRecordHash, type) || type != kRequestManagerTypeHash ||
        !read_value(reader, m + kFieldBase, owner) || owner != entity)
        return false;
    manager = m;
    return true;
}

// The entity handle S holds (+0). It is NOT the player ped's GUID: the game makes it with native
// 0x5C09919CEC2DCB5D(entity) and keys its per-entity registry with it. Values seen in game are 0xC0000002
// and 0xC0000003. 0 and -1 are "no handle" (the game's own test is handle + 1 < 2) and never match.
[[nodiscard]] constexpr bool valid_handle(std::int32_t handle) noexcept {
    return static_cast<std::uint32_t>(handle) + 1u >= 2u;
}

[[nodiscard]] constexpr bool is_player(const Inspection& inspection, std::int32_t player_handle) noexcept {
    return inspection.verdict == Verdict::Accepted && valid_handle(player_handle) && inspection.handle == player_handle;
}

// A bounded set of addresses (the heap scan can return one object twice, and stale copies of an object).
template <std::size_t N>
struct AddressSet {
    std::uintptr_t items[N]{};
    std::size_t count{};
    constexpr bool contains(std::uintptr_t address) const noexcept {
        for (std::size_t i = 0; i < count; ++i)
            if (items[i] == address) return true;
        return false;
    }
    // True when the address is new and stored.
    constexpr bool insert(std::uintptr_t address) noexcept {
        if (contains(address) || count >= N) return false;
        items[count++] = address;
        return true;
    }
    constexpr bool full() const noexcept { return count >= N; }
};

// The candidate tools components for one handle, de-duplicated by component address.
struct Candidate {
    std::uintptr_t component{};
    std::uintptr_t entity{};  // S, as read from the component
};

struct CandidateSet {
    static constexpr std::size_t kCapacity = 16;
    Candidate items[kCapacity]{};
    std::size_t count{};
    std::size_t duplicates{};  // the same component met again
    std::size_t dropped{};     // distinct components that did not fit

    constexpr void add(std::uintptr_t component, std::uintptr_t entity) noexcept {
        for (std::size_t i = 0; i < count; ++i)
            if (items[i].component == component) { ++duplicates; return; }
        if (count >= kCapacity) { ++dropped; return; }
        items[count++] = {component, entity};
    }
};

// One entity registry (T22179 dictionary at +112, handle -> S) met on the heap and what it answered for
// the player's handle: its S, or 0 for "no entry" / not answered. Several registries exist at once (one
// per script instance that installed the entity services); the lowest address is the long-lived one.
struct RegistryEntry {
    std::uintptr_t registry{};
    std::uint64_t type{};
    std::uintptr_t entity{};
};

struct RegistryList {
    static constexpr std::size_t kCapacity = 8;
    RegistryEntry items[kCapacity]{};
    std::size_t count{};
    std::size_t asked{};      // registries a lookup was made on
    std::size_t answered{};   // lookups that finished with a usable answer
    constexpr void add(const RegistryEntry& entry) noexcept {
        if (count < kCapacity) items[count++] = entry;
    }
};

// How the candidates relate to the registries.
enum class Basis : std::uint8_t {
    NoCandidate,   // nothing on the heap has the player's handle
    Registered,    // at least one candidate is held by a registry; the target is the one the lowest registry holds
    NotRegistered, // registries answered, but none holds a candidate
    Unique,        // no registry answered and there is one candidate
    Ambiguous,     // no registry answered and several candidates
};

struct Selection {
    Basis basis{Basis::NoCandidate};
    std::size_t target{};                       // index of the target candidate (Registered, Unique)
    bool held[CandidateSet::kCapacity]{};       // candidate is the entity some registry holds
    std::size_t held_count{};
};

// Target rule: among the registries that hold a candidate, the one at the lowest address (the GC slides
// objects without reordering them, so that is the earliest allocated, the longest-lived one).
[[nodiscard]] constexpr Selection select(const CandidateSet& set, const RegistryList& registries) noexcept {
    Selection out;
    if (set.count == 0) return out;
    const RegistryEntry* best = nullptr;
    std::size_t best_index = 0;
    for (std::size_t r = 0; r < registries.count; ++r) {
        const auto& entry = registries.items[r];
        if (entry.entity == 0) continue;
        for (std::size_t i = 0; i < set.count; ++i) {
            if (set.items[i].entity != entry.entity) continue;
            if (!out.held[i]) { out.held[i] = true; ++out.held_count; }
            if (!best || entry.registry < best->registry) { best = &entry; best_index = i; }
        }
    }
    if (best) {
        out.basis = Basis::Registered;
        out.target = best_index;
        return out;
    }
    if (registries.answered > 0) { out.basis = Basis::NotRegistered; return out; }
    if (set.count == 1 && set.dropped == 0) { out.basis = Basis::Unique; out.target = 0; return out; }
    out.basis = Basis::Ambiguous;
    return out;
}

// Nothing is asked or given unless a registry holds a candidate.
[[nodiscard]] constexpr bool may_give(Basis basis) noexcept { return basis == Basis::Registered; }

[[nodiscard]] constexpr const char* describe(Basis basis) noexcept {
    switch (basis) {
    case Basis::NoCandidate: return "no component has the player's handle";
    case Basis::Registered: return "registered";
    case Basis::NotRegistered: return "registries hold none of the candidates";
    case Basis::Unique: return "no registry answer, one candidate";
    case Basis::Ambiguous: return "no registry answer, several candidates";
    }
    return "?";
}

// What the game answered to "has the player this tool". The result slot of a script bool is 0 or 1;
// anything else, or a call that did not finish, is not an answer.
enum class Owned : std::uint8_t { Unknown, No, Yes };

[[nodiscard]] constexpr Owned decode_owned(bool finished, std::uint64_t slot) noexcept {
    if (!finished) return Owned::Unknown;
    if (slot == 0) return Owned::No;
    if (slot == 1) return Owned::Yes;
    return Owned::Unknown;
}

[[nodiscard]] constexpr const char* describe(Owned owned) noexcept {
    return owned == Owned::Yes ? "yes" : owned == Owned::No ? "no" : "unknown";
}

// The answers of several candidates that cannot be told apart: the common answer, or Unknown when they
// differ or one is unknown.
[[nodiscard]] constexpr Owned agree(Owned a, Owned b) noexcept { return a == b ? a : Owned::Unknown; }

// The answer for the player from every candidate's has-tool result (`owned[i]` for candidate i, `n` of
// them). Registry-held candidates decide and must agree; candidates no registry holds are never asked and
// never veto. A lone candidate with no registry answer counts. Otherwise unknown.
[[nodiscard]] constexpr Owned combine(const Selection& selection, const Owned* owned, std::size_t n) noexcept {
    if (selection.basis == Basis::Unique) return n >= 1 ? owned[0] : Owned::Unknown;
    if (selection.basis != Basis::Registered) return Owned::Unknown;
    bool first = true;
    Owned all = Owned::Unknown;
    for (std::size_t i = 0; i < n && i < CandidateSet::kCapacity; ++i) {
        if (!selection.held[i]) continue;
        all = first ? owned[i] : agree(all, owned[i]);
        first = false;
    }
    return all;
}

// The tools that can be given, in menu order. `item` is what has-tool asks about. `unlock` is the gate of
// the game's restore routine f_5ca918 (0: none; the slim jim is given by its award request directly).
enum class Tool : std::uint8_t { SlimJim, KeyCloner, SnapGun };
inline constexpr std::size_t kToolCount = 3;
enum class Route : std::uint8_t {
    Restore,  // f_5ca918(0, S) with the tool's unlock forced to "earned" for the call
    Award,    // f_79dee8(M, request, 1, awards, 0, 0, 3, 0, 0, 0) on the entity's request manager
};
struct ToolInfo {
    const char* name;
    std::uint32_t item;
    std::uint32_t unlock;
    std::uint32_t request;
    Route route;
    bool needs_entry;  // the unlock must be registered in the save's unlock table, else the hook is never reached
};
inline constexpr ToolInfo kTools[kToolCount] = {
    {"slim jim", 0xB1A3C751u, 0u, 0xAFDBDC44u, Route::Award, false},
    {"key cloner", 0x80718941u, 0x80718941u, 0xD066F6C4u, Route::Restore, true},
    {"snap gun", 0xEE916660u, 0xEE916660u, 0x9237B0AAu, Route::Restore, false},
};
[[nodiscard]] constexpr const ToolInfo& info(Tool tool) noexcept { return kTools[static_cast<std::size_t>(tool)]; }

// After the call the check is repeated once a second for a few seconds, because the game processes the
// request later. `done` is the number of polls made including this one.
enum class PollStep : std::uint8_t { Continue, Added, NotAdded, GiveUp };
inline constexpr int kPollCount = 5;
[[nodiscard]] constexpr PollStep poll_step(int done, Owned now) noexcept {
    if (now == Owned::Yes) return PollStep::Added;
    if (done < kPollCount) return PollStep::Continue;
    return now == Owned::No ? PollStep::NotAdded : PollStep::GiveUp;
}

enum class GiveStep : std::uint8_t {
    Stop,           // the answer is unknown: nothing is added on a guess
    AlreadyOwned,
    Add,
};

[[nodiscard]] constexpr GiveStep decide_give(Owned before) noexcept {
    return before == Owned::Yes ? GiveStep::AlreadyOwned : before == Owned::No ? GiveStep::Add : GiveStep::Stop;
}

// What the menu shows for one tool. `Give` is the trainer's own action state for the tool.
enum class Give : std::uint8_t { Idle, Running, Added, Failed };
enum class Display : std::uint8_t { Unavailable, NotOwned, Owned, Checking, Added, Failed };

[[nodiscard]] constexpr Display display(Owned owned, Give give) noexcept {
    if (give == Give::Running) return Display::Checking;
    if (owned == Owned::Unknown) return Display::Unavailable;
    if (owned == Owned::Yes) return give == Give::Added ? Display::Added : Display::Owned;
    return give == Give::Failed ? Display::Failed : Display::NotOwned;
}

// Only a tool the character does not have can be given (also after a failed try).
[[nodiscard]] constexpr bool can_give(Display shown) noexcept {
    return shown == Display::NotOwned || shown == Display::Failed;
}

// The status check runs only while the Progress page keeps asking (the page calls status() every frame it
// is drawn), at most every kStatusIntervalMs. A time of 0 means "never".
inline constexpr std::uint64_t kStatusIntervalMs = 2000;
inline constexpr std::uint64_t kStatusWantedMs = 3000;
[[nodiscard]] constexpr bool status_poll_due(std::uint64_t now, std::uint64_t last_asked, std::uint64_t last_polled) noexcept {
    if (last_asked == 0 || now - last_asked >= kStatusWantedMs) return false;
    return last_polled == 0 || now - last_polled >= kStatusIntervalMs;
}

// Menu thread. The cached answer and action state of a tool, for the page. Reading them tells the game
// script thread (tick) that the page is open, so it refreshes the answers; a page that is not drawn costs
// nothing.
[[nodiscard]] Display status(Tool tool) noexcept;
// True while any give is queued or running (the buttons wait for it).
[[nodiscard]] bool busy() noexcept;
// True when the script call, the heap scan and the player Natives are all there.
[[nodiscard]] bool available() noexcept;
// Menu thread: asks the game script thread to give the tool. False when it was not accepted (not available,
// another give in progress).
bool request_give(Tool tool);

// The player's component of another type whose VM +0 is the entity object S, as the tools component's is
// (cash_deposit's wallet). Found and proven the same way: the player's handle, then the entity registry.
struct PlayerComponent {
    script_heap::Found at;
    std::uintptr_t entity{};
    std::int32_t handle{};
    std::uintptr_t context{};  // the main story context to call in
};
// Game script thread, outside the VM lock: allocates and scans the heap. `why` says what stopped it.
[[nodiscard]] bool find_player_component(std::uint64_t type_hash, PlayerComponent& out, std::string& why);
// For script_call's argument callback: null while the component is where it was found and still has the same
// entity, else the reason to refuse (a literal). No allocation, no logging.
[[nodiscard]] const char* component_refusal(const PlayerComponent& component) noexcept;

// Game script thread only, from game_features::tick: the status check, a queued give and its polling.
void tick() noexcept;
void shutdown() noexcept;

}  // namespace tool_unlocks
