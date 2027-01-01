#include "builtin_cheats.hpp"
#include "cheat_features.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

// Fake process memory for the statics resolver: separate blocks, anything else is unreadable.
class FakeMemory final : public script_context::MemoryReader {
public:
    // Writes into the block that holds the range, or makes a new block.
    void put(std::uintptr_t address, const void* data, std::size_t size) {
        for (auto& [base, bytes] : blocks_) {
            if (address >= base && address + size <= base + bytes.size()) {
                std::memcpy(bytes.data() + (address - base), data, size);
                return;
            }
        }
        blocks_[address].assign(static_cast<const char*>(data), static_cast<const char*>(data) + size);
    }
    template <typename T>
    void set(std::uintptr_t address, T value) { put(address, &value, sizeof(T)); }
    void zeros(std::uintptr_t address, std::size_t size) { blocks_[address].assign(size, 0); }
    void erase(std::uintptr_t address) { blocks_.erase(address); }
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        for (const auto& [base, bytes] : blocks_) {
            if (address >= base && address + size <= base + bytes.size()) {
                std::memcpy(out, bytes.data() + (address - base), size);
                return true;
            }
        }
        return false;
    }
private:
    std::map<std::uintptr_t, std::vector<char>> blocks_;
};

// A context whose root program imports `count` programs; record `cheats_index` is c3607fd5.
struct FakeGame {
    static constexpr std::uintptr_t kContext = 0x100000;
    static constexpr std::uintptr_t kRoot = 0x200000;
    static constexpr std::uintptr_t kTable = 0x300000;
    static constexpr std::uintptr_t kStatics = 0x400000;
    static constexpr std::uintptr_t kPrograms = 0x500000;  // program i at kPrograms + i * 0x1000
    FakeMemory memory;
    void build(std::uint32_t root_hash, std::uint32_t count, const std::vector<std::uint32_t>& hashes,
               const std::vector<std::uint32_t>& bases) {
        memory.zeros(kContext, 0x400);
        memory.set<std::uint64_t>(kContext + 0x270, kRoot);
        memory.set<std::uint64_t>(kContext + 0x2C0, kStatics);
        memory.zeros(kRoot, 0x200);
        memory.set<std::uint32_t>(kRoot + 0x10, root_hash);
        memory.set<std::uint32_t>(kRoot + 0x140, count);
        memory.set<std::uint32_t>(kRoot + 0x144, count);
        memory.set<std::uint64_t>(kRoot + 0x148, kTable);
        memory.zeros(kTable, count * 24);
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto program = kPrograms + i * 0x1000;
            if (i > 0) {  // record 0 is the root itself and has no program
                memory.zeros(program, 0x20);
                memory.set<std::uint32_t>(program + 0x10, hashes[i]);
                memory.set<std::uint64_t>(kTable + i * 24, program);
            }
            memory.set<std::uint32_t>(kTable + i * 24 + 8, hashes[i]);
            memory.set<std::uint32_t>(kTable + i * 24 + 0x0C, bases[i]);
        }
        memory.zeros(kStatics, 0x10000);
    }
    static std::uintptr_t program(std::uint32_t index) { return kPrograms + index * 0x1000; }
};

} // namespace

#define CHECK_RUN(expr) do { if (int failed_line = (expr)) { std::fprintf(stderr, "in %s\n", #expr); return failed_line; } } while (false)

