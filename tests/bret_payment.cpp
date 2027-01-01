#include "bret_payment.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

using namespace bret_payment;
using Kind = Choice::Kind;

constexpr Guid kA{0x1111, 0x2222}, kB{0x3333, 0x4444};

// A main object with a switch system, a player and a list of animals, at made-up addresses.
struct Memory {
    static constexpr std::uintptr_t kObject = 0x10000, kSystem = 0x20000, kPlayer = 0x30000, kAnimals = 0x40000,
                                    kArray = 0x50000, kInfos = 0x60000, kTypes = 0x70000, kEntity = 0x80000,
                                    kHost = 0x90000, kRequest = 0xA0000, kComponents = 0xB0000, kWallet = 0xC0000;
    std::map<std::uintptr_t, std::uint64_t> values;

    void type(std::uintptr_t object, std::uintptr_t record, std::uint64_t hash) {
        values[object] = 0x5A00000000000000ull | record;  // the high byte holds GC bits
        values[record + 0x10] = hash;
    }
    Memory() {
        values[kObject + 0x8] = 0x40000;                // +0 state
        values[kObject + 0x8 + 168] = kPlayer;
        values[kObject + 0x8 + 616] = kAnimals;
        values[kObject + 0x8 + 632] = 0;
        values[kObject + 0x8 + 636] = 0x400000;
        values[kObject + 0x8 + 680] = values[kObject + 0x8 + 688] = 0;
        values[kObject + 0x8 + 696] = values[kObject + 0x8 + 712] = values[kObject + 0x8 + 716] = 0;
        type(kSystem, kTypes, 0xFBFF60E658E75568ull);
        values[kSystem + 0x8 + 16] = values[kSystem + 0x8 + 24] = values[kSystem + 0x8 + 172] = 0;
        type(kPlayer, kTypes + 0x300, 0x7B3115A08EE7C802ull);
        values[kPlayer + 0x8 + 24] = 0x5A00000000000000ull | kHost;
        values[kEntity + 0x8 + 24] = kHost;  // another object of the same character, with the same components
        type(kAnimals, kTypes + 0x100, 0x4FCF45EBB41C98D6ull);
        values[kAnimals + 0x8 + 8] = kArray;
        values[kAnimals + 0x8 + 16] = values[kAnimals + 0x8 + 28] = 0;
        values[kArray + 0x08] = 7;
        values[kArray + 0x10] = 0x20;
        type(kHost, kTypes + 0x400, 0x2EE50BAC171564EFull);
        values[kHost + 0x8 + 8] = 0x5A00000000000000ull | kComponents;
        values[kHost + 0x8 + 16] = values[kHost + 0x8 + 28] = 0;
        values[kComponents + 0x08] = 17;
        values[kComponents + 0x10] = 0x18;
        values[kEntity + 0x8] = kHandle;
        type(kWallet, kTypes + 0x500, 0xBB63CC8B863F88E8ull);
        values[kWallet + 0x8] = 0x5A00000000000000ull | kEntity;
        type(kWallet + 0x1000, kTypes + 0x600, 0x999);  // some other component
    }
    static constexpr std::uint32_t kHandle = 0xC0000002;
    void component(std::uintptr_t object, bool free = false) {
        const auto i = values[kHost + 0x8 + 16]++;
        const auto entry = kComponents + 0x28 + i * 0x18;
        values[entry] = free ? 0xFFFFFFFFull : 1;
        if (free) ++values[kHost + 0x8 + 28];
        else values[entry + 16] = 0x5A00000000000000ull | object;
    }
    void slot(const Guid& guid, std::uint32_t flags, bool free = false) {
        const auto i = values[kAnimals + 0x8 + 16]++;
        const auto entry = kArray + 0x28 + i * 0x20, info = kInfos + i * 0x100;
        values[entry] = free ? 0xFFFFFFFFull : 1;
        if (free) {
            ++values[kAnimals + 0x8 + 28];
            return;
        }
        values[entry + 8] = guid.low;
        values[entry + 16] = guid.high;
        values[entry + 24] = info;
        type(info, kTypes + 0x200, 0xA2D8E9F23A06ACF1ull);
        values[info + 0x8 + 12] = flags;
    }
    auto reader() const {
        return [this](std::uintptr_t address, auto& value) {
            const auto found = values.find(address);
            if (found == values.end()) return false;
            std::memcpy(&value, &found->second, sizeof(value));
            return true;
        };
    }
    bool load(Snapshot& out) const { return read_snapshot(reader(), kObject, out); }
    std::uintptr_t wallet(std::uint32_t handle = kHandle) const {
        const char* problem = nullptr;
        const auto found = wallet_of(reader(), kHost, static_cast<std::int32_t>(handle), problem);
        return (found != 0) == (problem == nullptr) ? found : 1;  // a reason exactly when there is none
    }
    Switch switching() const { return read_switch(reader(), kSystem); }
};

