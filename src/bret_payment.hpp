#pragma once

#include "bret_script.hpp"
#include "cash_deposit.hpp"
#include "tool_unlocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

// Part of No Bret pickup cooldown (bret_pickup): Bret pays a few seconds after the photo of a large animal
// and the carcass disappears, without the player walking away. The game's script a4da4d5b does both itself
// when the animal leaves the area around the player (f_004aac); the trainer runs that function early, with
// the event the area would have sent. When Bret has a conversation with the player instead of texting, the
// script pays at its end but leaves the carcass, so the trainer only removes that.
//
// Any doubt means that nothing is done: the game then pays when the player walks away. Spec:
// re-kit/reports/bret-instant-pay.md. This header is pure logic (tests/bret_payment.cpp).
namespace bret_payment {

inline constexpr std::uint32_t kLeaveFunction = 0x4AACu;   // (main object, event by value: 4 cells)
inline constexpr std::uint32_t kRemoveFunction = 0x10DFu;  // bool (animals, GUID): takes it off the list
inline constexpr std::uint32_t kAreaEvent = 0x14384F01u;
// 08d17348, bool (wallet): the payment's own last test. Connects a wallet that was not used yet and sets kWalletReady.
inline constexpr std::uint32_t kPrepareWalletFunction = 0x7CA9E3u;

// Fields of the script's main object, next to those in bret_script.hpp.
inline constexpr std::uintptr_t kMainPlayer = 8 + 168;        // reference: the player object that is paid
inline constexpr std::uintptr_t kMainUnpaid = 8 + 632;        // i32: not 0 after a payment that found no wallet
inline constexpr std::uintptr_t kMainHandling = 8 + 680;      // GUID: the animal Bret's message is about
inline constexpr std::uintptr_t kMainTimer = 8 + 696;         // u32: waits for the next message
inline constexpr std::uintptr_t kMainConversation = 8 + 712;  // u32
inline constexpr std::uint32_t kPhotoFlag = 0x2;              // of +636: a photo is being handled

inline constexpr std::uint64_t kPlayerTypeHash = 0x7B3115A08EE7C802ull;  // 08d17348:T14017
inline constexpr std::uintptr_t kPlayerHost = 8 + 24;                    // reference: its components

// Those components: a dictionary from type to component, 08d17348:T5292, with entries {i32 hash (negative in a
// free slot), key at +8, component at +16}.
inline constexpr std::uint64_t kHostTypeHash = 0x2EE50BAC171564EFull;
inline constexpr std::uintptr_t kHostEntries = 8 + 8;  // reference: array
inline constexpr std::uintptr_t kHostUsed = 8 + 16;    // i32: slots used, freed ones included
inline constexpr std::uintptr_t kHostFree = 8 + 28;    // i32: freed slots
inline constexpr std::uint32_t kHostEntrySize = 0x18;
inline constexpr std::uintptr_t kHostEntryComponent = 16;
inline constexpr std::int32_t kMaxComponents = 256;  // 15 seen

// The character switch system, one object of the story script. The pick-up script only has a proxy for it
// (T34+160, 08d17348:T21387) that asks it over a message channel, so it is found by its type.
inline constexpr std::uint32_t kSwitchProgramHash = 0x0E8E47D1u;
inline constexpr std::uint64_t kSwitchTypeHash = 0xFBFF60E658E75568ull;  // 0e8e47d1:T6852
inline constexpr std::uintptr_t kSwitchActive = 8 + 16;    // reference: the switch in progress
inline constexpr std::uintptr_t kSwitchRequest = 8 + 24;   // reference: a requested switch; its i32 +0: 0 = idle
inline constexpr std::uintptr_t kSwitchCount = 8 + 172;    // i32: above 0 also counts as switching for the game

inline constexpr std::uint64_t kAnimalsTypeHash = 0x4FCF45EBB41C98D6ull;  // a4da4d5b:T20, a dictionary
inline constexpr std::uintptr_t kAnimalsEntries = 8 + 8;                  // reference: array
inline constexpr std::uintptr_t kArrayLength = 0x08, kArrayElementSize = 0x10, kArrayData = 0x28;
inline constexpr std::uint32_t kEntrySize = 0x20;
inline constexpr std::uintptr_t kEntryGuid = 8, kEntryInfo = 24;  // +0: i32, negative in a free slot
inline constexpr std::uint64_t kInfoTypeHash = 0xA2D8E9F23A06ACF1ull;  // a4da4d5b:T38
inline constexpr std::uintptr_t kInfoFlags = 8 + 12;
inline constexpr std::uint32_t kPhotographed = 0x2, kPaid = 0x4;
inline constexpr std::size_t kMaxAnimals = 5;  // the script tracks no more
inline constexpr std::int32_t kMaxSlots = 64;

inline constexpr std::uintptr_t kWalletReady = 8 + 8;  // u8 of 08d17348:T21417

inline constexpr std::uint64_t kPollMs = 500;
inline constexpr std::uint64_t kReadTextMs = 5000;   // after the photo: time to read Bret's text
inline constexpr std::uint64_t kGiveUpMs = 120000;   // of waiting, without the conversation
inline constexpr std::uint64_t kStableMs = 2000;     // the same player, and the script running, for this long
inline constexpr std::uint64_t kPayConfirmMs = 5000;
inline constexpr std::uint64_t kFirstBalanceMs = 1000;  // after the call; the money took about 2 s in the game
inline constexpr std::uint64_t kCarcassConfirmMs = 2000;
inline constexpr int kReadyPolls = 2;
inline constexpr int kMaxAttempts = 5;  // payments or removals that could not start; each may scan the heap
// No known Native says that an animal is being handled, so the player has to stand clear of the whole carcass
// (the model's farthest point plus kClearance) and the carcass has to lie still.
inline constexpr float kClearance = 1.5f;
inline constexpr float kUnknownReach = 3.0f;  // a model whose size can't be read
inline constexpr float kMaxMovement = 0.5f;  // between two polls

struct Guid {
    std::uint64_t low{};
    std::uint64_t high{};
    [[nodiscard]] constexpr bool operator==(const Guid&) const noexcept = default;
};

struct Animal {
    Guid guid;
    std::uint32_t flags{};
    [[nodiscard]] constexpr bool photographed() const noexcept { return (flags & kPhotographed) != 0; }
    [[nodiscard]] constexpr bool paid() const noexcept { return (flags & kPaid) != 0; }
};

// What the payment needs from the script's main object, read in one go.
struct Snapshot {
    std::uint32_t flags{};
    std::int32_t camera{};
    std::uint32_t timer{};
    std::uint32_t conversation{};
    std::int32_t unpaid{};
    Guid handling;
    std::uintptr_t player{};
    std::uint64_t player_type{};
    std::uintptr_t host{};     // the player object's components; 0 when it is not the expected object
    std::uintptr_t animals{};  // the dictionary
    std::array<Animal, kMaxAnimals> list{};
    std::size_t count{};
    // Why it could not be read, for the log; null while the script is only ending.
    const char* problem{};
    std::uint64_t found_type{};  // the type hash found instead, when that is the problem
};

// An object's type hash, 0 when it can't be read.
template <typename Read>
[[nodiscard]] std::uint64_t type_of(Read&& read, std::uintptr_t object) noexcept {
    std::uint64_t header = 0, type = 0;
    return object && read(object, header) &&
            read(static_cast<std::uintptr_t>(header & script_heap::kHeaderMask) + script_heap::kTypeRecordHash, type)
        ? type : 0;
}

template <typename Read>
[[nodiscard]] bool read_reference(Read&& read, std::uintptr_t address, std::uintptr_t& out) noexcept {
    if (!read(address, out)) return false;
    out &= static_cast<std::uintptr_t>(script_heap::kHeaderMask);
    return true;
}

// Whether a player object or an entity object has these components. The game keeps two objects for the played
// character: the script's player object (T14017) and the entity object (T422) that owns the wallet.
template <typename Read>
[[nodiscard]] bool has_host(Read&& read, std::uintptr_t entity, std::uintptr_t host) noexcept {
    std::uintptr_t found = 0;
    return host && entity && read_reference(read, entity + kPlayerHost, found) && found == host;
}

// The wallet among the components of the player object the script pays: the script takes it from there too. Only
// a single wallet whose owner has these components and `handle` counts; otherwise 0 and the `problem`.
template <typename Read>
[[nodiscard]] std::uintptr_t wallet_of(Read&& read, std::uintptr_t host, std::int32_t handle,
                                       const char*& problem) noexcept {
    std::uintptr_t entries = 0, wallet = 0, owner = 0;
    std::int32_t used = 0, free = 0, length = 0, components = 0, owner_handle = 0;
    std::uint32_t element = 0;
    const auto bad = [&problem](const char* why) -> std::uintptr_t {
        problem = why;
        return 0;
    };
    if (type_of(read, host) != kHostTypeHash) return bad("the player's components have an unexpected type");
    if (!read_reference(read, host + kHostEntries, entries) || !entries || !read(host + kHostUsed, used) ||
        !read(host + kHostFree, free) || used < 0 || used > kMaxComponents || free < 0 ||
        !read(entries + kArrayLength, length) || length < used || !read(entries + kArrayElementSize, element) ||
        element != kHostEntrySize)
        return bad("the player's components have an unexpected layout");
    for (std::int32_t i = 0; i < used; ++i) {
        const auto entry = entries + kArrayData + static_cast<std::uintptr_t>(i) * kHostEntrySize;
        std::int32_t key = 0;
        std::uintptr_t component = 0;
        if (!read(entry, key)) return bad("a component of the player can't be read");
        if (key < 0) continue;
        const auto type = read_reference(read, entry + kHostEntryComponent, component) ? type_of(read, component) : 0;
        if (!type) return bad("a component of the player can't be read");
        ++components;
        if (type != cash_deposit::kWalletTypeHash) continue;
        if (wallet) return bad("the player's components hold several wallets");
        wallet = component;
    }
    if (components != used - free) return bad("the number of the player's components is wrong");
    if (!wallet) return bad("the player's components hold no wallet");
    if (!read_reference(read, wallet + tool_unlocks::kComponentEntity, owner) || !has_host(read, owner, host) ||
        !read(owner + tool_unlocks::kEntityHandle, owner_handle) || owner_handle != handle)
        return bad("the wallet belongs to another character");
    return wallet;
}

enum class Switch : std::uint8_t { Unknown, Idle, Switching };

// The game's own test for "a character switch is running or asked for" (0e8e47d1 f_1d8671).
template <typename Read>
[[nodiscard]] Switch read_switch(Read&& read, std::uintptr_t system) noexcept {
    std::uintptr_t active = 0, request = 0;
    std::int32_t count = 0, state = 0;
    if (type_of(read, system) != kSwitchTypeHash || !read_reference(read, system + kSwitchActive, active) ||
        !read_reference(read, system + kSwitchRequest, request) || !read(system + kSwitchCount, count) ||
        (request && !read(request + 8, state)))
        return Switch::Unknown;
    return active || count > 0 || state != 0 ? Switch::Switching : Switch::Idle;
}

// Reads the main object with `read(address, value&) -> bool`. False when the script is ending, a read failed
// or the list does not look as expected.
template <typename Read>
[[nodiscard]] bool read_snapshot(Read&& read, std::uintptr_t object, Snapshot& out) noexcept {
    using namespace bret_script;
    out = {};
    std::uint32_t state = 0;
    std::uintptr_t entries = 0;
    std::int32_t used = 0, free = 0, length = 0;
    std::uint32_t element = 0;
    const auto bad = [&out](const char* problem, std::uint64_t type = 0) {
        out.problem = problem;
        out.found_type = type;
        return false;
    };
    if (!read(object + kMainState, state)) return bad("the script's main object");
    if ((state & kEndingStates) != 0) return false;
    if (!read(object + kMainFlags, out.flags) || !read(object + kMainCamera, out.camera) ||
        !read(object + kMainTimer, out.timer) || !read(object + kMainConversation, out.conversation) ||
        !read(object + kMainUnpaid, out.unpaid) || !read(object + kMainHandling, out.handling.low) ||
        !read(object + kMainHandling + 8, out.handling.high) ||
        !read_reference(read, object + kMainPlayer, out.player) ||
        !read_reference(read, object + kMainAnimals, out.animals))
        return bad("the script's main object");
    out.player_type = type_of(read, out.player);
    if (out.player_type != kPlayerTypeHash || !read_reference(read, out.player + kPlayerHost, out.host)) out.host = 0;
    if (const auto type = type_of(read, out.animals); type != kAnimalsTypeHash)
        return bad("the type of the animal list (T34+616)", type);
    if (!read_reference(read, out.animals + kAnimalsEntries, entries) ||
        !read(out.animals + kAnimalsUsed, used) || !read(out.animals + kAnimalsFree, free))
        return bad("the animal list");
    if (used == 0) return true;  // an empty dictionary may have no array yet
    if (used < 0 || used > kMaxSlots || free < 0 || !entries || !read(entries + kArrayLength, length) ||
        length < used || !read(entries + kArrayElementSize, element) || element != kEntrySize)
        return bad("the layout of the animal list");
    for (std::int32_t i = 0; i < used; ++i) {
        const auto entry = entries + kArrayData + static_cast<std::uintptr_t>(i) * kEntrySize;
        std::int32_t key = 0;
        std::uintptr_t info = 0;
        Animal animal;
        if (!read(entry, key)) return bad("an entry of the animal list");
        if (key < 0) continue;
        if (out.count == kMaxAnimals || !read(entry + kEntryGuid, animal.guid.low) ||
            !read(entry + kEntryGuid + 8, animal.guid.high) || animal.guid == Guid{} ||
            !read_reference(read, entry + kEntryInfo, info))
            return bad("an entry of the animal list");
        if (const auto type = type_of(read, info); type != kInfoTypeHash) return bad("the type of an animal's record", type);
        if (!read(info + kInfoFlags, animal.flags)) return bad("an animal's flags");
        out.list[out.count++] = animal;
    }
    return out.count == static_cast<std::size_t>(used - free) || bad("the number of animals");
}

// The animals that are finished with, for the session: each is acted on at most once. The newest 64 are kept;
// a GUID that old is long gone from the script's list.
class Finished {
public:
    [[nodiscard]] constexpr bool contains(const Guid& guid) const noexcept {
        for (const auto& item : items_)
            if (item == guid) return true;
        return false;
    }
    constexpr void add(const Guid& guid) noexcept {
        if (!contains(guid)) items_[next_++ % items_.size()] = guid;
    }

private:
    std::array<Guid, 64> items_{};
    std::size_t next_{};
};

struct Choice {
    enum class Kind : std::uint8_t { None, Pay, RemoveOnly, Several } kind{Kind::None};
    Guid guid;
};

// The animal to act on. Only a single unpaid photo is ever acted on, and one that is finished with still
// counts as unpaid. Paid animals are only looked at when nothing waits for payment.
[[nodiscard]] constexpr Choice choose(const Snapshot& s, const Finished& finished) noexcept {
    Choice pay, remove;
    std::size_t unpaid = 0;
    for (std::size_t i = 0; i < s.count; ++i) {
        const auto& animal = s.list[i];
        if (!animal.photographed()) continue;
        if (!animal.paid()) {
            ++unpaid;
            if (!finished.contains(animal.guid)) pay = {Choice::Kind::Pay, animal.guid};
        } else if (remove.kind == Choice::Kind::None && !finished.contains(animal.guid)) {
            remove = {Choice::Kind::RemoveOnly, animal.guid};
        }
    }
    if (unpaid > 1) return {Choice::Kind::Several, {}};
    return unpaid == 1 ? pay : remove;
}

// Why nothing is done now.
enum class Reason : std::uint8_t {
    None,
    Message, Conversation, Photo, NotPending, OtherAnimal,      // the script is not ready
    SwitchUnknown, Switching,                                   // the world does not allow it
    NoPlayer, Dead, Unstable, InVehicle, Camera, Mission,
    Fade, Arrested, GameAction, Scenario, ScriptedTask, Ragdoll,
    Attached, TooClose, FirstLook, Moving,
    OtherPlayer, Wallet, Balance, CallRefused,
    Gone, NotAPed, IsPlayer, NoTag, NotAccepted, Ruined,        // will not change: give up at once
};

[[nodiscard]] constexpr bool permanent(Reason reason) noexcept { return reason >= Reason::Gone; }

[[nodiscard]] constexpr const char* describe(Reason reason) noexcept {
    switch (reason) {
    case Reason::None: return "nothing";
    case Reason::Message: return "Bret's next message";
    case Reason::Conversation: return "the conversation with Bret";
    case Reason::Photo: return "the photo camera";
    case Reason::NotPending: return "the script has no payment pending";
    case Reason::OtherAnimal: return "the script is busy with another animal";
    case Reason::SwitchUnknown: return "the character switch state can't be read";
    case Reason::Switching: return "a character switch";
    case Reason::NoPlayer: return "the player is not in the world";
    case Reason::Dead: return "the player is dead";
    case Reason::Unstable: return "the character or the script has only just changed";
    case Reason::InVehicle: return "the player is in a vehicle";
    case Reason::Camera: return "a cutscene or another camera";
    case Reason::Mission: return "a mission or activity";
    case Reason::Fade: return "a screen fade";
    case Reason::Arrested: return "the player is being arrested";
    case Reason::GameAction: return "the player is in an action or interaction";
    case Reason::Scenario: return "the player is in a scenario";
    case Reason::ScriptedTask: return "the player is in a scripted task";
    case Reason::Ragdoll: return "the player is falling";
    case Reason::Attached: return "the animal is carried or attached";
    case Reason::TooClose: return "the player is too close to the animal";
    case Reason::FirstLook: return "a second look at the animal";
    case Reason::Moving: return "the animal is moving";
    case Reason::OtherPlayer: return "the script would pay another character";
    case Reason::Wallet: return "the player's wallet is not ready";
    case Reason::Balance: return "the balances can't be read";
    case Reason::CallRefused: return "the script was not ready for the call";
    case Reason::Gone: return "the animal no longer exists";
    case Reason::NotAPed: return "it is not an animal";
    case Reason::IsPlayer: return "it is the player";
    case Reason::NoTag: return "the animal lacks the game's large-animal tag";
    case Reason::NotAccepted: return "the script did not mark the animal as accepted";
    case Reason::Ruined: return "the animal is ruined";
    }
    return "?";
}

// The script's own state: its messages and its camera are finished.
[[nodiscard]] constexpr Reason script_reason(const Snapshot& s, const Choice& choice) noexcept {
    if ((s.flags & kPhotoFlag) != 0 || s.camera != 0) return Reason::Photo;
    if (s.timer != 0) return Reason::Message;
    if (s.conversation != 0) return Reason::Conversation;
    const bool pay = choice.kind == Choice::Kind::Pay;
    // With a single text the script keeps this animal's GUID; after a conversation it clears the field.
    if (s.handling != Guid{} && !(pay && s.handling == choice.guid)) return Reason::OtherAnimal;
    return pay && (s.flags & bret_script::kPendingFlag) == 0 ? Reason::NotPending : Reason::None;
}

// What the game's Natives say about the player and the animal.
struct World {
    Switch character{Switch::Unknown};
    bool player_exists{}, alive{}, on_foot{}, gameplay_camera{}, mission{true};
    Reason busy{Reason::GameAction};  // None: the player is free
    std::uint64_t player_ms{}, script_ms{};  // how long each has been the same
    bool exists{}, is_ped{}, is_player{}, tagged{}, accepted{}, attached{true};
    std::int32_t quality{};
    float distance{};              // from the player to the animal
    float reach{kUnknownReach};    // from the animal to its farthest point
    float movement{-1.0f};         // of the animal since the last poll; negative on the first look
};

// The distance to the farthest corner of a model's box (low x, y, z, high x, y, z).
[[nodiscard]] inline float model_reach(const std::array<float, 6>& box) noexcept {
    for (const auto value : box)
        if (!(value > -100.0f && value < 100.0f)) return kUnknownReach;
    const auto side = [&](std::size_t axis) { return std::max(std::abs(box[axis]), std::abs(box[axis + 3])); };
    const float reach = std::hypot(side(0), side(1), side(2));
    return reach > 0.0f ? reach : kUnknownReach;
}

// Comparisons are written so that a NaN waits.
[[nodiscard]] constexpr Reason world_reason(const World& w) noexcept {
    if (w.character != Switch::Idle) return w.character == Switch::Switching ? Reason::Switching : Reason::SwitchUnknown;
    if (!w.player_exists) return Reason::NoPlayer;
    if (!w.alive) return Reason::Dead;
    if (w.player_ms < kStableMs || w.script_ms < kStableMs) return Reason::Unstable;
    if (!w.gameplay_camera) return Reason::Camera;
    if (w.mission) return Reason::Mission;
    if (w.busy != Reason::None) return w.busy;
    if (!w.exists) return Reason::Gone;
    if (!w.is_ped) return Reason::NotAPed;
    if (w.is_player) return Reason::IsPlayer;
    if (!w.tagged) return Reason::NoTag;
    if (!w.accepted) return Reason::NotAccepted;
    if (w.quality != 2 && w.quality != 3) return Reason::Ruined;
    if (w.attached) return Reason::Attached;
    if (!w.on_foot) return Reason::InVehicle;
    if (!(w.distance >= w.reach + kClearance)) return Reason::TooClose;
    if (w.movement < 0.0f) return Reason::FirstLook;
    return w.movement <= kMaxMovement ? Reason::None : Reason::Moving;
}

enum class Action : std::uint8_t { Wait, Act, GiveUp };

// Follows one animal from its photo on.
struct Track {
    Guid guid;
    std::uint64_t first_seen{};
    std::uint64_t last_step{};
    std::uint64_t waited{};
    int ready_polls{};
    int attempts{};