// The four slot cheats (re-kit/reports/slot-cheats-re-report.md, section 7.7). Expected values are
// copied from the report, not derived from the code under test.
int slot_cheat_tests() {
    using namespace builtin_cheats;

    // ---- Table: ID, on handler, off function (AF differs and takes the ID as a third argument).
    CHECK(kSlotCheats.size() == 4);
    CHECK(slot_cheat_id(SlotCheat::AttackForce) == 0x32A32690u);
    CHECK(slot_cheat_id(SlotCheat::VehicleForce) == 0xE6B6334Bu);
    CHECK(slot_cheat_id(SlotCheat::ExplodingBalls) == 0xE1BCA3CAu);
    CHECK(slot_cheat_id(SlotCheat::ExplodingBottles) == 0xD53A84B1u);
    CHECK(slot_cheat_id(SlotCheat::None) == 0);
    CHECK(slot_cheat_info(SlotCheat::AttackForce)->on_handler == 0x077271u);
    CHECK(slot_cheat_info(SlotCheat::VehicleForce)->on_handler == 0x0772EDu);
    CHECK(slot_cheat_info(SlotCheat::ExplodingBalls)->on_handler == 0x0418A5u);
    CHECK(slot_cheat_info(SlotCheat::ExplodingBottles)->on_handler == 0x041C70u);
    {
        const std::uintptr_t manager = 0x1234567890;
        const auto af_on = slot_on_call(SlotCheat::AttackForce, manager);
        CHECK(af_on.offset == 0x077271u && af_on.argc == 2 && af_on.args[0] == manager && af_on.args[1] == 1);
        const auto af_off = slot_off_call(SlotCheat::AttackForce, manager);
        CHECK(af_off.offset == 0x07306Du && af_off.argc == 3);
        CHECK(af_off.args[0] == manager && af_off.args[1] == 0 && af_off.args[2] == 0x32A32690u);
        const auto vf_off = slot_off_call(SlotCheat::VehicleForce, manager);
        CHECK(vf_off.offset == 0x0772EDu && vf_off.argc == 2 && vf_off.args[0] == manager && vf_off.args[1] == 0);
        const auto balls_off = slot_off_call(SlotCheat::ExplodingBalls, manager);
        CHECK(balls_off.offset == 0x0418A5u && balls_off.argc == 2 && balls_off.args[1] == 0);
        const auto bottles_off = slot_off_call(SlotCheat::ExplodingBottles, manager);
        CHECK(bottles_off.offset == 0x041C70u && bottles_off.argc == 2 && bottles_off.args[1] == 0);
        for (const auto cheat : {SlotCheat::VehicleForce, SlotCheat::ExplodingBalls, SlotCheat::ExplodingBottles}) {
            const auto on = slot_on_call(cheat, manager);
            CHECK(on.argc == 2 && on.args[0] == manager && on.args[1] == 1);
        }
        CHECK(slot_on_call(SlotCheat::None, manager).offset == 0 && slot_off_call(SlotCheat::None, manager).offset == 0);
        // Never the functions that apply the save penalty.
        for (const auto& info : kSlotCheats)
            for (const auto offset : {info.on_handler, info.off_function})
                CHECK(offset != 0x09C10Eu && offset != 0x09C959u && offset != 0x0975A2u);
    }
    CHECK(slot_cheat_from_id(0x32A32690u) == SlotCheat::AttackForce);
    CHECK(slot_cheat_from_id(0xD53A84B1u) == SlotCheat::ExplodingBottles);
    CHECK(slot_cheat_from_id(0) == SlotCheat::None);
    CHECK(slot_cheat_from_id(0x231DCEC9u) == SlotCheat::None);
    CHECK(kManagerSlotOffset == 0x50);
    CHECK(kManagerSuspendedBit == 0x20 && kManagerPenaltyBit == cheat_features::kFlagPenaltiesApplied);
    CHECK(kStaticSavedId == 0x224 && kStaticSuspended == 0x220);
    CHECK(kStaticBallsSpawned == 0x438 && kStaticBallsArmed == 0x440 && kSetCountOffset == 8);
    CHECK(kContextStaticsOffset == 0x2C0);

    // ---- Switching on is refused for: slot in use, suspended, inactive, statics not resolvable.
    {
        const OnCheck ok{true, 0x2, 0, true, 0, 0, false};
        CHECK(may_switch_on(ok) == SlotRefusal::None);
        auto c = ok;
        c.slot = kVehicleForceId;
        CHECK(may_switch_on(c) == SlotRefusal::SlotInUse);
        c.slot = 0x231DCEC9u;  // a filter cheat from the game
        CHECK(may_switch_on(c) == SlotRefusal::SlotInUse);
        c = ok;
        c.flags = 0x2 | 0x20;
        CHECK(may_switch_on(c) == SlotRefusal::Suspended);
        c = ok;
        c.static_suspended = 1;
        CHECK(may_switch_on(c) == SlotRefusal::Suspended);
        c = ok;
        c.flags = 0;
        CHECK(may_switch_on(c) == SlotRefusal::Inactive);
        c.allow_inactive = true;  // before the activation round
        CHECK(may_switch_on(c) == SlotRefusal::None);
        c = ok;
        c.statics_ok = false;
        CHECK(may_switch_on(c) == SlotRefusal::NoSaveGuard);
        c.slot = kVehicleForceId;  // the missing guard is reported first
        CHECK(may_switch_on(c) == SlotRefusal::NoSaveGuard);
        c = ok;
        c.static_saved_id = kAttackForceId;  // 0x224 set outside a suspension
        CHECK(may_switch_on(c) == SlotRefusal::GuardMismatch);
        c = ok;
        c.manager_valid = false;
        CHECK(may_switch_on(c) == SlotRefusal::NoManager);
    }

    // ---- Zeroing the saved ID only during a proven suspension and only for our ID.
    CHECK(should_zero_saved_id(kAttackForceId, true, 1, kAttackForceId));
    CHECK(!should_zero_saved_id(0, true, 1, 0));
    CHECK(!should_zero_saved_id(kAttackForceId, false, 1, kAttackForceId));
    CHECK(!should_zero_saved_id(kAttackForceId, true, 0, kAttackForceId));
    CHECK(!should_zero_saved_id(kAttackForceId, true, 1, kVehicleForceId));
    CHECK(!should_zero_saved_id(kAttackForceId, true, 1, 0));

    // ---- Every row of the tick table (7.3).
    {
        TickInput base;
        base.owned = SlotCheat::AttackForce;
        base.manager_valid = true;
        base.flags = 0x2;
        base.slot = kAttackForceId;
        base.prev_flags_known = true;
        base.prev_flags = 0x2;
        CHECK(decide_tick(base).state == TickState::Owned);
        CHECK(!decide_tick(base).forget && !decide_tick(base).af_cleanup && !decide_tick(base).warn_penalty);

        auto in = base;
        in.owned = SlotCheat::None;
        CHECK(decide_tick(in).state == TickState::Idle);

        // Manager not valid: the guard stays, nothing is called.
        in = base;
        in.manager_valid = false;
        auto d = decide_tick(in);
        CHECK(d.state == TickState::ManagerLost && !d.forget && !d.af_cleanup);
        // Active flag clear: forget, desired = None, no calls.
        in = base;
        in.flags = 0;
        d = decide_tick(in);
        CHECK(d.state == TickState::Inactive && d.forget && d.clear_desired && !d.af_cleanup);

        // Suspended: the game cleared the slot. AF runs its cleanup once, with slot == 0 as the condition.
        in = base;
        in.flags = 0x2 | 0x20;
        in.slot = 0;
        d = decide_tick(in);
        CHECK(d.state == TickState::Suspended && !d.forget && d.af_cleanup && d.af_cleanup_needs_zero_slot);
        in.af_cleanup_done = true;
        CHECK(!decide_tick(in).af_cleanup);
        in.af_cleanup_done = false;
        in.owned = SlotCheat::VehicleForce;
        CHECK(decide_tick(in).state == TickState::Suspended && !decide_tick(in).af_cleanup);
        in.owned = SlotCheat::AttackForce;
        in.manager_moved = true;  // replaced manager: not our fields
        CHECK(!decide_tick(in).af_cleanup);
        // Suspended, slot holds another cheat: taken.
        in = base;
        in.flags = 0x2 | 0x20;
        in.slot = kExplodingBottlesId;
        d = decide_tick(in);
        CHECK(d.state == TickState::Taken && d.forget && d.clear_desired && d.af_cleanup);

        // Suspension over, slot free: switch on again once the player exists.
        in = base;
        in.suspended = true;
        in.slot = 0;
        in.player_ready = true;
        CHECK(decide_tick(in).state == TickState::Resume);
        in.player_ready = false;
        CHECK(decide_tick(in).state == TickState::WaitPlayer);
        // Suspension over, the game put our ID back itself.
        in = base;
        in.suspended = true;
        CHECK(decide_tick(in).state == TickState::ResumedByGame);

        // Flag 0x08 newly set while Keep saving is off: suspend and resume between two ticks.
        in = base;
        in.flags = 0x2 | 0x08;
        d = decide_tick(in);
        CHECK(d.state == TickState::Owned && d.warn_penalty && !d.forget);
        in.keep_saving = true;
        CHECK(!decide_tick(in).warn_penalty);
        in.keep_saving = false;
        in.prev_flags = 0x2 | 0x08;  // already set before
        CHECK(!decide_tick(in).warn_penalty);
        in.prev_flags_known = false;
        CHECK(!decide_tick(in).warn_penalty);
        in = base;
        in.suspended = true;
        in.flags = 0x2 | 0x08;
        d = decide_tick(in);
        CHECK(d.state == TickState::ResumedByGame && d.warn_penalty);

        // Slot taken. AF residue: slot 0 -> cleanup; VF -> nothing (same fields); another ID -> cleanup.
        in = base;
        in.slot = 0;
        d = decide_tick(in);
        CHECK(d.state == TickState::Taken && d.forget && d.clear_desired && d.af_cleanup && !d.af_cleanup_needs_zero_slot);
        in.slot = kVehicleForceId;
        d = decide_tick(in);
        CHECK(d.state == TickState::Taken && !d.af_cleanup);
        in.slot = kExplodingBallsId;
        CHECK(decide_tick(in).state == TickState::Taken && decide_tick(in).af_cleanup);
        in.slot = 0x6A530C27u;  // a cheat that is not one of ours
        CHECK(decide_tick(in).state == TickState::Taken && decide_tick(in).af_cleanup);
        in.af_cleanup_done = true;
        CHECK(!decide_tick(in).af_cleanup);
        // Other cheats taken: never an AF cleanup.
        in = base;
        in.owned = SlotCheat::VehicleForce;
        in.slot = kAttackForceId;
        d = decide_tick(in);
        CHECK(d.state == TickState::Taken && !d.af_cleanup);
        in.owned = SlotCheat::ExplodingBalls;
        in.slot = 0;
        CHECK(decide_tick(in).state == TickState::Taken && !decide_tick(in).af_cleanup);

        // GC move of the manager: the slot still holds our ID, so it stays ours.
        in = base;
        in.manager_moved = true;
        CHECK(decide_tick(in).state == TickState::Owned);
        // Manager replaced (new session or save): slot 0, no AF call on the new manager.
        in.slot = 0;
        d = decide_tick(in);
        CHECK(d.state == TickState::Taken && !d.af_cleanup);
    }

    // ---- When Exploding Balls may go off (7.4).
    {
        BallsInput b{true, 4, true, 0, 2000, 1500, 0};
        CHECK(balls_off_decision(b) == BallsOff::Now);
        auto c = b;
        c.spawned_present = false;
        CHECK(balls_off_decision(c) == BallsOff::WaitNoSet);
        c = b;
        c.spawned_count = 3;  // 3 of 4 before 10 s
        c.ms_since_on = 9999;
        CHECK(balls_off_decision(c) == BallsOff::WaitSpawning);
        c.ms_since_on = 10000;  // ... and after 10 s
        CHECK(balls_off_decision(c) == BallsOff::Now);
        c = b;
        c.armed_count = 1;  // a thrown ball is armed
        CHECK(balls_off_decision(c) == BallsOff::WaitArmed);
        c = b;
        c.ms_armed_empty = 999;  // empty for less than 1 s
        CHECK(balls_off_decision(c) == BallsOff::WaitArmed);
        c.ms_armed_empty = 1000;
        CHECK(balls_off_decision(c) == BallsOff::Now);
        c = b;
        c.armed_present = false;  // no armed set: nothing uses it
        c.ms_armed_empty = 0;
        CHECK(balls_off_decision(c) == BallsOff::Now);
        c = b;
        c.armed_count = 2;
        c.ms_waiting = 14999;
        CHECK(balls_off_decision(c) == BallsOff::WaitArmed);
        c.ms_waiting = 15000;  // 15 s timeout: slot = 0 without the handler
        CHECK(balls_off_decision(c) == BallsOff::Timeout);
        c = b;
        c.spawned_present = false;
        c.ms_waiting = 15000;
        CHECK(balls_off_decision(c) == BallsOff::Timeout);
        c = b;
        c.ms_waiting = 20000;  // safe again: the handler runs, not the timeout
        CHECK(balls_off_decision(c) == BallsOff::Now);
    }

    // ---- Armed-set tracking on every tick, and what it means for an off and for the trainer close.
    {
        // Switched on at t=1000; the armed set is present and empty from the first tick.
        std::uint64_t since = 0;
        since = track_armed_empty_since(since, true, true, 0, 1000);
        CHECK(since == 1000);
        since = track_armed_empty_since(since, true, true, 0, 1500);  // later ticks keep the start
        CHECK(since == 1000);
        // A ball is thrown: reset; empty again: a new start.
        CHECK(track_armed_empty_since(since, true, true, 1, 1600) == 0);
        since = track_armed_empty_since(0, true, true, 0, 1700);
        CHECK(since == 1700);
        // Missing set or unreadable sets: reset.
        CHECK(track_armed_empty_since(since, true, false, 0, 1800) == 0);
        CHECK(track_armed_empty_since(since, false, true, 0, 1800) == 0);
        CHECK(track_armed_empty_since(0, true, true, 0, 0) != 0);  // 0 stays "not empty"
        // Cancelling an off does not reset the tracking: the same start is kept.
        CHECK(track_armed_empty_since(1700, true, true, 0, 9000) == 1700);

        // A normal off 5 s after on with no ball thrown: safe at once (no extra 1 s wait).
        {
            const std::uint64_t on = 1000, now = 6000;
            std::uint64_t t = 0;
            for (std::uint64_t tick = on; tick <= now; tick += 33) t = track_armed_empty_since(t, true, true, 0, tick);
            const BallsInput in{true, 4, true, 0, now - on, now - t, 0};
            CHECK(balls_off_decision(in) == BallsOff::Now);
        }
        // Trainer close with idle balls for more than 1 s: the real off handler (Now).
        {
            const std::uint64_t on = 1000, close = 3100;
            std::uint64_t t = 0;
            for (std::uint64_t tick = on; tick <= close; tick += 100) t = track_armed_empty_since(t, true, true, 0, tick);
            t = track_armed_empty_since(t, true, true, 0, close);  // the fresh read at close
            const BallsInput in{true, 4, true, 0, close - on, close - t, 0};  // ms_waiting 0 at close
            CHECK(close - t > 1000);
            CHECK(balls_off_decision(in) == BallsOff::Now);
        }
        // Trainer close with an armed ball: the fresh read resets it, so not Now (path without the handler).
        {
            const std::uint64_t close = 20000;
            const auto t = track_armed_empty_since(1000, true, true, 1, close);
            const BallsInput in{true, 4, true, 1, close - 1000, t ? close - t : 0, 0};
            CHECK(t == 0);
            CHECK(balls_off_decision(in) != BallsOff::Now);
        }
        // Trainer close right after the last ball went off (less than 1 s empty): not Now.
        {
            const std::uint64_t close = 20000;
            const auto t = track_armed_empty_since(0, true, true, 0, close - 500);
            const BallsInput in{true, 4, true, 0, close - 1000, close - track_armed_empty_since(t, true, true, 0, close), 0};
            CHECK(balls_off_decision(in) == BallsOff::WaitArmed);
        }
    }

    // ---- Refusal statuses shown while none of ours is on go away when their reason does.
    {
        CHECK(idle_status_polled(SlotStatus::GameCheatActive) && idle_status_polled(SlotStatus::SuspendedRefused) &&
              idle_status_polled(SlotStatus::NoSaveGuard));
        CHECK(!idle_status_polled(SlotStatus::Idle) && !idle_status_polled(SlotStatus::Paused) &&
              !idle_status_polled(SlotStatus::WaitingForBalls) && !idle_status_polled(SlotStatus::PenaltyApplied) &&
              !idle_status_polled(SlotStatus::CallsOff));
        const IdleStatusInput suspended{true, 0x2 | 0x20, 0, true, 1, 0};
        CHECK(!idle_status_stale(SlotStatus::SuspendedRefused, suspended));
        auto in = suspended;
        in.flags = 0x2;  // flag cleared but static 0x220 still 1: not yet
        CHECK(!idle_status_stale(SlotStatus::SuspendedRefused, in));
        in.static_suspended = 0;
        CHECK(idle_status_stale(SlotStatus::SuspendedRefused, in));
        in.statics_ok = false;  // statics unknown: the flag alone decides
        in.static_suspended = 1;
        CHECK(idle_status_stale(SlotStatus::SuspendedRefused, in));
        CHECK(idle_status_stale(SlotStatus::SuspendedRefused, IdleStatusInput{false, 0, 0, false, 0, 0}));
        // Game cheat in the slot: stays until the slot is free.
        CHECK(!idle_status_stale(SlotStatus::GameCheatActive, IdleStatusInput{true, 0x2, 0x231DCEC9u, true, 0, 0}));
        CHECK(idle_status_stale(SlotStatus::GameCheatActive, IdleStatusInput{true, 0x2, 0, true, 0, 0}));
        // No save guard: stays while the statics fail or 0x224 / 0x220 are set.
        CHECK(!idle_status_stale(SlotStatus::NoSaveGuard, IdleStatusInput{true, 0x2, 0, false, 0, 0}));
        CHECK(!idle_status_stale(SlotStatus::NoSaveGuard, IdleStatusInput{true, 0x2, 0, true, 0, kAttackForceId}));
        CHECK(!idle_status_stale(SlotStatus::NoSaveGuard, IdleStatusInput{true, 0x2, 0, true, 1, 0}));
        CHECK(idle_status_stale(SlotStatus::NoSaveGuard, IdleStatusInput{true, 0x2, 0, true, 0, 0}));
        // Statuses of an owned cheat are never cleared by this poll.
        CHECK(!idle_status_stale(SlotStatus::Paused, IdleStatusInput{false, 0, 0, false, 0, 0}));
        CHECK(!idle_status_stale(SlotStatus::CallsOff, IdleStatusInput{false, 0, 0, false, 0, 0}));
    }

    // ---- The static resolver on fake memory.
    {
        // Root 0E8E47D1 imports c3607fd5 as record 5, statics at 0xA590, next record at 0xAA28.
        const std::vector<std::uint32_t> hashes{0, 0x08D17348u, 0x17CA1D94u, 0x48391B87u, 0xB6CB0CEBu, 0xC3607FD5u, 0xE435BF6Cu};
        const std::vector<std::uint32_t> bases{0, 0x1460, 0x7370, 0x8360, 0x8540, 0xA590, 0xAA28};
        FakeGame game;
        game.build(0x0E8E47D1u, 7, hashes, bases);
        game.memory.set<std::uint32_t>(FakeGame::kStatics + 0xA590 + 0x224, kAttackForceId);
        auto s = resolve_cheat_statics(game.memory, FakeGame::kContext, FakeGame::program(5));
        CHECK(s.ok);
        CHECK(s.record_index == 5 && s.base == 0xA590 && s.size_checked);
        CHECK(s.address(kStaticSavedId) == FakeGame::kStatics + 0xA590 + 0x224);
        CHECK(s.root == FakeGame::kRoot && s.root_hash == 0x0E8E47D1u && s.program == FakeGame::program(5));
        CHECK(resolve_cheat_statics(game.memory, FakeGame::kContext, 0).ok);
        // The record's program must be the manager's program.
        CHECK(!resolve_cheat_statics(game.memory, FakeGame::kContext, FakeGame::program(4)).ok);
        // The other root (5B5EEFFE) has c3607fd5 as record 6 at 0xB720: read at run time, not hard-coded.
        {
            FakeGame other;
            other.build(0x5B5EEFFEu, 8, {0, 0x08D17348u, 0x0E8E47D1u, 0x17CA1D94u, 0x48391B87u, 0xB6CB0CEBu, 0xC3607FD5u, 0xE435BF6Cu},
                        {0, 0x1190, 0x70A0, 0x8500, 0x94F0, 0x96D0, 0xB720, 0xBBB8});
            const auto o = resolve_cheat_statics(other.memory, FakeGame::kContext, FakeGame::program(6));
            CHECK(o.ok && o.record_index == 6 && o.address(kStaticSavedId) == FakeGame::kStatics + 0xB720 + 0x224);
        }
        // Root is c3607fd5: record 0.
        {
            FakeGame self;
            self.build(0xC3607FD5u, 3, {0, 0x08D17348u, 0x48391B87u}, {0, 0x498, 0x7000});
            const auto r = resolve_cheat_statics(self.memory, FakeGame::kContext, FakeGame::kRoot);
            CHECK(r.ok && r.record_index == 0 && r.base == 0 && r.size_checked);
            CHECK(r.address(kStaticSavedId) == FakeGame::kStatics + 0x224);
        }
        // Record missing.
        {
            FakeGame none;
            none.build(0x0E8E47D1u, 5, {0, 0x08D17348u, 0x17CA1D94u, 0x48391B87u, 0xB6CB0CEBu}, {0, 0x1460, 0x7370, 0x8360, 0x8540});
            const auto r = resolve_cheat_statics(none.memory, FakeGame::kContext, 0);
            CHECK(!r.ok && r.failure);
        }
        // Two records name c3607fd5.
        {
            FakeGame twice;
            twice.build(0x0E8E47D1u, 4, {0, 0xC3607FD5u, 0x17CA1D94u, 0xC3607FD5u}, {0, 0x1000, 0x1498, 0x2000});
            CHECK(!resolve_cheat_statics(twice.memory, FakeGame::kContext, 0).ok);
        }
        // The static size from the records is not 0x498.
        {
            FakeGame wrong;
            wrong.build(0x0E8E47D1u, 3, {0, 0xC3607FD5u, 0x17CA1D94u}, {0, 0x1000, 0x1400});
            CHECK(!resolve_cheat_statics(wrong.memory, FakeGame::kContext, 0).ok);
        }
        // c3607fd5 is the last record: accepted, size unproven.
        {
            FakeGame last;
            last.build(0x0E8E47D1u, 3, {0, 0x17CA1D94u, 0xC3607FD5u}, {0, 0x1000, 0x8000});
            const auto r = resolve_cheat_statics(last.memory, FakeGame::kContext, 0);
            CHECK(r.ok && r.record_index == 2 && !r.size_checked && r.base == 0x8000);
        }
        // Unreadable memory: statics block, context, import table, program.
        {
            FakeGame broken;
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.erase(FakeGame::kStatics);
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.erase(FakeGame::kTable);
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.erase(FakeGame::program(5));
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.erase(FakeGame::kContext);
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
            CHECK(!resolve_cheat_statics(broken.memory, 0, 0).ok);
            // A null statics pointer or an implausible import count.
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.set<std::uint64_t>(FakeGame::kContext + 0x2C0, 0);
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
            broken.build(0x0E8E47D1u, 7, hashes, bases);
            broken.memory.set<std::uint32_t>(FakeGame::kRoot + 0x144, 100000);
            CHECK(!resolve_cheat_statics(broken.memory, FakeGame::kContext, 0).ok);
        }
    }

    // ---- Favorites autostart: only the first slot-cheat favorite is started.
    {
        const bool is_slot[5]{false, true, false, true, true};
        bool keep[5]{};
        autostart_slot_filter(is_slot, keep, 5);
        CHECK(keep[0] && keep[1] && keep[2] && !keep[3] && !keep[4]);
        const bool none[3]{false, false, false};
        bool keep_none[3]{};
        autostart_slot_filter(none, keep_none, 3);
        CHECK(keep_none[0] && keep_none[1] && keep_none[2]);
        const bool first[2]{true, true};
        bool keep_first[2]{};
        autostart_slot_filter(first, keep_first, 2);
        CHECK(keep_first[0] && !keep_first[1]);
    }
    return 0;
}