World good_world() {
    World w;
    w.character = Switch::Idle;
    w.player_exists = w.alive = w.on_foot = w.gameplay_camera = true;
    w.mission = false;
    w.busy = Reason::None;
    w.player_ms = w.script_ms = 2000;
    w.exists = w.is_ped = w.tagged = w.accepted = true;
    w.attached = false;
    w.quality = 2;
    w.reach = 1.25f;
    w.distance = 2.75f;
    w.movement = 0.0f;
    return w;
}

template <typename Change>
Reason world_with(Change change) {
    auto w = good_world();
    change(w);
    return world_reason(w);
}

template <typename Change>
Reason script_with(Kind kind, Change change) {
    Snapshot s;
    s.flags = 0x400000;
    change(s);
    return script_reason(s, {kind, kA});
}

}  // namespace

int main() {
    // 1. Reading the script's state and its list.
    {
        Memory m;
        Snapshot s;
        CHECK(m.load(s) && s.count == 0 && s.player == Memory::kPlayer && s.host == Memory::kHost);
        m.slot(kB, 0x1);
        m.slot({}, 0, true);
        m.slot(kA, 0x3);
        m.values[Memory::kObject + 0x8 + 680] = kA.low;
        m.values[Memory::kObject + 0x8 + 688] = kA.high;
        m.values[Memory::kObject + 0x8 + 632] = 700;
        CHECK(m.load(s) && s.count == 2 && s.list[0].guid == kB && s.list[1].guid == kA && s.list[1].flags == 3);
        CHECK(s.handling == kA && s.flags == 0x400000 && s.unpaid == 700 && s.animals == Memory::kAnimals);

        for (const std::uint32_t state : {0x20u, 0x800u, 0x20000u}) {  // ending
            auto bad = m;
            bad.values[Memory::kObject + 0x8] = state;
            CHECK(!bad.load(s) && !s.problem);
        }
        auto bad = m;
        bad.values[Memory::kArray + 0x10] = 0x18;  // another entry layout
        CHECK(!bad.load(s));
        bad = m;
        bad.values[Memory::kArray + 0x08] = 2;  // more slots used than the array has
        CHECK(!bad.load(s));
        bad = m;
        bad.values[Memory::kAnimals + 0x8 + 28] = 0;  // the counts disagree with the slots
        CHECK(!bad.load(s));
        bad = m;
        bad.values[Memory::kTypes + 0x110] = 1;  // not the list's type
        CHECK(!bad.load(s) && s.problem && s.found_type == 1);
        bad = m;
        bad.values[Memory::kTypes + 0x210] = 1;  // not an animal's info
        CHECK(!bad.load(s));
        bad = m;
        bad.values.erase(Memory::kInfos + 0x8 + 12);
        CHECK(!bad.load(s));
        bad = m;
        for (int i = 0; i < 4; ++i) bad.slot({std::uint64_t(i) + 9, 1}, 0);  // six animals
        CHECK(!bad.load(s));

        auto other = m;
        other.values[Memory::kTypes + 0x310] = 0xBB11;  // not a player object
        CHECK(other.load(s) && s.player_type == 0xBB11 && s.host == 0);
    }

    // The wallet's owner is another object than the script's player object, with the same components.
    {
        Memory m;
        CHECK(has_host(m.reader(), Memory::kPlayer, Memory::kHost) && has_host(m.reader(), Memory::kEntity, Memory::kHost));
        CHECK(!has_host(m.reader(), Memory::kEntity, Memory::kHost + 8) && !has_host(m.reader(), Memory::kEntity, 0));
        CHECK(!has_host(m.reader(), 0, Memory::kHost) && !has_host(m.reader(), 0x1230, Memory::kHost));
        m.values[Memory::kEntity + 0x8 + 24] = 0;
        CHECK(!has_host(m.reader(), Memory::kEntity, 0));
    }

    // The wallet, only when it is the single one among the components and its owner fits.
    {
        Memory m;
        CHECK(m.wallet() == 0);
        m.component(Memory::kWallet + 0x1000);
        m.component(0, true);
        CHECK(m.wallet() == 0);
        m.component(Memory::kWallet);
        CHECK(m.wallet() == Memory::kWallet && m.wallet(0xC0000003) == 0);
        const auto without = [&m](auto change) {
            auto bad = m;
            change(bad.values);
            return bad.wallet() == 0;
        };
        CHECK(without([](auto& v) { v[Memory::kTypes + 0x410] = 1; }));               // not a list of components
        CHECK(without([](auto& v) { v[Memory::kComponents + 0x10] = 0x20; }));        // another entry layout
        CHECK(without([](auto& v) { v[Memory::kComponents + 0x08] = 2; }));           // more slots used than it has
        CHECK(without([](auto& v) { v[Memory::kHost + 0x8 + 16] = 0xFFFFFFFF; }));
        CHECK(without([](auto& v) { v[Memory::kHost + 0x8 + 16] = 257; }));
        CHECK(without([](auto& v) { v[Memory::kHost + 0x8 + 28] = 0; }));             // the counts disagree
        CHECK(without([](auto& v) { v[Memory::kHost + 0x8 + 8] = 0; }));
        CHECK(without([](auto& v) { v.erase(Memory::kTypes + 0x610); }));             // a component can't be read
        CHECK(without([](auto& v) { v[Memory::kEntity + 0x8 + 24] = 0x90008; }));     // the owner's components are others
        CHECK(without([](auto& v) { v[Memory::kWallet + 0x8] = 0; }));
        m.component(Memory::kWallet);
        CHECK(m.wallet() == 0);  // two
    }

    // The character switch: running, asked for, or unknown.
    {
        const Memory m;
        CHECK(m.switching() == Switch::Idle);
        auto other = m;
        other.values[Memory::kSystem + 0x8 + 16] = 0x1234;
        CHECK(other.switching() == Switch::Switching);
        other = m;
        other.values[Memory::kSystem + 0x8 + 172] = 1;
        CHECK(other.switching() == Switch::Switching);
        other = m;
        other.values[Memory::kSystem + 0x8 + 24] = Memory::kRequest;
        CHECK(other.switching() == Switch::Unknown);  // the request can't be read
        other.values[Memory::kRequest + 0x8] = 0;
        CHECK(other.switching() == Switch::Idle);
        other.values[Memory::kRequest + 0x8] = 2;
        CHECK(other.switching() == Switch::Switching);
        other = m;
        other.values[Memory::kTypes + 0x10] = 0xBB11A181D28658DCull;  // the proxy at T34+160
        CHECK(other.switching() == Switch::Unknown);
        other = m;
        other.values.erase(Memory::kSystem + 0x8 + 172);
        CHECK(other.switching() == Switch::Unknown);
    }

    // 2. Which animal: one unpaid photo, else a paid one, each once.
    {
        Snapshot s;
        Finished finished;
        CHECK(choose(s, finished).kind == Kind::None);
        s.count = 2;
        s.list[0] = {kA, 0x1};
        s.list[1] = {kB, 0x3};
        CHECK(choose(s, finished).kind == Kind::Pay && choose(s, finished).guid == kB);
        s.list[0].flags = 0x6;  // paid: waits until the unpaid one is done
        CHECK(choose(s, finished).kind == Kind::Pay && choose(s, finished).guid == kB);
        s.list[1].flags = 0x1;
        CHECK(choose(s, finished).kind == Kind::RemoveOnly && choose(s, finished).guid == kA);
        finished.add(kA);
        CHECK(choose(s, finished).kind == Kind::None);
        s.list[0].flags = 0x2;
        CHECK(choose(s, finished).kind == Kind::None);  // never a second time
        s.list[1].flags = 0x2;
        CHECK(choose(s, finished).kind == Kind::Several);  // the finished one still waits for payment
        for (std::uint64_t i = 0; i < 63; ++i) finished.add({i + 100, 1});
        finished.add(kA);  // known: takes no second place
        CHECK(finished.contains(kA));
        finished.add(kB);
        CHECK(!finished.contains(kA) && finished.contains(kB));
    }

    // 3. The script's ready state.
    const auto same = [](auto&) {};
    CHECK(script_with(Kind::Pay, same) == Reason::None && script_with(Kind::RemoveOnly, same) == Reason::None);
    CHECK(script_with(Kind::Pay, [](auto& s) { s.handling = kA; }) == Reason::None);
    CHECK(script_with(Kind::RemoveOnly, [](auto& s) { s.handling = kA; }) == Reason::OtherAnimal);
    CHECK(script_with(Kind::Pay, [](auto& s) { s.handling = kB; }) == Reason::OtherAnimal);
    CHECK(script_with(Kind::Pay, [](auto& s) { s.flags = 0; }) == Reason::NotPending);
    CHECK(script_with(Kind::RemoveOnly, [](auto& s) { s.flags = 0; }) == Reason::None);
    for (const auto kind : {Kind::Pay, Kind::RemoveOnly}) {
        CHECK(script_with(kind, [](auto& s) { s.flags |= 0x2; }) == Reason::Photo);
        CHECK(script_with(kind, [](auto& s) { s.camera = -1; }) == Reason::Photo);
        CHECK(script_with(kind, [](auto& s) { s.timer = 1; }) == Reason::Message);
        CHECK(script_with(kind, [](auto& s) { s.conversation = 1; }) == Reason::Conversation);
    }

    // 4. The player and the animal. What is unknown counts against acting.
    CHECK(world_reason(World{}) != Reason::None);
    CHECK(world_with(same) == Reason::None);
    CHECK(world_with([](auto& w) { w.quality = 3; }) == Reason::None);
    CHECK(world_with([](auto& w) { w.character = Switch::Switching; }) == Reason::Switching);
    CHECK(world_with([](auto& w) { w.character = Switch::Unknown; }) == Reason::SwitchUnknown);
    CHECK(World{}.character == Switch::Unknown);
    CHECK(world_with([](auto& w) { w.player_exists = false; }) == Reason::NoPlayer);
    CHECK(world_with([](auto& w) { w.alive = false; }) == Reason::Dead);
    CHECK(world_with([](auto& w) { w.player_ms = 1999; }) == Reason::Unstable);
    CHECK(world_with([](auto& w) { w.script_ms = 1999; }) == Reason::Unstable);
    CHECK(world_with([](auto& w) { w.gameplay_camera = false; }) == Reason::Camera);
    CHECK(world_with([](auto& w) { w.mission = true; }) == Reason::Mission);
    CHECK(world_with([](auto& w) { w.on_foot = false; }) == Reason::InVehicle);
    CHECK(world_with([](auto& w) { w.attached = true; }) == Reason::Attached);
    for (const auto busy : {Reason::Fade, Reason::Arrested, Reason::GameAction, Reason::Scenario, Reason::ScriptedTask,
                            Reason::Ragdoll}) {
        CHECK(world_with([busy](auto& w) { w.busy = busy; }) == busy);
        CHECK(!permanent(busy));
    }
    CHECK(World{}.busy != Reason::None);
    CHECK(world_with([](auto& w) { w.distance = 2.7f; }) == Reason::TooClose);
    CHECK(world_with([](auto& w) { w.reach = 2.5f; }) == Reason::TooClose);  // a longer animal
    CHECK(world_with([](auto& w) { w.reach = std::nanf(""); }) == Reason::TooClose);
    CHECK(model_reach({-1.0f, -2.0f, -2.0f, 0.5f, 1.25f, 0.5f}) == 3.0f);
    CHECK(model_reach({0.0f, -1.5f, 0.0f, 0.0f, 2.25f, 0.0f}) == 2.25f);
    CHECK(model_reach({}) == kUnknownReach);
    CHECK(model_reach({0.0f, std::nanf(""), 0.0f, 1.0f, 1.0f, 1.0f}) == kUnknownReach);
    CHECK(model_reach({-1e9f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f}) == kUnknownReach);
    CHECK(world_with([](auto& w) { w.movement = World{}.movement; }) == Reason::FirstLook);
    CHECK(world_with([](auto& w) { w.distance = std::nanf(""); }) == Reason::TooClose);
    CHECK(world_with([](auto& w) { w.movement = 0.6f; }) == Reason::Moving);
    CHECK(world_with([](auto& w) { w.movement = std::nanf(""); }) == Reason::Moving);
    CHECK(world_with([](auto& w) { w.exists = false; }) == Reason::Gone);
    CHECK(world_with([](auto& w) { w.is_ped = false; }) == Reason::NotAPed);
    CHECK(world_with([](auto& w) { w.is_player = true; }) == Reason::IsPlayer);
    CHECK(world_with([](auto& w) { w.tagged = false; }) == Reason::NoTag);
    CHECK(world_with([](auto& w) { w.accepted = false; }) == Reason::NotAccepted);
    CHECK(world_with([](auto& w) { w.quality = 1; }) == Reason::Ruined);
    CHECK(!permanent(Reason::TooClose) && !permanent(Reason::CallRefused) && permanent(Reason::Gone) &&
          permanent(Reason::Ruined));

    // 5. Timing: two ready polls in a row, 5 s after the photo; at most 120 s of waiting.
    {
        Track t{kA, 1000};
        CHECK(t.step(Kind::Pay, Reason::None, 1500) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::None, 5999) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::None, 6000) == Action::Act);
        t = {kA, 1000};
        CHECK(t.step(Kind::Pay, Reason::None, 7000) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::TooClose, 7500) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::None, 8000) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::None, 8500) == Action::Act);
        CHECK(t.step(Kind::Pay, Reason::None, 999000) == Action::Act);  // a ready animal is never given up
        t = {kA, 1000};
        CHECK(t.step(Kind::RemoveOnly, Reason::None, 1000) == Action::Wait);
        CHECK(t.step(Kind::RemoveOnly, Reason::None, 1500) == Action::Act);
        CHECK(t.step(Kind::RemoveOnly, Reason::Gone, 2000) == Action::GiveUp);

        t = {kA, 1000};
        for (int i = 1; i < kMaxAttempts; ++i) CHECK(t.failed() == Action::Wait);
        CHECK(t.failed() == Action::GiveUp);

        const auto waits = [](Reason reason, std::uint64_t ms) {  // how the last of these polls ends
            Track track{kA, 1000};
            auto action = Action::Wait;
            for (std::uint64_t at = 0; at <= ms && action == Action::Wait; at += 500)
                action = track.step(Kind::Pay, reason, 1000 + at);
            return action;
        };
        CHECK(waits(Reason::Mission, 119500) == Action::Wait && waits(Reason::Mission, 120000) == Action::GiveUp);
        CHECK(waits(Reason::Conversation, 600000) == Action::Wait);
        CHECK(waits(Reason::FirstLook, 600000) == Action::Wait);
        t = {kA, 1000};
        CHECK(t.step(Kind::Pay, Reason::TooClose, 1500) == Action::Wait);
        CHECK(t.step(Kind::Pay, Reason::TooClose, 900000) == Action::Wait);  // no polls in between
        CHECK(t.waited == 1000);
    }

    // 6. The call's arguments, and what its result means.
    constexpr auto args = leave_args(0x7000, kA);
    CHECK(args[0] == 0x7000 && args[1] == kA.low && args[2] == kA.high && args[3] == 0 && args[4] == 0x14384F01);
    CHECK(judge_payment(100, 100, 0, 4999) == Payment::Waiting);
    CHECK(judge_payment(100, 900, 0, 0) == Payment::Paid);
    CHECK(judge_payment(100, 100, 800, 0) == Payment::NoWallet);
    CHECK(judge_payment(100, 50, 0, 5000) == Payment::Missing);
    CHECK(judge_payment(100, -1, 0, 1000) == Payment::Waiting);
    CHECK(judge_payment(100, -1, 0, 5000) == Payment::Missing);

    std::puts("bret_payment: all checks passed");
    return 0;
}