    [[nodiscard]] constexpr Action step(Choice::Kind kind, Reason reason, std::uint64_t now) noexcept {
        // Time without polls does not count.
        const auto elapsed = last_step ? std::min(now - last_step, 2 * kPollMs) : 0;
        last_step = now;
        if (permanent(reason)) return Action::GiveUp;
        if (reason != Reason::None) {
            ready_polls = 0;
            if (reason == Reason::FirstLook) return Action::Wait;
            if (reason != Reason::Conversation) waited += elapsed;
            return waited >= kGiveUpMs ? Action::GiveUp : Action::Wait;
        }
        if (ready_polls < kReadyPolls) ++ready_polls;
        const bool read = kind == Choice::Kind::RemoveOnly || now - first_seen >= kReadTextMs;
        return ready_polls >= kReadyPolls && read ? Action::Act : Action::Wait;
    }

    // After an Act that could not start.
    [[nodiscard]] constexpr Action failed() noexcept {
        ready_polls = 0;
        return ++attempts >= kMaxAttempts ? Action::GiveUp : Action::Wait;
    }
};

// The arguments of kLeaveFunction: the main object and the event "this animal left the area".
[[nodiscard]] constexpr std::array<std::uint64_t, 5> leave_args(std::uintptr_t object, const Guid& guid) noexcept {
    return {object, guid.low, guid.high, 0, kAreaEvent};
}

enum class Payment : std::uint8_t { Waiting, Paid, NoWallet, Missing };

// `unpaid` is the script's +632 right after the call. A balance of -1 could not be read.
[[nodiscard]] constexpr Payment judge_payment(std::int64_t before, std::int64_t now, std::int32_t unpaid,
                                              std::uint64_t waited_ms) noexcept {
    if (now > before) return Payment::Paid;
    if (unpaid != 0) return Payment::NoWallet;
    return waited_ms >= kPayConfirmMs ? Payment::Missing : Payment::Waiting;
}

// ---- Game script thread only ------------------------------------------------------------------

// `on`: the option is on. Problems here never switch off the option's cooldown part.
void tick(bool on);
void shutdown() noexcept;

}  // namespace bret_payment