// Exploding Bottles beside the others (the +76 patch). Expected bytes and offsets are copied from
// the report and the game file, not derived from the code under test.
int bottles_stack_tests() {
    using namespace builtin_cheats;

    // ---- Encoding: ED is +72 (the slot), 79 is +76, and 79 is the only byte that means +76.
    CHECK(decode_first_operand(0xED) == 72);
    CHECK(decode_first_operand(0x79) == 76);
    int seventy_six = 0;
    for (int b = 0; b < 256; ++b)
        if (decode_first_operand(static_cast<std::uint8_t>(b)) == 76) ++seventy_six;
    CHECK(seventy_six == 1);
    CHECK(kManagerSlotOffset == 0x50);
    CHECK(kManagerBottlesFieldOffset == 0x54);
    CHECK(kBottlesCheckOffset == 0x6762Fu);
    CHECK(kBottlesPatchOffset == 0x67631u);
    CHECK(kBottlesWindowOffset + kBottlesWindowPatchIndex == 0x67631u);
    CHECK(kProgramCodeOffset == 0xE8 && kProgramCodeSizeOffset == 0xF8);
    // The window holds the Bottles ID twice (push.i32 before f_042c5a and before the compare).
    {
        int ids = 0;
        for (std::size_t i = 0; i + 6 <= kBottlesWindow.size(); ++i)
            if (kBottlesWindow[i] == 0xF6 && kBottlesWindow[i + 1] == 0xC2 && kBottlesWindow[i + 2] == 0x50 &&
                kBottlesWindow[i + 3] == 0x80 && kBottlesWindow[i + 4] == 0x45 && kBottlesWindow[i + 5] == 0xBF)
                ++ids;
        CHECK(ids == 2);
    }

    // ---- The instruction bytes.
    CHECK(classify_patch_site(0x89, 0x82, 0xED) == PatchSite::Original);
    CHECK(classify_patch_site(0x89, 0x82, 0x79) == PatchSite::Patched);
    CHECK(classify_patch_site(0x89, 0x82, 0xEE) == PatchSite::Foreign);
    CHECK(classify_patch_site(0x89, 0x82, 0x00) == PatchSite::Foreign);
    CHECK(classify_patch_site(0x88, 0x82, 0xED) == PatchSite::Foreign);
    CHECK(classify_patch_site(0x89, 0x83, 0x79) == PatchSite::Foreign);

    // ---- The window around it.
    {
        auto w = kBottlesWindow;
        CHECK(bottles_window_matches(w.data(), w.size()));
        w[kBottlesWindowPatchIndex] = 0x79;
        CHECK(bottles_window_matches(w.data(), w.size()));
        w[kBottlesWindowPatchIndex] = 0xEE;
        CHECK(!bottles_window_matches(w.data(), w.size()));
        w = kBottlesWindow;
        w[0] ^= 1;
        CHECK(!bottles_window_matches(w.data(), w.size()));
        w = kBottlesWindow;
        w[kBottlesWindow.size() - 1] ^= 0x80;
        CHECK(!bottles_window_matches(w.data(), w.size()));
        w = kBottlesWindow;
        w[kBottlesWindowPatchIndex - 1] = 0x83;  // opcode byte
        CHECK(!bottles_window_matches(w.data(), w.size()));
        CHECK(!bottles_window_matches(kBottlesWindow.data(), kBottlesWindow.size() - 1));
        CHECK(!bottles_window_matches(nullptr, kBottlesWindow.size()));
    }

    // ---- Patch decision.
    CHECK(patch_step(PatchSite::Original, true) == PatchStep::Apply);
    CHECK(patch_step(PatchSite::Patched, true) == PatchStep::Keep);
    CHECK(patch_step(PatchSite::Foreign, true) == PatchStep::Refuse);
    CHECK(patch_step(PatchSite::Original, false) == PatchStep::Keep);
    CHECK(patch_step(PatchSite::Patched, false) == PatchStep::Restore);
    CHECK(patch_step(PatchSite::Foreign, false) == PatchStep::Refuse);

    // ---- +76.
    CHECK(bottles_field_usable(0));
    CHECK(bottles_field_usable(0xD53A84B1u));
    CHECK(!bottles_field_usable(1));
    CHECK(!bottles_field_usable(0x32A32690u));
    CHECK(!bottles_field_usable(0xFFFFFFFFu));
    CHECK(bottles_field_target(true, true, false, true) == 0xD53A84B1u);
    CHECK(bottles_field_target(false, true, false, true) == 0);
    CHECK(bottles_field_target(true, false, false, true) == 0);
    CHECK(bottles_field_target(true, true, true, true) == 0);
    CHECK(bottles_field_target(true, true, false, false) == 0);
    CHECK(cheats_suspended(0x22, false, 0));
    CHECK(cheats_suspended(0x02, true, 1));
    CHECK(!cheats_suspended(0x02, false, 1));  // an unresolved static says nothing
    CHECK(!cheats_suspended(0x02, true, 0));

    // ---- Page protection.
    CHECK(code_protect_plan(0x1000, 0x04).plan == ProtectPlan::Direct);
    CHECK(code_protect_plan(0x1000, 0x08).plan == ProtectPlan::Direct);
    CHECK(code_protect_plan(0x1000, 0x40).plan == ProtectPlan::Direct);
    CHECK(code_protect_plan(0x1000, 0x80).plan == ProtectPlan::Direct);
    CHECK(code_protect_plan(0x1000, 0x02).plan == ProtectPlan::Change && code_protect_plan(0x1000, 0x02).temporary == 0x04);
    CHECK(code_protect_plan(0x1000, 0x20).plan == ProtectPlan::Change && code_protect_plan(0x1000, 0x20).temporary == 0x40);
    CHECK(code_protect_plan(0x1000, 0x01).plan == ProtectPlan::Refuse);
    CHECK(code_protect_plan(0x1000, 0x10).plan == ProtectPlan::Refuse);
    CHECK(code_protect_plan(0x1000, 0x104).plan == ProtectPlan::Refuse);  // guard page
    CHECK(code_protect_plan(0x2000, 0x04).plan == ProtectPlan::Refuse);  // reserved, not committed
    CHECK(code_protect_plan(0x10000, 0x04).plan == ProtectPlan::Refuse); // free

    // ---- Refusals: which ones switch Bottles back to the slot for the session.
    CHECK(!stack_refusal_permanent(StackRefusal::None));
    CHECK(!stack_refusal_permanent(StackRefusal::NoManager));
    CHECK(!stack_refusal_permanent(StackRefusal::Inactive));
    CHECK(!stack_refusal_permanent(StackRefusal::Suspended));
    CHECK(stack_refusal_permanent(StackRefusal::CodeUnreadable));
    CHECK(stack_refusal_permanent(StackRefusal::ProgramMismatch));
    CHECK(stack_refusal_permanent(StackRefusal::CodeMismatch));
    CHECK(stack_refusal_permanent(StackRefusal::SiteForeign));
    CHECK(stack_refusal_permanent(StackRefusal::FieldForeign));

    // ---- One round.
    StackInput base;
    base.wanted = true;
    base.first_on = true;
    base.manager_valid = true;
    base.flags = 0x02;
    base.field = 0;
    base.code_read = true;
    base.program_hash = 0xC3607FD5u;
    base.code_size = 0x9EF30u;
    base.window = kBottlesWindow;
    base.statics_ok = true;
    base.static_suspended = 0;
    auto patched = [](StackInput in) { in.window[kBottlesWindowPatchIndex] = 0x79; return in; };
    {   // First on: +76 = ID, byte -> 79.
        const auto p = plan_stack_round(base);
        CHECK(p.refusal == StackRefusal::None && p.site == PatchSite::Original && p.patch == PatchStep::Apply);
        CHECK(p.write_field && p.field_value == 0xD53A84B1u && p.writes());
    }
    {   // In place: nothing to do.
        auto in = patched(base);
        in.first_on = false;
        in.field = 0xD53A84B1u;
        const auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::None && p.patch == PatchStep::Keep && !p.write_field && !p.writes());
    }
    {   // "Already ours" at the first look: the byte reads 79 and +76 holds our ID.
        auto in = patched(base);
        in.field = 0xD53A84B1u;
        const auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::None && p.site == PatchSite::Patched && !p.writes());
    }
    {   // Manager replaced (new session): +76 is 0 again.
        auto in = patched(base);
        in.first_on = false;
        const auto p = plan_stack_round(in);
        CHECK(p.patch == PatchStep::Keep && p.write_field && p.field_value == 0xD53A84B1u);
    }
    {   // Program reloaded: the byte reads ED again while +76 still holds the ID.
        auto in = base;
        in.first_on = false;
        in.field = 0xD53A84B1u;
        const auto p = plan_stack_round(in);
        CHECK(p.patch == PatchStep::Apply && !p.write_field);
    }
    {   // Suspension (flag 0x20) while ours: +76 -> 0, the byte stays.
        auto in = patched(base);
        in.first_on = false;
        in.field = 0xD53A84B1u;
        in.flags = 0x22;
        auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::None && p.suspended && p.patch == PatchStep::Keep);
        CHECK(p.write_field && p.field_value == 0);
        // Suspension from static 0x220 alone.
        in.flags = 0x02;
        in.static_suspended = 1;
        p = plan_stack_round(in);
        CHECK(p.suspended && p.write_field && p.field_value == 0);
        // Still suspended, +76 already 0: nothing.
        in.field = 0;
        p = plan_stack_round(in);
        CHECK(!p.writes());
        // The suspension ended: the ID comes back.
        in.static_suspended = 0;
        p = plan_stack_round(in);
        CHECK(!p.suspended && p.write_field && p.field_value == 0xD53A84B1u);
    }
    {   // Switching on during a suspension is refused, nothing is written.
        auto in = base;
        in.flags = 0x22;
        const auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::Suspended && !p.writes());
    }
    {   // Cheat system not active: the caller activates it first.
        auto in = base;
        in.flags = 0;
        const auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::Inactive && !p.writes());
    }
    {   // No manager.
        auto in = base;
        in.manager_valid = false;
        const auto p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::NoManager && !p.writes());
    }
    {   // +76 holds something else: never touched, permanent.
        for (const std::uint32_t value : {0x12345678u, 0x32A32690u, 1u}) {
            auto in = base;
            in.field = value;
            const auto p = plan_stack_round(in);
            CHECK(p.refusal == StackRefusal::FieldForeign && !p.writes());
        }
    }
    {   // The code is not what we know: permanent, nothing written.
        auto in = base;
        in.window[kBottlesWindowPatchIndex] = 0xEE;
        auto p = plan_stack_round(in);
        CHECK(stack_refusal_permanent(p.refusal) && !p.writes());
        in = base;
        in.window[3] ^= 0x10;
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::CodeMismatch && !p.writes());
        in = base;
        in.program_hash = 0x17CA1D94u;
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::ProgramMismatch && !p.writes());
        in = base;
        in.code_read = false;
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::CodeUnreadable && !p.writes());
        in = base;
        in.code_size = 0x67630u;  // the window would run past the code
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::CodeMismatch && !p.writes());
    }
    // ---- Off (and the trainer's close).
    StackInput off = patched(base);
    off.wanted = false;
    off.first_on = false;
    off.field = 0xD53A84B1u;
    {
        auto p = plan_stack_round(off);
        CHECK(p.refusal == StackRefusal::None && p.patch == PatchStep::Restore && p.write_field && p.field_value == 0);
        auto in = base;
        in.wanted = false;
        p = plan_stack_round(in);
        CHECK(!p.writes());
        // Suspended: the same (0 is always safe).
        in = off;
        in.flags = 0x22;
        p = plan_stack_round(in);
        CHECK(p.patch == PatchStep::Restore && p.write_field && p.field_value == 0);
        // Code changed: the byte is not touched, +76 still goes to 0.
        in = off;
        in.window[0] ^= 1;
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::CodeMismatch && p.patch == PatchStep::Keep && p.write_field && p.field_value == 0);
        // +76 foreign: the byte is put back, +76 is left alone.
        in = off;
        in.field = 0x12345678u;
        p = plan_stack_round(in);
        CHECK(p.refusal == StackRefusal::FieldForeign && p.patch == PatchStep::Restore && !p.write_field);
        // No manager (lost, or closing): the byte is still put back.
        in = off;
        in.manager_valid = false;
        p = plan_stack_round(in);
        CHECK(p.patch == PatchStep::Restore && !p.write_field);
        // Inactive cheat system: still cleaned.
        in = off;
        in.flags = 0;
        p = plan_stack_round(in);
        CHECK(p.patch == PatchStep::Restore && p.write_field);
    }

    // ---- The exclusion rule.
    const SlotCheat all[4]{SlotCheat::AttackForce, SlotCheat::VehicleForce, SlotCheat::ExplodingBalls,
                           SlotCheat::ExplodingBottles};
    for (const auto a : all) {
        CHECK(!slot_cheats_conflict(a, a, true) && !slot_cheats_conflict(a, a, false));
        CHECK(!slot_cheats_conflict(a, SlotCheat::None, true) && !slot_cheats_conflict(SlotCheat::None, a, false));
        for (const auto b : all) {
            if (a == b) continue;
            const bool bottles = a == SlotCheat::ExplodingBottles || b == SlotCheat::ExplodingBottles;
            CHECK(slot_cheats_conflict(a, b, true) == !bottles);  // the patch: Bottles beside any one
            CHECK(slot_cheats_conflict(a, b, false));              // fallback: all four exclude each other
        }
    }
    CHECK(!slot_cheat_exclusive(SlotCheat::ExplodingBottles, true));
    CHECK(slot_cheat_exclusive(SlotCheat::ExplodingBottles, false));
    CHECK(!slot_cheat_exclusive(SlotCheat::None, false));

    // ---- Autostart: Bottles starts together with the first of the other three; in the fallback
    // it is one of the four again.
    {
        const SlotCheat favorites[4]{SlotCheat::ExplodingBottles, SlotCheat::VehicleForce, SlotCheat::AttackForce,
                                     SlotCheat::None};
        bool is_slot[4]{}, keep[4]{};
        for (int i = 0; i < 4; ++i) is_slot[i] = slot_cheat_exclusive(favorites[i], true);
        autostart_slot_filter(is_slot, keep, 4);
        CHECK(keep[0] && keep[1] && !keep[2] && keep[3]);
        for (int i = 0; i < 4; ++i) is_slot[i] = slot_cheat_exclusive(favorites[i], false);
        autostart_slot_filter(is_slot, keep, 4);
        CHECK(keep[0] && !keep[1] && !keep[2] && keep[3]);
    }

    // ---- Code writes off for the session (a protection restore failed).
    {
        auto in = base;
        in.code_writes_allowed = false;
        auto p = plan_stack_round(in);  // on needs the byte: refused, permanent, nothing written
        CHECK(p.refusal == StackRefusal::CodeWritesOff && stack_refusal_permanent(p.refusal) && !p.writes());
        in = patched(base);
        in.code_writes_allowed = false;
        p = plan_stack_round(in);       // already patched: +76 may still be managed
        CHECK(p.refusal == StackRefusal::None && p.patch == PatchStep::Keep && p.write_field);
        in = off;
        in.code_writes_allowed = false;
        p = plan_stack_round(in);       // off: the byte is left, +76 still goes to 0
        CHECK(p.patch == PatchStep::Keep && p.write_field && p.field_value == 0);
        CHECK(plan_stack_round(base).code_ok);
        auto bad = base;
        bad.window[5] ^= 1;
        CHECK(!plan_stack_round(bad).code_ok);
    }

    // ---- When an off is done: only a read confirms it.
    {
        const std::uint32_t id = 0xD53A84B1u;
        CHECK(bottles_off_confirmed({true, true, 0xED, true, 0}));
        CHECK(bottles_off_confirmed({true, true, 0xED, false, 0}));        // byte back, +76 unread
        CHECK(bottles_off_confirmed({true, true, 0xED, true, id}));        // byte back, +76 still ID: check reads the slot
        CHECK(bottles_off_confirmed({true, true, 0x79, true, 0}));         // +76 cleared, byte left
        CHECK(bottles_off_confirmed({false, false, 0, true, 0}));          // code unreadable, +76 cleared
        CHECK(!bottles_off_confirmed({false, false, 0, false, 0}));        // nothing read: not done
        CHECK(!bottles_off_confirmed({true, false, 0, false, 0}));
        CHECK(!bottles_off_confirmed({true, true, 0x79, true, id}));       // still live
        CHECK(!bottles_off_confirmed({true, true, 0x79, false, 0}));       // byte 79, +76 unread
        CHECK(!bottles_off_confirmed({false, true, 0xED, false, 0}));      // ED in code that is not ours proves nothing
        CHECK(bottles_off_done({true, true, 0xED, true, 0}, false, false));
        CHECK(bottles_off_done({true, true, 0xED, true, 0}, true, true));
        CHECK(!bottles_off_done({true, true, 0xED, true, 0}, true, false)); // protection not restored: not clean
        CHECK(!bottles_off_done({false, false, 0, false, 0}, false, false));

        // Live and stuck.
        CHECK(bottles_effect_live({true, true, 0x79, true, id}));
        CHECK(!bottles_effect_live({true, true, 0xED, true, id}));
        CHECK(!bottles_effect_live({true, true, 0x79, true, 0}));
        CHECK(!bottles_effect_live({true, true, 0x79, false, id}));       // +76 not validated: not known
        CHECK(!bottles_effect_live({false, true, 0x79, true, id}));       // code not ours: not known
        CHECK(bottles_cleanup_possible(true, true, true));
        CHECK(bottles_cleanup_possible(true, false, true));
        CHECK(bottles_cleanup_possible(true, true, false));
        CHECK(!bottles_cleanup_possible(true, false, false));
        CHECK(!bottles_cleanup_possible(false, true, true));
        CHECK(bottles_shown_stuck({true, true, 0x79, true, id}, false));
        CHECK(!bottles_shown_stuck({true, true, 0x79, true, id}, true));
        CHECK(!bottles_shown_stuck({true, true, 0xED, true, 0}, false));
        CHECK(!bottles_shown_stuck({false, false, 0, false, 0}, false)); // unknown is not shown as on
    }

    // ---- What a refusal leads to.
    {
        CHECK(bottles_fallback_action(StackRefusal::None, true, false) == FallbackAction::None);
        for (const auto transient : {StackRefusal::NoManager, StackRefusal::Inactive, StackRefusal::Suspended}) {
            CHECK(bottles_fallback_action(transient, false, false) == FallbackAction::None);
            CHECK(bottles_fallback_action(transient, true, true) == FallbackAction::None);
        }
        for (const auto permanent : {StackRefusal::CodeUnreadable, StackRefusal::ProgramMismatch, StackRefusal::CodeMismatch,
                                     StackRefusal::SiteForeign, StackRefusal::FieldForeign, StackRefusal::CodeWritesOff}) {
            CHECK(bottles_fallback_action(permanent, false, false) == FallbackAction::RecheckLocked);  // outside: look again
            CHECK(bottles_fallback_action(permanent, false, true) == FallbackAction::RecheckLocked);
            CHECK(bottles_fallback_action(permanent, true, false) == FallbackAction::ToSlot);
            CHECK(bottles_fallback_action(permanent, true, true) == FallbackAction::Untick);
        }
    }
    return 0;
}

