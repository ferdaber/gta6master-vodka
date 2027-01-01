#pragma once

#include "scooter_bros.hpp"
#include "script_heap.hpp"
#include "script_patch.hpp"

#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>

// Better Scooter Bros delivery, off by default. A Scooter Bros delivery puts the car on the best
// spot around the player; while the switch is on:
//   1. a spot in view of the camera is accepted instead of rejected;
//   2. roadside spots (weight 0.8 in the game) and, on the first search, driving lanes (0.1) score
//      like parking bays and car generators (1.0), so the nearest one usually wins. Wider searches
//      keep the game's lane weights;
//   3. a clear lane spot is used like any other, instead of being swapped for a clear spot of another
//      type. The game itself moves a lane spot to the side of the road;
//   4. a car that was already close moves without the camera pan that hides it. The pan stays when the
//      player is in the ordered car, because it is what takes the player out before the car moves;
//   5. the camera no longer turns toward such a car after the delivery.
// All are patches of the delivery script's bytecode in memory; nothing goes into the save.
//
// Background: re-kit/reports/scooter-bros-dropoff-placement.md. The script is
// d2601e252151e04b_0e8e47d1; its program is found through the live delivery service 0e8e47d1:T885,
// as scooter_bros finds it.
namespace scooter_delivery {

using scooter_bros::kMainProgramHash;
using scooter_bros::kProgramHash;
using scooter_bros::kServiceTypeHash;

inline constexpr std::uint32_t kCodeSize = 0x0044C5CFu;  // 0e8e47d1 in build 1.0.2.1
inline constexpr std::size_t kSiteCount = 7;

using Site = script_patch::Site<118, 90>;  // the longest window and patch

inline constexpr std::array<Site, kSiteCount> kSites{{
    // f_037ade: the operand of the push.i32 that sets the roadside weight, 0.8f -> 1.0f.
    {"roadside weight", 0x37B00u, 40, 0x37B11u, 4,
     {0x8C, 0xDD, 0x0B, 0x67, 0x67, 0xD9, 0xB7, 0x8C, 0xDD, 0x0B, 0x67, 0x67, 0x51, 0xB7, 0x8C, 0xF6, 0xC2, 0x64,
      0xE8, 0x5B, 0x6D, 0x67, 0x67, 0xED, 0xB7, 0x8C, 0x7C, 0xBA, 0x67, 0x67, 0x79, 0xB7, 0x8C, 0x7C, 0xBA, 0x67,
      0x67, 0x15, 0xB7, 0x8C},
     {0x64, 0xE8, 0x5B, 0x6D},
     {0x85, 0x94, 0x27, 0x6D}},
    // f_0396f4: after the out-of-view test, "reject" (push.u8 12; ret) becomes br.s to the accept path.
    {"camera check", 0x397B8u, 36, 0x397CCu, 3,
     {0xA4, 0xEB, 0x85, 0x3C, 0x25, 0x39, 0xDC, 0x32, 0x03, 0x1F, 0xCD, 0x15, 0x4A, 0x82, 0x99, 0x55, 0xB5, 0xD7,
      0x32, 0xDB, 0xB9, 0x3E, 0x39, 0x8D, 0xE6, 0x7A, 0x08, 0x38, 0xC1, 0xE5, 0xF1, 0xB0, 0x17, 0xAA, 0x5E, 0x7B},
     {0xB9, 0x3E, 0x39},
     {0x69, 0x19, 0xAA}},
    // f_037ade, attempt 0: the operand of the push.i32 that sets the lane weight, 0.1f -> 1.0f.
    {"lane weight", 0x37D7Cu, 40, 0x37D8Bu, 4,
     {0xB7, 0x8C, 0xF6, 0xC2, 0x85, 0x94, 0x47, 0xF6, 0x67, 0x67, 0xD9, 0xB7, 0x8C, 0xF6, 0xC2, 0x64, 0xE8, 0xDB,
      0xA7, 0x67, 0x67, 0x51, 0xB7, 0x8C, 0x1A, 0x90, 0xED, 0x5E, 0x65, 0x2C, 0x95, 0xE5, 0x94, 0xA7, 0xB6, 0xB7,
      0x8C, 0xF6, 0xC2, 0x85},
     {0x64, 0xE8, 0xDB, 0xA7},
     {0x85, 0x94, 0x27, 0x6D}},
    // f_22ca00: a clear lane winner is swapped when count > 1 (count, 1, ble to the end of the
    // selection); with bge every non-empty list takes that branch, so the winner stays.
    {"lane swap", 0x22CE75u, 40, 0x22CE86u, 2,
     {0x7A, 0x08, 0x38, 0xC1, 0xD5, 0x5E, 0xC6, 0x06, 0x45, 0x68, 0x40, 0xE0, 0x2D, 0x23, 0xB3, 0x1A, 0x90, 0x83,
      0xA9, 0xED, 0x5E, 0xA7, 0xB6, 0x1A, 0x90, 0x7B, 0xE1, 0x39, 0x2C, 0x95, 0x1C, 0x5E, 0xA7, 0xB6, 0x7A, 0x08,
      0x38, 0xC1, 0xD5, 0x5E},
     {0x83, 0xA9},
     {0xA7, 0x76}},
    // f_22ca00: after a blocked winner, a clear lane candidate no longer continues the search for
    // another type (brfalse to the next candidate) but ends it, like every other type.
    {"blocked-winner fallback", 0x22CC88u, 40, 0x22CC9Eu, 4,
     {0x7A, 0x08, 0xDC, 0x32, 0xAD, 0x11, 0x2C, 0x05, 0x7A, 0x08, 0xB1, 0xB3, 0x85, 0xD6, 0x58, 0x99, 0xC1, 0x89,
      0x82, 0x05, 0xE3, 0x21, 0x7A, 0xF1, 0xA7, 0xB6, 0x2C, 0x95, 0xD9, 0x00, 0xA7, 0xB6, 0xC4, 0x54, 0x4F, 0xCA,
      0xD3, 0xCE, 0xDB, 0x94},
     {0x7A, 0xF1, 0xA7, 0xB6},
     {0x3F, 0x00, 0xA7, 0xB6}},
    // f_0395b5 (state 5), for a car that was already close (request flag bit 12): instead of always
    // starting the camera pan, branch to a check written over the pan for a player in another vehicle:
    //   if the player is in the ordered car, pan as before (the pan is what takes the player out of it);
    //   otherwise go straight to state 7, which places the car.
    // One site, so the branch never exists without the check.
    {"camera pan", 0x395B9u, 118, 0x395CEu, 90,
     {0x27, 0x58, 0x39, 0x7B, 0xE1, 0xAD, 0x89, 0x82, 0x65, 0xDC, 0x32, 0xAD, 0xA0, 0xC4, 0xDC, 0x32, 0xAD, 0xE5,
      0xD3, 0xD7, 0x32, 0x7C, 0x88, 0xA9, 0x8D, 0xE6, 0x1A, 0x90, 0xDD, 0x0B, 0xDD, 0x0B, 0x1F, 0xCD, 0xA5, 0x31,
      0x46, 0x99, 0xEE, 0xB5, 0x20, 0xA6, 0xD5, 0xDD, 0x0B, 0x1F, 0xCD, 0xD5, 0xA8, 0x46, 0x99, 0xA4, 0xD0, 0xB9,
      0x3E, 0x1E, 0x8D, 0xE6, 0x7A, 0x08, 0x3E, 0x5D, 0x85, 0xB1, 0xB3, 0x85, 0xD7, 0xC3, 0x99, 0xC1, 0x20, 0xA6,
      0xC0, 0x03, 0x8B, 0xFD, 0x1F, 0xCD, 0x25, 0xEB, 0x37, 0x22, 0xC1, 0xB5, 0x1F, 0xCD, 0x55, 0x66, 0x37, 0x22,
      0xA4, 0xB5, 0x01, 0xD9, 0x85, 0x5E, 0xDD, 0x0B, 0x1F, 0xCD, 0x85, 0x65, 0x67, 0x99, 0xEE, 0x1A, 0x01, 0xD9,
      0x85, 0x5E, 0x1F, 0xCD, 0x95, 0xC2, 0x67, 0x99, 0x0B, 0xB5},
     {0x7C, 0x88, 0xA9, 0x8D, 0xE6, 0x1A, 0x90, 0xDD, 0x0B, 0xDD, 0x0B, 0x1F, 0xCD, 0xA5, 0x31, 0x46, 0x99, 0xEE,
      0xB5, 0x20, 0xA6, 0xD5, 0xDD, 0x0B, 0x1F, 0xCD, 0xD5, 0xA8, 0x46, 0x99, 0xA4, 0xD0, 0xB9, 0x3E, 0x1E, 0x8D,
      0xE6, 0x7A, 0x08, 0x3E, 0x5D, 0x85, 0xB1, 0xB3, 0x85, 0xD7, 0xC3, 0x99, 0xC1, 0x20, 0xA6, 0xC0, 0x03, 0x8B,
      0xFD, 0x1F, 0xCD, 0x25, 0xEB, 0x37, 0x22, 0xC1, 0xB5, 0x1F, 0xCD, 0x55, 0x66, 0x37, 0x22, 0xA4, 0xB5, 0x01,
      0xD9, 0x85, 0x5E, 0xDD, 0x0B, 0x1F, 0xCD, 0x85, 0x65, 0x67, 0x99, 0xEE, 0x1A, 0x01, 0xD9, 0x85, 0x5E, 0x1F},
     {0x36, 0x88, 0xA9, 0x8D, 0xE6, 0x1A, 0x90, 0xDD, 0x0B, 0xDD, 0x0B, 0x1F, 0xCD, 0xA5, 0x31, 0x46, 0x99, 0xEE,
      0xB5, 0x20, 0xA6, 0xD5, 0xDD, 0x0B, 0x1F, 0xCD, 0xD5, 0xA8, 0x46, 0x99, 0xA4, 0xD0, 0xB9, 0x3E, 0x1E, 0x8D,
      0xE6, 0x7A, 0x08, 0x3E, 0x5D, 0x85, 0xB1, 0xB3, 0x85, 0xD7, 0xC3, 0x99, 0xC1, 0x20, 0xA6, 0xC0, 0x69, 0x19,
      0x93, 0x1F, 0xCD, 0x05, 0x40, 0x37, 0x22, 0xC1, 0x1A, 0x7A, 0x08, 0x40, 0x0F, 0x15, 0xC4, 0xDD, 0x0B, 0xDD,
      0x0B, 0x1A, 0x90, 0x1F, 0xCD, 0xA5, 0xEF, 0xFC, 0x22, 0x02, 0xB5, 0xD7, 0x32, 0xF5, 0x88, 0xA9, 0x8D, 0xE6}},
    // f_3941c7 (reset after a delivery): the start of the block that turns the camera toward a car that
    // was already close ("push.bit 12; stloc") becomes a br past that block. Without the pan the turn
    // is a visible snap.
    {"camera turn", 0x394862u, 33, 0x39486Au, 6,
     {0x1F, 0xCD, 0x65, 0xCD, 0xEF, 0x22, 0x55, 0xD0, 0x27, 0x58, 0x39, 0x7B, 0xE1, 0xED, 0x89, 0x82, 0x65, 0xDC,
      0x32, 0xED, 0xA0, 0xC4, 0xDC, 0x32, 0xED, 0xE5, 0xD3, 0xE3, 0x21, 0x49, 0x94, 0xA7, 0xB6},
     {0x27, 0x58, 0x39, 0x7B, 0xE1, 0xED},
     {0x2C, 0x95, 0xCE, 0x94, 0xA7, 0xB6}},
}};

using Patches = script_patch::Set<kSites, kProgramHash, kCodeSize>;
static_assert(Patches::well_formed());

// ---- The delivery log -------------------------------------------------------------------------

// Raw offsets from the service object's start (VM field +N is at object + 8 + N).
inline constexpr std::uintptr_t kRequestFlags = 8 + 96;   // u32
inline constexpr std::uintptr_t kSpot = 8 + 112;          // 3 floats
inline constexpr std::uintptr_t kSpotType = 8 + 128;      // i32: -1 none
inline constexpr std::uintptr_t kStoredSpot = 8 + 160;    // 3 floats: the previous order's spot
// Written only by the reset: the player's position if the order was delivered, else zeros.
inline constexpr std::uintptr_t kDeliveredAt = 8 + 176;   // 3 floats
inline constexpr std::uintptr_t kHeading = 8 + 228;       // f32
inline constexpr std::uintptr_t kStoredHeading = 8 + 232;  // f32
inline constexpr std::uintptr_t kStoredType = 8 + 236;     // i32
inline constexpr std::uintptr_t kAttempt = 8 + 240;       // i32
inline constexpr std::uintptr_t kSearchCenter = 8 + 304;  // 3 floats
inline constexpr std::uint32_t kOrderFlag = 1u << 1;            // an order is being handled
inline constexpr std::uint32_t kNoCourierFlag = 1u << 8;        // the order runs without a courier
inline constexpr std::uint32_t kNoSearchFlag = 1u << 14;        // spot kept or preset
inline constexpr std::uint32_t kCourierFailedFlag = 1u << 17;   // no courier could be set up at the car
inline constexpr float kPresetHeading = 2.35f;

struct Delivery {
    std::array<float, 3> spot{};
    std::array<float, 3> center{};
    std::int32_t type{-1};
    float heading{};
    std::int32_t attempt{};
    std::uint32_t flags{};
    std::array<float, 3> stored_spot{};
    std::int32_t stored_type{-1};
    float stored_heading{};
    std::array<float, 3> delivered_at{};
};

[[nodiscard]] constexpr const char* type_name(std::int32_t type) noexcept {
    switch (type) {
    case 0: return "lane";
    case 1: return "roadside";
    case 2: return "bay";
    case 3: return "generator";
    default: return "none";
    }
}

[[nodiscard]] constexpr bool finite(float value) noexcept { return value >= -FLT_MAX && value <= FLT_MAX; }

[[nodiscard]] constexpr bool loggable(const Delivery& d) noexcept {
    if (d.type < 0 || d.type > 3 || !finite(d.heading)) return false;
    for (std::size_t i = 0; i < 3; ++i)
        if (!finite(d.spot[i]) || !finite(d.center[i])) return false;
    // A service that never searched is all zeros, which would read as a lane spot at the origin.
    return d.spot[0] != 0.0f || d.spot[1] != 0.0f || d.spot[2] != 0.0f;
}

// The search center alone does not count: the next order writes it before it has a spot.
[[nodiscard]] constexpr bool new_spot(const Delivery& last, const Delivery& now) noexcept {
    return now.type != last.type || now.spot != last.spot;
}

// One order, from the tick the service takes it until it resets itself. The courier's hand-over keeps
// the spot for seconds; without a courier it is gone a few ticks after it was chosen. The reset first
// copies spot, heading and type to the stored fields, so a spot no tick saw can still be read there.
struct OrderWatch {
    bool active{};
    std::uint32_t flags{};                // every flag seen during the order
    std::array<float, 3> center{};        // the last search center seen; all zeros: none
    std::array<float, 3> stored_before{};  // the stored spot when the order started
    std::int32_t attempt{};
    bool searched_after_keep{};  // a kept or preset spot was given up; its flag stays set
};

struct OrderEvents {
    bool started{};
    bool ended{};
};

[[nodiscard]] constexpr OrderEvents watch_order(OrderWatch& watch, const Delivery& d) noexcept {
    const bool active = (d.flags & kOrderFlag) != 0;
    const OrderEvents events{active && !watch.active, !active && watch.active};
    if (events.started) {
        watch = {};
        watch.stored_before = d.stored_spot;
    }
    watch.active = active;
    if (active) {
        watch.flags |= d.flags;
        watch.attempt = d.attempt;
        if (d.center != std::array<float, 3>{}) watch.center = d.center;
    }
    return events;
}

// The ended order's spot, from the stored fields.
[[nodiscard]] constexpr Delivery stored_delivery(const OrderWatch& watch, const Delivery& d) noexcept {
    Delivery out = d;
    out.spot = d.stored_spot;
    out.type = d.stored_type;
    out.heading = d.stored_heading;
    out.center = watch.center;
    out.attempt = watch.attempt;
    out.flags = watch.flags;
    return out;
}

// Whether the order that just ended was delivered.
[[nodiscard]] constexpr bool delivered(const Delivery& d) noexcept {
    return d.delivered_at != std::array<float, 3>{};
}

// Which path of the delivery script chose the spot (f_038d84, f_22c91d).
[[nodiscard]] constexpr const char* chosen_by(const Delivery& d, const OrderWatch& watch) noexcept {
    if ((d.flags & kNoSearchFlag) == 0 || watch.searched_after_keep) return "the search";
    if (d.type == 2 && d.heading == kPresetHeading) return "a preset place";
    if (d.spot == watch.stored_before) return "the car's stored spot";
    return "the car's own position";
}

// The search task, 08d17348:T7070: set when a search starts, and ready once its candidates are ranked.
// A search that finds nothing is dropped in the same script update, so its list is never seen.
inline constexpr std::uint64_t kSearchTypeHash = 0x3E239EDB08017C2Full;
inline constexpr std::uintptr_t kSearchTask = 8 + 528;  // service: reference
inline constexpr std::uintptr_t kTaskCenter = 8 + 16;   // 3 floats
inline constexpr std::uintptr_t kTaskRanked = 8 + 120;  // reference to the list, best first
inline constexpr std::uintptr_t kTaskReady = 8 + 212;   // u8
// The list class: array reference and count.
inline constexpr std::uintptr_t kListArray = 8 + 0;
inline constexpr std::uintptr_t kListCount = 8 + 8;  // i32
// A script array, as the VM's ldelem.blk reads it.
inline constexpr std::uintptr_t kArrayLength = 0x08;       // i32
inline constexpr std::uintptr_t kArrayElementSize = 0x10;  // i32
inline constexpr std::uintptr_t kArrayData = 0x28;

inline constexpr std::int32_t kMaxRanked = 40;  // the game cuts the list to 10, or to 40 in one mode
inline constexpr std::size_t kMaxLogged = 10;

struct Candidate {
    std::array<float, 3> position{};
    std::uint32_t unused0{};
    float heading{};
    std::array<std::uint32_t, 3> unused1{};
    float score{};
    std::int32_t type{-1};
    std::array<std::uint32_t, 2> unused2{};
};
static_assert(sizeof(Candidate) == 48 && offsetof(Candidate, heading) == 16 && offsetof(Candidate, score) == 32 &&
              offsetof(Candidate, type) == 36);

struct Ranking {
    std::array<float, 3> center{};
    std::int32_t count{};  // all ranked candidates; only the first kMaxLogged are read
    std::array<Candidate, kMaxLogged> best{};
    [[nodiscard]] constexpr std::size_t shown() const noexcept {
        return static_cast<std::size_t>(count) < kMaxLogged ? static_cast<std::size_t>(count) : kMaxLogged;
    }
};

[[nodiscard]] constexpr bool sensible(const Candidate& c) noexcept {
    return c.type >= 0 && c.type <= 3 && finite(c.score) && finite(c.position[0]) && finite(c.position[1]) &&
        finite(c.position[2]);
}

// Reads the ranked list of a ready search task with `read(address, dst, size) -> bool`. Returns null, or
// why the list is not usable.
template <typename Read>
const char* read_ranking(Read&& read, std::uintptr_t task, Ranking& out) noexcept {
    std::uint64_t header = 0, type_hash = 0, list = 0, array = 0;
    if (!read(task, &header, sizeof(header)) ||
        !read((header & script_heap::kHeaderMask) + script_heap::kTypeRecordHash, &type_hash, sizeof(type_hash)))
        return "the search task could not be read";
    if (type_hash != kSearchTypeHash) return "the search task has another type";
    if (!read(task + kTaskCenter, out.center.data(), sizeof(out.center)) ||
        !read(task + kTaskRanked, &list, sizeof(list)) || !read(list + kListArray, &array, sizeof(array)) ||
        !read(list + kListCount, &out.count, sizeof(out.count)))
        return "the list could not be read";
    for (const float value : out.center)
        if (!finite(value)) return "the search center is not a position";
    if (out.count < 0 || out.count > kMaxRanked) return "the count is out of range";
    if (out.count == 0) return nullptr;
    std::int32_t length = 0, element_size = 0;
    if (!read(array + kArrayLength, &length, sizeof(length)) ||
        !read(array + kArrayElementSize, &element_size, sizeof(element_size)))
        return "the array could not be read";
    if (length < out.count || element_size != static_cast<std::int32_t>(sizeof(Candidate)))
        return "the array does not hold candidates";
    if (!read(array + kArrayData, out.best.data(), out.shown() * sizeof(Candidate)))
        return "the candidates could not be read";
    for (std::size_t i = 0; i < out.shown(); ++i)
        if (!sensible(out.best[i])) return "a candidate has impossible values";
    return nullptr;
}

// Follows the searches from one look per tick.
struct SearchWatch {
    std::int32_t attempt{-1};  // -1: nothing seen yet
    bool searching{};
    bool listed{};
    std::int32_t listed_attempt{-1};
};

struct SearchEvents {
    bool rejected{};  // the attempt before this one: nothing found, or every candidate blocked
    bool started{};
    bool repeated{};  // started with the same attempt number: the chosen spot was rejected later
    bool ranked{};  // the candidates can be read now; true once per search
    std::int32_t ranked_attempt{};
};

// `task` is whether the service holds a search task. A spot rejected later, by the walking route, starts
// a new search with the same attempt number.
[[nodiscard]] constexpr SearchEvents watch_search(SearchWatch& watch, std::int32_t attempt, bool task,
                                                  bool ready) noexcept {
    SearchEvents events;
    events.rejected = watch.attempt >= 0 && attempt > watch.attempt;
    // The counter rises while the service still holds the rejected search.
    events.ranked_attempt = events.rejected ? watch.attempt : attempt;
    if (attempt != watch.attempt) watch.searching = false;
    watch.attempt = attempt;
    if (!task) {
        watch.searching = watch.listed = false;
        return events;
    }
    if (!ready) {
        events.started = !watch.searching;
        events.repeated = events.started && watch.listed && watch.listed_attempt == attempt;
        watch.searching = true;
        watch.listed = false;
    } else {
        events.ranked = !watch.listed;
        if (events.ranked) watch.listed_attempt = events.ranked_attempt;
        watch.searching = false;
        watch.listed = true;
    }
    return events;
}

constexpr void note_search(OrderWatch& watch, const Delivery& d, const SearchEvents& events) noexcept {
    if ((events.started || events.ranked) && (d.flags & kNoSearchFlag) != 0) watch.searched_after_keep = true;
}

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool value) noexcept;

// Game script thread only.
void tick();
void shutdown() noexcept;

}  // namespace scooter_delivery