// Review fixes for the force pair: independent literals, the touched lifecycle, the cheap keep
// check, unreadable code as a passing state, and the stuck readout.
int force_pair_review_tests() {
    using namespace builtin_cheats;

    // ---- Independent literals (report section 9), not the header's own constants.
    {
        const std::uint8_t vf[4]{0x12, 0x8B, 0x69, 0x08};
        const std::uint8_t af[4]{0x55, 0x6A, 0xE8, 0x0C};
        const std::uint32_t push[3]{0x67A2B, 0x680A1, 0x68384};
        const std::uint32_t window[3]{0x67A14, 0x6808A, 0x6836D};
        const std::uint32_t operand[3]{0x67A2D, 0x680A3, 0x68386};
        for (std::size_t i = 0; i < 4; ++i) CHECK(kForceOperandVf[i] == vf[i] && kForceOperandAf[i] == af[i]);
        CHECK(decode_i32_operand(vf) == 0xE6B6334Bu);
        CHECK(decode_i32_operand(af) == 0x32A32690u);
        CHECK(kForceSiteCount == 3 && kForcePatchSize == 4);
        for (std::size_t s = 0; s < 3; ++s) {
            const auto& site = kForceSites[s];
            CHECK(site.push_offset == push[s]);
            CHECK(site.window_offset == window[s]);
            CHECK(site.patch_index() == 25);
            CHECK(site.patch_offset() == operand[s]);
            CHECK(site.window_offset + 25 == operand[s]);
            CHECK(site.window[23] == 0xF6 && site.window[24] == 0xC2);  // push.i32
            for (std::size_t i = 0; i < 4; ++i) CHECK(site.window[25 + i] == vf[i]);
            CHECK(classify_force_operand(site.window.data() + 25) == ForceOperand::Vf);
        }
        CHECK(classify_force_operand(af) == ForceOperand::Af);
        const std::uint8_t other[4]{0x12, 0x8B, 0x69, 0x09};
        CHECK(classify_force_operand(other) == ForceOperand::Other);
        CHECK(classify_force_operand(nullptr) == ForceOperand::Other);
    }

    // ---- The touched lifecycle (pair_touched_after).
    using Ops = std::array<ForceOperand, kForceSiteCount>;
    constexpr auto V = ForceOperand::Vf;
    constexpr auto A = ForceOperand::Af;
    constexpr auto O = ForceOperand::Other;
    auto residue = [](bool before, bool wrote, bool read, Ops ops, bool changed = false, bool vehicle = false) {
        PairResidue r;
        r.previously_touched = before;
        r.wrote_code = wrote;
        r.operands_read = read;
        r.operands = ops;
        r.program_changed = changed;
        r.vehicle_pending = vehicle;
        return r;
    };
    // Refused before any write: nothing is left, whatever the code reads (foreign code included),
    // so Attack Force or Vehicle Force alone (and AF's resume) is not held back.
    CHECK(!pair_touched_after(residue(false, false, true, Ops{V, V, V})));
    CHECK(!pair_touched_after(residue(false, false, true, Ops{O, O, O})));
    CHECK(!pair_touched_after(residue(false, false, true, Ops{V, O, V})));
    CHECK(!pair_touched_after(residue(false, false, false, Ops{O, O, O})));  // unreadable, never written
    CHECK(!pair_touched_after(residue(false, false, true, Ops{V, V, V}, false, true)));  // +180 is not ours
    // An AF operand acts as the patch, whoever wrote it.
    CHECK(pair_touched_after(residue(false, false, true, Ops{V, A, V})));
    CHECK(pair_touched_after(residue(false, false, true, Ops{A, A, A}, true)));
    // A partial write rolled back: all VF again -> nothing left; a rollback that failed -> kept.
    CHECK(!pair_touched_after(residue(false, true, true, Ops{V, V, V})));
    CHECK(pair_touched_after(residue(false, true, true, Ops{A, V, V})));
    CHECK(pair_touched_after(residue(false, true, true, Ops{V, O, V})));  // a half write may be there
    CHECK(pair_touched_after(residue(false, true, false, Ops{O, O, O})));  // could not read back
    // Foreign or unreadable code after a successful patch: kept while the patch may still exist.
    CHECK(pair_touched_after(residue(true, false, true, Ops{O, O, O})));
    CHECK(pair_touched_after(residue(true, false, false, Ops{O, O, O})));
    CHECK(pair_touched_after(residue(true, false, true, Ops{A, A, A})));
    CHECK(!pair_touched_after(residue(true, false, true, Ops{V, V, V})));  // put back
    CHECK(pair_touched_after(residue(true, false, true, Ops{V, V, V}, false, true)));  // +180 still set
    // Program reloaded (program or code base changed): the patched code is gone.
    CHECK(!pair_touched_after(residue(true, false, true, Ops{O, O, O}, true)));
    CHECK(!pair_touched_after(residue(true, false, false, Ops{O, O, O}, true)));
    CHECK(!pair_touched_after(residue(true, true, false, Ops{O, O, O}, true)));
    CHECK(pair_touched_after(residue(true, false, true, Ops{O, O, O}, true, true)));  // +180 still ours
    // The gate follows it: open when nothing is left, closed while something may be.
    CHECK(!pair_blocks_slot_on(SlotCheat::AttackForce, pair_touched_after(residue(false, false, true, Ops{O, O, O})), false));
    CHECK(!pair_blocks_slot_on(SlotCheat::VehicleForce, pair_touched_after(residue(false, false, true, Ops{O, O, O})), false));
    CHECK(pair_blocks_slot_on(SlotCheat::AttackForce, pair_touched_after(residue(true, false, true, Ops{O, O, O})), false));
    CHECK(!pair_blocks_slot_on(SlotCheat::AttackForce, pair_touched_after(residue(true, false, true, Ops{O, O, O}, true)), false));

    // ---- The cheap keep check: same program and all three AF, else a locked round.
    CHECK(pair_keep_ok(true, true, Ops{A, A, A}));
    CHECK(!pair_keep_ok(false, true, Ops{A, A, A}));  // reloaded or moved
    CHECK(!pair_keep_ok(true, false, Ops{A, A, A}));
    CHECK(!pair_keep_ok(true, true, Ops{A, V, A}));
    CHECK(!pair_keep_ok(true, true, Ops{A, A, O}));

    // ---- Unreadable code passes unless it lasts.
    CHECK(track_code_unreadable(0, true, 5000) == 0);
    CHECK(track_code_unreadable(0, false, 5000) == 5000);
    CHECK(track_code_unreadable(5000, false, 9000) == 5000);
    CHECK(track_code_unreadable(5000, true, 9000) == 0);
    CHECK(track_code_unreadable(0, false, 0) == 1);
    CHECK(!code_unreadable_long(0, 1000000));
    CHECK(!code_unreadable_long(5000, 5000 + kCodeUnreadablePermanentMs - 1));
    CHECK(code_unreadable_long(5000, 5000 + kCodeUnreadablePermanentMs));
    CHECK(!code_unreadable_long(5000, 4000));  // clock before the start: not long
    CHECK(pair_fallback_action(PairRefusal::CodeUnreadable, true, false) == PairFallback::None);
    CHECK(pair_fallback_action(PairRefusal::CodeUnreadable, true, true) == PairFallback::Untick);
    CHECK(pair_fallback_action(PairRefusal::CodeMismatch, true, false) == PairFallback::Untick);  // readable mismatch
    CHECK(pair_fallback_action(PairRefusal::ProgramMismatch, true, false) == PairFallback::Untick);
    CHECK(bottles_fallback_action(StackRefusal::CodeUnreadable, true, false, false) == FallbackAction::None);
    CHECK(bottles_fallback_action(StackRefusal::CodeUnreadable, true, false, true) == FallbackAction::ToSlot);
    CHECK(bottles_fallback_action(StackRefusal::SiteForeign, true, true, false) == FallbackAction::Untick);

    // ---- The stuck readout.
    CHECK(pair_shown_stuck(true, true, false));
    CHECK(!pair_shown_stuck(true, true, true));    // cleanup still possible: it is retried
    CHECK(!pair_shown_stuck(false, true, false));  // no AF operand: Vehicle Force does not act
    CHECK(!pair_shown_stuck(true, false, false));  // AF not in the slot: nothing acts
    return 0;
}

// Attack Force and Vehicle Force together. Expected byte values are copied from the game files
// (re-kit report section 9), not derived from the code under test.
int force_pair_tests() {
    using namespace builtin_cheats;

    // ---- Encoding: the stored operands are the two IDs, and only the patch bytes differ.
    CHECK(decode_i32_operand(kForceOperandVf.data()) == 0xE6B6334Bu);
    CHECK(decode_i32_operand(kForceOperandAf.data()) == 0x32A32690u);
    {
        const std::uint8_t bottles_id[4]{0x50, 0x80, 0x45, 0xBF};  // from the Bottles window
        CHECK(decode_i32_operand(bottles_id) == 0xD53A84B1u);
    }
    CHECK(kManagerVehicleOffset == 0xBC && kManagerVehicleSize == 16);
    CHECK(kManagerVehicleOffset + kManagerVehicleSize <= 8 + 196);  // ends before AF's +196
    CHECK(kManagerVehicleOffset >= kManagerBottlesFieldOffset + 4);
    const std::uint32_t pushes[3]{0x67A2Bu, 0x680A1u, 0x68384u};
    for (std::size_t s = 0; s < kForceSiteCount; ++s) {
        const auto& site = kForceSites[s];
        CHECK(site.push_offset == pushes[s]);
        CHECK(site.patch_index() == 25);
        CHECK(site.size <= kForceWindowMax);
        const auto p = site.patch_index();
        // push.i32 (F6 C2) with the VF operand, then ldthis.i32 +72 (89 82 ED).
        CHECK(site.window[p - 2] == 0xF6 && site.window[p - 1] == 0xC2);
        for (std::size_t i = 0; i < kForcePatchSize; ++i) CHECK(site.window[p + i] == kForceOperandVf[i]);
        CHECK(site.window[p + 4] == 0x89 && site.window[p + 5] == 0x82 && site.window[p + 6] == 0xED);
        CHECK(decode_first_operand(site.window[p + 6]) == 72);
        // The first push (the argument of f_042c5a) is VF too, and it is not the patched one.
        CHECK(site.window[0] == 0x7A && site.window[2] == 0xF6 && site.window[3] == 0xC2);
        for (std::size_t i = 0; i < kForcePatchSize; ++i) CHECK(site.window[4 + i] == kForceOperandVf[i]);
        CHECK(p != 4);
        // Not the Bottles check, not the Balls check of f_0679fb at 0x67A61, nothing past the code.
        CHECK(site.window_offset >= kBottlesWindowOffset + kBottlesWindow.size() ||
              site.end() <= kBottlesWindowOffset);
        CHECK(!(0x67A61u >= site.window_offset && 0x67A61u < site.end()));
        CHECK(site.end() < 0x9EF30u);  // c3607fd5's code size
    }
    CHECK(force_sites_end() == 0x68395u);
    for (std::size_t a = 0; a < kForceSiteCount; ++a)
        for (std::size_t b = a + 1; b < kForceSiteCount; ++b)
            CHECK(kForceSites[a].end() <= kForceSites[b].window_offset || kForceSites[b].end() <= kForceSites[a].window_offset);

    // ---- Classifying a window.
    for (const auto& site : kForceSites) {
        auto w = site.window;
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Original);
        for (std::size_t i = 0; i < kForcePatchSize; ++i) w[site.patch_index() + i] = kForceOperandAf[i];
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Patched);
        w[site.patch_index() + 3] = kForceOperandVf[3];  // half and half
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Foreign);
        w = site.window;
        w[0] ^= 1;
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Foreign);
        w = site.window;
        w[site.size - 1] ^= 0x10;
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Foreign);
        w = site.window;
        w[4] = kForceOperandAf[0];  // the f_042c5a argument changed: not our code
        CHECK(classify_force_site(site, w.data(), site.size) == ForceSiteState::Foreign);
        w = site.window;
        CHECK(classify_force_site(site, w.data(), site.size - 1) == ForceSiteState::Foreign);
        CHECK(classify_force_site(site, nullptr, site.size) == ForceSiteState::Foreign);
    }
    // The three windows are different code (the brfalse targets differ): never mixed up.
    CHECK(classify_force_site(kForceSites[0], kForceSites[1].window.data(), kForceSites[0].size) == ForceSiteState::Foreign);
    CHECK(classify_force_site(kForceSites[1], kForceSites[2].window.data(), kForceSites[1].size) == ForceSiteState::Foreign);
    CHECK(classify_force_site(kForceSites[2], kForceSites[1].window.data(), kForceSites[2].size) == ForceSiteState::Foreign);

    CHECK(force_patch_step(ForceSiteState::Original, true) == PatchStep::Apply);
    CHECK(force_patch_step(ForceSiteState::Patched, true) == PatchStep::Keep);
    CHECK(force_patch_step(ForceSiteState::Original, false) == PatchStep::Keep);
    CHECK(force_patch_step(ForceSiteState::Patched, false) == PatchStep::Restore);
    CHECK(force_patch_step(ForceSiteState::Foreign, true) == PatchStep::Refuse);
    CHECK(force_patch_step(ForceSiteState::Foreign, false) == PatchStep::Refuse);

    // ---- Planning a round.
    PairInput base;
    base.wanted = true;
    base.manager_valid = true;
    base.flags = kManagerActiveBit;
    base.slot = kAttackForceId;
    base.vehicle_read = true;
    base.code_read = true;
    base.program_hash = kCheatsProgramHash;
    base.code_size = 0x9EF30u;
    for (std::size_t s = 0; s < kForceSiteCount; ++s)
        std::copy(kForceSites[s].window.begin(), kForceSites[s].window.end(), base.windows[s].begin());
    base.statics_ok = true;
    auto patch = [](PairInput in, std::size_t s) {
        for (std::size_t i = 0; i < kForcePatchSize; ++i) in.windows[s][kForceSites[s].patch_index() + i] = kForceOperandAf[i];
        return in;
    };
    auto all_patched = [&](PairInput in) { return patch(patch(patch(in, 0), 1), 2); };
    auto steps_are = [](const PairPlan& p, PatchStep a, PatchStep b, PatchStep c) {
        return p.steps[0] == a && p.steps[1] == b && p.steps[2] == c;
    };
    {
        auto p = plan_pair_round(base);
        CHECK(p.refusal == PairRefusal::None && p.code_ok && p.writes() && !p.clear_vehicle);
        CHECK(steps_are(p, PatchStep::Apply, PatchStep::Apply, PatchStep::Apply));
        p = plan_pair_round(all_patched(base));
        CHECK(p.refusal == PairRefusal::None && !p.writes());
        p = plan_pair_round(patch(base, 1));  // one left from an earlier round: only the others
        CHECK(p.refusal == PairRefusal::None && steps_are(p, PatchStep::Apply, PatchStep::Keep, PatchStep::Apply));
    }
    {
        // On is refused, with nothing written, for every failed check.
        auto expect = [&](PairInput in, PairRefusal refusal) {
            const auto p = plan_pair_round(in);
            return p.refusal == refusal && !p.writes();
        };
        auto in = base;
        in.manager_valid = false;
        CHECK(expect(in, PairRefusal::NoManager));
        in = base;
        in.slot = 0;
        CHECK(expect(in, PairRefusal::NotAttackForce));
        in.slot = kVehicleForceId;
        CHECK(expect(in, PairRefusal::NotAttackForce));
        in.slot = kExplodingBallsId;
        CHECK(expect(in, PairRefusal::NotAttackForce));
        in = base;
        in.flags = 0;
        CHECK(expect(in, PairRefusal::Inactive));
        in = base;
        in.flags |= kManagerSuspendedBit;
        CHECK(expect(in, PairRefusal::Suspended));
        in = base;
        in.static_suspended = 1;
        CHECK(expect(in, PairRefusal::Suspended));
        in.statics_ok = false;  // an unresolved static does not count
        CHECK(plan_pair_round(in).refusal == PairRefusal::None);
        in = base;
        in.code_read = false;
        CHECK(expect(in, PairRefusal::CodeUnreadable));
        in = base;
        in.program_hash = 0x17CA1D94u;
        CHECK(expect(in, PairRefusal::ProgramMismatch));
        in = base;
        in.code_size = 0x68000u;
        CHECK(expect(in, PairRefusal::CodeMismatch));
        for (std::size_t s = 0; s < kForceSiteCount; ++s) {
            in = base;
            in.windows[s][10] ^= 1;
            CHECK(expect(in, PairRefusal::CodeMismatch));
            in = base;
            in.windows[s][kForceSites[s].patch_index()] = 0;
            CHECK(expect(in, PairRefusal::CodeMismatch));
        }
        in = base;
        in.code_writes_allowed = false;
        CHECK(expect(in, PairRefusal::CodeWritesOff));
        CHECK(pair_refusal_permanent(PairRefusal::CodeWritesOff));
        in = all_patched(base);
        in.code_writes_allowed = false;  // already in place: nothing to write, still on
        CHECK(plan_pair_round(in).refusal == PairRefusal::None);
    }
    {
        // Off.
        auto off = all_patched(base);
        off.wanted = false;
        off.vehicle_set = true;
        auto p = plan_pair_round(off);
        CHECK(p.refusal == PairRefusal::None && steps_are(p, PatchStep::Restore, PatchStep::Restore, PatchStep::Restore));
        CHECK(p.clear_vehicle);                     // AF stays: +180 zeroed as Vehicle Force's off does
        off.slot = 0;
        CHECK(plan_pair_round(off).clear_vehicle);  // suspended or AF off
        off.slot = kExplodingBallsId;
        CHECK(plan_pair_round(off).clear_vehicle);
        off.slot = kVehicleForceId;                 // Vehicle Force itself holds the slot: +180 is its own
        CHECK(!plan_pair_round(off).clear_vehicle);
        off.slot = kAttackForceId;
        off.vehicle_set = false;                    // nothing to zero
        CHECK(!plan_pair_round(off).clear_vehicle);
        off.vehicle_set = true;
        off.vehicle_read = false;
        CHECK(!plan_pair_round(off).clear_vehicle);
        // Off while suspended still puts everything back.
        auto in = off;
        in.vehicle_read = true;
        in.flags |= kManagerSuspendedBit;
        in.slot = 0;
        p = plan_pair_round(in);
        CHECK(p.refusal == PairRefusal::None && p.clear_vehicle && steps_are(p, PatchStep::Restore, PatchStep::Restore, PatchStep::Restore));
        // Without a manager (lost, or the close): the code is still put back through the program.
        in = off;
        in.manager_valid = false;
        p = plan_pair_round(in);
        CHECK(!p.clear_vehicle && steps_are(p, PatchStep::Restore, PatchStep::Restore, PatchStep::Restore));
        // One site already back: only the others.
        in = patch(patch(base, 0), 2);
        in.wanted = false;
        p = plan_pair_round(in);
        CHECK(steps_are(p, PatchStep::Restore, PatchStep::Keep, PatchStep::Restore));
        // Code that is not ours: never written, +180 still zeroed.
        in = off;
        in.vehicle_read = true;
        in.windows[1][0] ^= 1;
        p = plan_pair_round(in);
        CHECK(p.refusal == PairRefusal::CodeMismatch && p.clear_vehicle &&
              steps_are(p, PatchStep::Keep, PatchStep::Keep, PatchStep::Keep));
        in = off;
        in.vehicle_read = true;
        in.code_read = false;
        p = plan_pair_round(in);
        CHECK(p.refusal == PairRefusal::CodeUnreadable && p.clear_vehicle && steps_are(p, PatchStep::Keep, PatchStep::Keep, PatchStep::Keep));
        // Code writes off: the code is left (refusal says why), +180 still zeroed.
        in = off;
        in.vehicle_read = true;
        in.code_writes_allowed = false;
        p = plan_pair_round(in);
        CHECK(p.refusal == PairRefusal::CodeWritesOff && p.clear_vehicle &&
              steps_are(p, PatchStep::Keep, PatchStep::Keep, PatchStep::Keep));
        // Already off: nothing to write.
        in = base;
        in.wanted = false;
        CHECK(!plan_pair_round(in).writes() && plan_pair_round(in).refusal == PairRefusal::None);
    }

    // ---- When a round is done: only reads count.
    {
        using S = ForceSiteState;
        const PairEvidence on{true, {S::Patched, S::Patched, S::Patched}, true, false, true, kAttackForceId};
        CHECK(pair_on_done(on, true));
        CHECK(!pair_on_done(on, false));  // a protection was not restored
        CHECK(!pair_on_done({true, {S::Patched, S::Original, S::Patched}, true, false, true, kAttackForceId}, true));
        CHECK(!pair_on_done({false, {S::Patched, S::Patched, S::Patched}, true, false, true, kAttackForceId}, true));
        const PairEvidence off{true, {S::Original, S::Original, S::Original}, true, false, true, kAttackForceId};
        CHECK(pair_off_done(off, true));
        CHECK(!pair_off_done(off, false));
        CHECK(!pair_off_done({true, {S::Original, S::Patched, S::Original}, true, false, true, 0}, true));
        CHECK(!pair_off_done({false, {S::Original, S::Original, S::Original}, true, false, true, 0}, true));  // unread code
        CHECK(!pair_off_done({true, {S::Original, S::Original, S::Original}, true, true, true, kAttackForceId}, true));  // +180 left
        CHECK(!pair_off_done({true, {S::Original, S::Original, S::Original}, true, true, true, 0}, true));
        CHECK(pair_off_done({true, {S::Original, S::Original, S::Original}, true, true, true, kVehicleForceId}, true));
        CHECK(pair_off_done({true, {S::Original, S::Original, S::Original}, false, false, false, 0}, true));  // no manager: code only
        CHECK(!pair_off_done(on, true));
    }

    // ---- Refusals and fallback.
    {
        for (const auto transient : {PairRefusal::None, PairRefusal::NoManager, PairRefusal::Inactive, PairRefusal::Suspended,
                                     PairRefusal::NotAttackForce}) {
            CHECK(!pair_refusal_permanent(transient));
            CHECK(pair_fallback_action(transient, false) == PairFallback::None);
            CHECK(pair_fallback_action(transient, true) == PairFallback::None);
        }
        for (const auto permanent : {PairRefusal::CodeUnreadable, PairRefusal::ProgramMismatch, PairRefusal::CodeMismatch,
                                     PairRefusal::CodeWritesOff}) {
            CHECK(pair_refusal_permanent(permanent));
            CHECK(pair_fallback_action(permanent, false) == PairFallback::RecheckLocked);
            CHECK(pair_fallback_action(permanent, true) == PairFallback::Untick);
        }
    }

    // ---- While the patch may be in place, neither force cheat goes on alone.
    {
        const SlotCheat all[5]{SlotCheat::None, SlotCheat::AttackForce, SlotCheat::VehicleForce, SlotCheat::ExplodingBalls,
                               SlotCheat::ExplodingBottles};
        for (const auto c : all) {
            CHECK(!pair_blocks_slot_on(c, false, false));
            CHECK(!pair_blocks_slot_on(c, false, true));
        }
        CHECK(pair_blocks_slot_on(SlotCheat::AttackForce, true, false));
        CHECK(!pair_blocks_slot_on(SlotCheat::AttackForce, true, true));  // the pair itself
        CHECK(pair_blocks_slot_on(SlotCheat::VehicleForce, true, false));
        CHECK(pair_blocks_slot_on(SlotCheat::VehicleForce, true, true));
        CHECK(!pair_blocks_slot_on(SlotCheat::ExplodingBalls, true, false));
        CHECK(!pair_blocks_slot_on(SlotCheat::ExplodingBottles, true, false));
    }
    {
        const auto af = SlotCheat::AttackForce, vf = SlotCheat::VehicleForce;
        CHECK(pair_wanted(true, af, af, false));
        CHECK(!pair_wanted(false, af, af, false));
        CHECK(!pair_wanted(true, af, af, true));                  // suspended: put back
        CHECK(!pair_wanted(true, af, SlotCheat::None, false));    // AF not ours (yet, or any more)
        CHECK(!pair_wanted(true, vf, af, false));                 // switching away from AF
        CHECK(!pair_wanted(true, SlotCheat::None, af, false));
        CHECK(!pair_wanted(true, af, SlotCheat::ExplodingBalls, false));
    }

    // ---- The menu: the transition table.
    {
        const auto none = SlotCheat::None, af = SlotCheat::AttackForce, vf = SlotCheat::VehicleForce,
                   balls = SlotCheat::ExplodingBalls, bottles = SlotCheat::ExplodingBottles;
        const SlotWish idle{}, af_only{af, false}, vf_only{vf, false}, both{af, true}, balls_only{balls, false};
        // Ticking.
        CHECK((next_slot_wish(idle, af, true, true) == af_only));
        CHECK((next_slot_wish(idle, vf, true, true) == vf_only));
        CHECK((next_slot_wish(af_only, vf, true, true) == both));
        CHECK((next_slot_wish(vf_only, af, true, true) == both));
        CHECK((next_slot_wish(both, af, true, true) == both));
        CHECK((next_slot_wish(both, vf, true, true) == both));
        CHECK((next_slot_wish(af_only, af, true, true) == af_only));
        CHECK((next_slot_wish(vf_only, vf, true, true) == vf_only));
        CHECK((next_slot_wish(both, balls, true, true) == balls_only));  // Balls excludes both
        CHECK((next_slot_wish(af_only, balls, true, true) == balls_only));
        CHECK((next_slot_wish(balls_only, af, true, true) == af_only));
        CHECK((next_slot_wish(balls_only, vf, true, true) == vf_only));
        CHECK((next_slot_wish(idle, bottles, true, true) == SlotWish{bottles, false}));  // the fallback slot path
        // Unticking.
        CHECK((next_slot_wish(both, af, false, true) == vf_only));
        CHECK((next_slot_wish(both, vf, false, true) == af_only));
        CHECK((next_slot_wish(af_only, af, false, true) == idle));
        CHECK((next_slot_wish(vf_only, vf, false, true) == idle));
        CHECK((next_slot_wish(af_only, vf, false, true) == af_only));
        CHECK((next_slot_wish(both, balls, false, true) == both));
        CHECK((next_slot_wish(balls_only, balls, false, true) == idle));
        // The fallback: the two exclude each other again.
        CHECK((next_slot_wish(af_only, vf, true, false) == vf_only));
        CHECK((next_slot_wish(vf_only, af, true, false) == af_only));
        CHECK((next_slot_wish(both, af, false, false) == vf_only));  // a pair left from before still unwinds
        // Shown ticked.
        CHECK(slot_wish_shows(both, af) && slot_wish_shows(both, vf) && !slot_wish_shows(both, balls));
        CHECK(slot_wish_shows(af_only, af) && !slot_wish_shows(af_only, vf));
        CHECK(!slot_wish_shows(vf_only, af) && slot_wish_shows(vf_only, vf));
        CHECK(!slot_wish_shows(SlotWish{vf, true}, af));             // pair only counts with AF
        CHECK(!slot_wish_shows(idle, none) && !slot_wish_shows(both, none));
        // Every reachable wish: pair only with AF, and Balls never with a force cheat.
        const SlotCheat boxes[4]{af, vf, balls, bottles};
        std::vector<SlotWish> todo{idle}, seen;
        while (!todo.empty()) {
            const auto w = todo.back();
            todo.pop_back();
            if (std::find(seen.begin(), seen.end(), w) != seen.end()) continue;
            seen.push_back(w);
            CHECK(!w.pair || w.cheat == af);
            for (const auto box : boxes)
                for (const bool value : {true, false})
                    for (const bool stack : {true, false}) todo.push_back(next_slot_wish(w, box, value, stack));
        }
        CHECK(seen.size() == 6);  // idle, AF, VF, Balls, Bottles, AF + VF
    }

    // ---- Exclusion and autostart.
    {
        const auto af = SlotCheat::AttackForce, vf = SlotCheat::VehicleForce, balls = SlotCheat::ExplodingBalls,
                   bottles = SlotCheat::ExplodingBottles;
        CHECK(!slot_cheats_conflict(af, vf, true, true));
        CHECK(!slot_cheats_conflict(vf, af, false, true));
        CHECK(slot_cheats_conflict(af, vf, true, false));
        CHECK(slot_cheats_conflict(af, vf, true));  // the default: no pair
        CHECK(slot_cheats_conflict(af, balls, true, true) && slot_cheats_conflict(vf, balls, true, true));
        CHECK(slot_cheats_conflict(balls, af, false, true));
        CHECK(!slot_cheats_conflict(af, bottles, true, true) && !slot_cheats_conflict(balls, bottles, true, true));
        CHECK(slot_cheats_conflict(af, bottles, false, true));
        CHECK(!slot_cheats_conflict(af, af, true, true));
        CHECK(!slot_cheats_conflict(SlotCheat::None, af, true, true));

        const SlotCheat favorites[6]{vf, SlotCheat::None, balls, af, bottles, af};
        bool keep[6]{};
        autostart_slot_keep(favorites, keep, 6, true, true);
        CHECK(keep[0] && keep[1] && !keep[2] && keep[3] && keep[4] && keep[5]);
        autostart_slot_keep(favorites, keep, 6, true, false);   // no pair: AF conflicts with VF
        CHECK(keep[0] && keep[1] && !keep[2] && !keep[3] && keep[4] && !keep[5]);
        autostart_slot_keep(favorites, keep, 6, false, false);  // no patches: the first one only
        CHECK(keep[0] && keep[1] && !keep[2] && !keep[3] && !keep[4] && !keep[5]);
        const SlotCheat balls_first[3]{balls, af, vf};
        bool keep3[3]{};
        autostart_slot_keep(balls_first, keep3, 3, true, true);
        CHECK(keep3[0] && !keep3[1] && !keep3[2]);
        autostart_slot_keep(balls_first, keep3, 0, true, true);  // empty: nothing touched beyond count
    }
    return 0;
}

// Expected values are copied from the native-call spec, not derived from the code under test.
int main() {
    using namespace builtin_cheats;

    // Heat: hash -> index (spec f_040b92), unknown is 0.
    CHECK(heat_index_from_hash(0) == 0);
    CHECK(heat_index_from_hash(0xDCE6E966u) == 1);
    CHECK(heat_index_from_hash(0xB846A9F9u) == 2);
    CHECK(heat_index_from_hash(0x79899614u) == 3);
    CHECK(heat_index_from_hash(0x622EEB4Eu) == 4);
    CHECK(heat_index_from_hash(0x5D81EFFBu) == 5);
    CHECK(heat_index_from_hash(0x9326A70Cu) == 6);
    CHECK(heat_index_from_hash(0x12345678u) == 0);
    // Index -> hash table, including the out-of-range behaviour of the game's switch.
    CHECK(heat_hash_for_index(1) == 0xDCE6E966u);
    CHECK(heat_hash_for_index(5) == 0x5D81EFFBu);
    CHECK(heat_hash_for_index(6) == 0x9326A70Cu);
    CHECK(heat_hash_for_index(7) == 0x9326A70Cu);
    CHECK(heat_hash_for_index(-1) == 0u);

    // One press: 0..4 go up by one, 5 and above change nothing.
    for (int level = 0; level <= 4; ++level) {
        const auto step = raise_step(level);
        CHECK(step.kind == StepKind::Set);
        CHECK(step.target == level + 1);
    }
    CHECK(raise_step(5).kind == StepKind::AtCap);
    CHECK(raise_step(6).kind == StepKind::AtCap);
    CHECK(raise_step(4).target == 5);  // 4 -> 5 is allowed, 5 is the highest a press creates

    // Time: +6 and -6 hours wrap (spec: (h+6)%24; h<6 -> h+24 before subtracting 6).
    CHECK(shifted_hour(20, 6) == 2);
    CHECK(shifted_hour(23, 6) == 5);
    CHECK(shifted_hour(3, -6) == 21);
    CHECK(shifted_hour(6, -6) == 0);
    CHECK(shifted_hour(0, -6) == 18);
    CHECK(shifted_hour(0, 6) == 6);
    CHECK(shifted_hour(12, 6) == 18);

    // Screen filters: all 16 effect hashes by postfx index, as in the spec table.
    const std::uint32_t expected_hashes[16]{
        0xDF663C05u, 0xA53CC7B3u, 0xB6F9EB2Du, 0x88C70EC8u, 0x1AAC3290u, 0xEBE65505u, 0xFDB1789Bu, 0xCF829C3Eu,
        0x2314C321u, 0x5546A784u, 0xC6AF96D0u, 0x1FEC494Cu, 0x115AAC29u, 0x8B90A093u, 0x88E59B3Du, 0xFB36FFDEu};
    for (int i = 0; i < 16; ++i) CHECK(filter_hash(i) == expected_hashes[i]);
    CHECK(filter_hash(-1) == 0 && filter_hash(16) == 0);
    CHECK(std::string(kFilterNames[0]) == "Golden Hour");
    CHECK(std::string(kFilterNames[9]) == "Dollhouse");
    CHECK(std::string(kFilterNames[15]) == "Hellscape");
    CHECK(filter_toggle(0) == Toggle::Filter00);
    CHECK(filter_toggle(15) == Toggle::Filter15);
    CHECK(kToggleCount == 19);

    // Filter bookkeeping: each filter is started once and stopped once.
    {
        std::uint16_t applied = 0;
        auto ops = plan_filter_ops(0b101, applied, false);
        CHECK(ops.start == 0b101 && ops.stop == 0);
        applied = apply_filter_ops(applied, ops);
        // Nothing changes: no periodic restart.
        ops = plan_filter_ops(0b101, applied, false);
        CHECK(ops.start == 0 && ops.stop == 0);
        // Add one, drop one.
        ops = plan_filter_ops(0b110, applied, false);
        CHECK(ops.start == 0b010 && ops.stop == 0b001);
        applied = apply_filter_ops(applied, ops);
        CHECK(applied == 0b110);
        // A ped change stops and starts the active ones exactly once.
        ops = plan_filter_ops(0b110, applied, true);
        CHECK(ops.stop == 0b110 && ops.start == 0b110);
        applied = apply_filter_ops(applied, ops);
        CHECK(applied == 0b110);
        // All off.
        ops = plan_filter_ops(0, applied, false);
        CHECK(ops.stop == 0b110 && ops.start == 0);
        CHECK(apply_filter_ops(applied, ops) == 0);
        // Restart with nothing wanted only stops.
        ops = plan_filter_ops(0, 0b11, true);
        CHECK(ops.stop == 0b11 && ops.start == 0);
    }

    // No Fall Damage constants: disable values are exactly 15.0 then 1.0.
    CHECK(kNoFallPedDisableValue == 15.0f);
    CHECK(kNoFallSlotDisableValue == 1.0f);
    CHECK(kNoFallPedEnableValue == -1.0f);
    CHECK(kNoFallSlotEnableValue == 0.0f);
    CHECK(kNoFallPlayerSlot == 10);
    CHECK(kShortstrawWeapon == 0xDD26FA33u);

    // The cheat system flag and the spawn request state.
    CHECK(kManagerActiveBit == cheat_features::kFlagActive);
    CHECK(cheat_system_active(0x2));
    CHECK(cheat_system_active(0x1FF));
    CHECK(!cheat_system_active(0));
    CHECK(!cheat_system_active(0x1 | 0x4 | 0x40 | 0x100));
    CHECK(!spawn_running(0));
    CHECK(spawn_running(1));
    CHECK(spawn_running(9));
    CHECK(spawn_running(-1));
    // VM field +N sits at object + 8 + N.
    CHECK(kManagerFlagsOffset == 608);
    CHECK(kManagerSpawnRequestOffset == 32);
    CHECK(kManagerVariantOffset == 136);
    CHECK(kSpawnRequestStateOffset == 112);
    CHECK(kSpawnRequestModelOffset == 24);
    CHECK(kSpawnRequestVariantOffset == 32);
    CHECK(kSpawnRequestVehicleOffset == 36);
    CHECK(kSpawnRequestEnteredOffset == 116);

    // Placing any model: the Bulldozer's handler is the template, and the model may only be
    // replaced while the request is exactly as that handler leaves it.
    CHECK(kPlacementHandler == 0x09A936u);
    CHECK(std::any_of(kVehicleCheats.begin(), kVehicleCheats.end(), [](const VehicleCheat& cheat) {
        return cheat.handler == kPlacementHandler && cheat.model == kPlacementHandlerModel;
    }));
    const SpawnRequestView fresh{0xDB4399E43A1C19DEull, 0, 1, 0};
    CHECK(placement_request_fresh(fresh));
    for (std::int32_t state : {0, 2, 6, 9, -1}) {
        auto other = fresh;
        other.state = state;
        CHECK(!placement_request_fresh(other));
    }
    auto changed = fresh;
    changed.entered = 1;  // the state machine has already run
    CHECK(!placement_request_fresh(changed));
    changed = fresh;
    changed.variant = 0xC1E908D2u;  // another cheat's request
    CHECK(!placement_request_fresh(changed));
    changed = fresh;
    changed.model = 0x4892BE1F9E76DE37ull;
    CHECK(!placement_request_fresh(changed));

    // Stuck spawns: only the states that depend on the model, and never before the limit.
    CHECK(unstick_spawn_state(6, 29999) == 0 && unstick_spawn_state(6, 30000) == 9);
    CHECK(unstick_spawn_state(7, 9999) == 0 && unstick_spawn_state(7, 10000) == 8);
    CHECK(unstick_spawn_state(8, 14999) == 0 && unstick_spawn_state(8, 15000) == 9);
    for (std::int32_t state : {-1, 0, 1, 2, 3, 4, 5, 9, 11}) CHECK(unstick_spawn_state(state, 600000) == 0);
    // A held spawn: it ends by itself, and a vehicle that was put in never goes through state 8.
    CHECK(unstick_spawn_state(kSpawnHeldState, 14999) == 0 && unstick_spawn_state(kSpawnHeldState, 15000) == 9);
    CHECK(unstick_spawn_state(7, 9999, true) == 0 && unstick_spawn_state(7, 10000, true) == 9);
    CHECK(unstick_spawn_state(8, 0, true) == 9);
    CHECK(spawn_can_hold(6, 0) && !spawn_can_hold(6, 1) && !spawn_can_hold(5, 0) && !spawn_can_hold(7, 0));

    // Handler offsets from the spec.
    CHECK(kCheatsProgramHash == 0xC3607FD5u);
    CHECK(kActivateCheatSystem == 0x0975A2u);
    CHECK(kHandlerCash == 0x040FF1u);
    CHECK(kHandlerMaxAmmo == 0x040EA8u);
    CHECK(kHandlerBodyArmor == 0x0417B3u);
    CHECK(kHandlerRocketLauncher == 0x0412D2u);
    CHECK(kHandlerAllExplosives == 0x041314u);
    CHECK(kHandlerCycleWeather == 0x0694BFu);
    CHECK(kHandlerExplosiveShotgun == 0x041694u);

    // 21 vehicle spawns: names, model keys and handlers from spec table 4.2, all unique.
    struct Expected { const char* name; std::uint64_t model; std::uint32_t handler; };
    const Expected vehicles[21]{
        {"Airboat 09", 0x10880FEC5B245C35ull, 0x09A2FE}, {"Interstate Ambulance", 0x4987C27AFC041E6Dull, 0x09A86F},
        {"Bravado Banshee", 0x4892BE1F9E76DE37ull, 0x09A6E1}, {"Tuff BMX", 0x70D54E4D43616BCBull, 0x09AD15},
        {"HVY Bulldozer", 0xDB4399E43A1C19DEull, 0x09A936}, {"Nagasaki Carbon RS", 0x736D06980A834213ull, 0x09AB87},
        {"'65 Vapid Dominator", 0x5C47104599AA0B25ull, 0x09AC4E}, {"Progen Emerus", 0x9132B1FA6B156C7Cull, 0x09A553},
        {"MTL Pumper", 0x9F174535F0776A5Bull, 0x09A7A8}, {"Inflatable Flamingo", 0x3B2B126772B99471ull, 0x09A3C5},
        {"Brimstone Golfer", 0xB59FFDA014CF5C1Aull, 0x09A61A}, {"Lapwing Mallard", 0xF9C61F0E90752BEDull, 0x099FE2},
        {"Maibatsu Boomazoom", 0x3CBD42C50F146E14ull, 0x09ADDC}, {"Hauners P-996 Lazer", 0x6C0088BE0B1440A1ull, 0x09A170},
        {"Hauners Rhino Tank", 0x833F7939ECB6A4E3ull, 0x09AAC0}, {"Maibatsu Sanchez", 0x10D323D555AC74DBull, 0x09AF6A},
        {"Nagasaki Sea Sparrow", 0xA71A14DE62ABC578ull, 0x09A0A9}, {"Speeder 700 GT", 0xEED924E131E0F119ull, 0x09A237},
        {"Vapid Stanier G2 Taxi", 0x72373068D9E0599Eull, 0x09A9F9}, {"Truffade Thrax", 0x98616824B640027Aull, 0x09A48C},
        {"Western Zombie Bobber", 0xABC6A0AF403D7B74ull, 0x09AEA3},
    };
    CHECK(kVehicleCheats.size() == 21);
    std::set<std::uint32_t> handlers;
    std::set<std::uint64_t> models;
    for (std::size_t i = 0; i < 21; ++i) {
        CHECK(std::string(kVehicleCheats[i].name) == vehicles[i].name);
        CHECK(kVehicleCheats[i].model == vehicles[i].model);
        CHECK(kVehicleCheats[i].handler == vehicles[i].handler);
        CHECK(kVehicleCheats[i].handler >= 0x099FE2 && kVehicleCheats[i].handler <= 0x09AF6A + 0x100);
        handlers.insert(kVehicleCheats[i].handler);
        models.insert(kVehicleCheats[i].model);
    }
    CHECK(handlers.size() == 21);
    CHECK(models.size() == 21);
    // None of the vehicle handlers is one of the other handlers.
    for (const auto other : {kActivateCheatSystem, kHandlerCash, kHandlerMaxAmmo, kHandlerBodyArmor, kHandlerRocketLauncher,
             kHandlerAllExplosives, kHandlerCycleWeather, kHandlerExplosiveShotgun})
        CHECK(handlers.count(other) == 0);
    CHECK_RUN(slot_cheat_tests());
    CHECK_RUN(bottles_stack_tests());
    CHECK_RUN(force_pair_tests());
    CHECK_RUN(force_pair_review_tests());
    return 0;
}
