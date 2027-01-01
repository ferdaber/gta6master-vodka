#include "bret_lucia.hpp"

#include <cstdio>
#include <cstring>
#include <map>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

using namespace bret_lucia;
using script_patch::Refusal;
using script_patch::SiteState;
using Look = Patches::Look;

Look look_at(bool first_patched, bool second_patched) {
    Look look;
    look.header_read = look.windows_read = true;
    look.program_hash = kProgramHash;
    look.code_size = kCodeSize;
    look.code_base = 0x30000000;
    const bool patched[] = {first_patched, second_patched};
    for (std::size_t i = 0; i < kSites.size(); ++i) {
        look.windows[i] = kSites[i].window;
        if (patched[i]) look.windows[i][Patches::patch_index(kSites[i])] = 0xD3;
    }
    return look;
}

// A main object, its photo app and the app's state machine in fake memory.
struct Memory {
    static constexpr std::uintptr_t kObject = 0x10000000, kAnimals = 0x11000000, kApp = 0x12000000, kMachine = 0x13000000;
    std::map<std::uintptr_t, std::uint64_t> values{
        {kObject + 0x8, 0x40000}, {kAnimals + 0x18, 3}, {kAnimals + 0x24, 1}, {kObject + 0x270, kAnimals}, {kObject + 0x284, 0x4}, {kObject + 0x2C8, kApp}, {kObject + 0x2D4, 0},
        {kApp + 0x20, kMachine}, {kApp + 0x28, 0}, {kMachine + 0x28, 1}};
    bool load(Main& out) const {
        return bret_script::read_main([this](std::uintptr_t address, auto& value) {
            const auto found = values.find(address);
            if (found == values.end()) return false;
            std::memcpy(&value, &found->second, sizeof(value));
            return true;
        }, kObject, out);
    }
};

}  // namespace

int main() {
    // 1. The two bytes that change, and only those.
    CHECK(kSites[0].patch_offset == 0x506F && kSites[1].patch_offset == 0x6602);
    for (const auto& site : kSites) {
        CHECK(site.patch_size == 1 && site.original[0] == 0x3E && site.patched[0] == 0xD3);
        CHECK(Patches::classify_site(site, site.window) == SiteState::Original);
    }

    // 2. Both checks change together, and a half-patched script is completed either way.
    for (const bool want : {false, true})
        for (const bool first : {false, true})
            for (const bool second : {false, true}) {
                const auto look = look_at(first, second);
                const auto plan = Patches::plan_round(look, want, true);
                CHECK(plan.refusal == Refusal::None);
                CHECK(plan.write[0] == (first != want) && plan.write[1] == (second != want));
                CHECK(Patches::confirmed(look, want) == (first == want && second == want));
            }

    // 3. Any other byte in either window, another program or another size: nothing is written.
    for (std::size_t i = 0; i < kSites.size(); ++i)
        for (std::size_t n = 0; n < kSites[i].window_size; ++n) {
            auto look = look_at(false, false);
            look.windows[i][n] ^= 0x01;
            const auto plan = Patches::plan_round(look, true, true);
            CHECK(plan.refusal == Refusal::ForeignCode && !plan.writes());
        }
    {
        auto look = look_at(false, false);
        look.program_hash ^= 1;
        CHECK(Patches::plan_round(look, true, true).refusal == Refusal::WrongProgram);
        look = look_at(false, false);
        look.code_size += 1;
        CHECK(Patches::plan_round(look, true, true).refusal == Refusal::WrongSize);
    }

    // 4. The handler runs only when it would change something.
    {
        Main lucia, other;
        lucia.flags = kLuciaFlag;
        CHECK(refresh_step(lucia, true) == Step::Call && refresh_step(other, true) == Step::None);
        CHECK(refresh_step(lucia, false) == Step::None && refresh_step(other, false) == Step::Call);
        // Flags that do not matter here.
        lucia.flags |= 0x1 | 0x10;
        CHECK(refresh_step(lucia, true) == Step::Call);
    }

    // 5. It waits while the camera is open or a pick-up is pending, in both directions.
    for (const bool patched : {false, true}) {
        Main idle;
        idle.flags = patched ? kLuciaFlag : 0;
        for (const std::uint32_t flag : {0x2u, 0x8u, 0x800000u}) {
            auto m = idle;
            m.flags |= flag;
            CHECK(refresh_step(m, patched) == Step::Camera);
        }
        auto m = idle;
        m.camera = 7;
        CHECK(refresh_step(m, patched) == Step::Camera);
        m = idle;
        m.request = 1;
        CHECK(refresh_step(m, patched) == Step::Camera);
        for (int state = 0; state <= 255; ++state) {
            m = idle;
            m.machine_state = static_cast<std::uint8_t>(state);
            CHECK(refresh_step(m, patched) == (state == 0 || state == 1 || state == 255 ? Step::Call : Step::Camera));
        }
        m = idle;
        m.flags |= 0x400000;
        CHECK(refresh_step(m, patched) == Step::Pending);
        for (int animals = 0; animals <= 5; ++animals) {
            m = idle;
            m.animals = animals;
            CHECK(refresh_step(m, patched) == (animals == 5 && !patched ? Step::Full : Step::Call));
        }
    }

    // 6. Reading the main object: every field from its place, and refused when a part is missing.
    {
        Memory memory;
        Main m;
        CHECK(memory.load(m) && m.flags == 0x4 && m.camera == 0 && m.animals == 2 && m.request == 0 && m.machine_state == 1);
        memory.values[Memory::kObject + 0x2D4] = 9;
        memory.values[Memory::kApp + 0x28] = 1;
        memory.values[Memory::kMachine + 0x28] = 5;
        CHECK(memory.load(m) && m.camera == 9 && m.request == 1 && m.machine_state == 5);
        for (const auto& [address, value] : Memory{}.values) {
            Memory gone;
            gone.values.erase(address);
            CHECK(!gone.load(m));
        }
        // An object that ended without tracked animals keeps its parts.
        {
            Memory ended;
            ended.values[Memory::kObject + 0x8] |= 0x20000;
            CHECK(!ended.load(m));
        }
        // One that is not set up, or ended with animals, lacks some.
        for (const auto address : {Memory::kObject + 0x270, Memory::kObject + 0x2C8, Memory::kApp + 0x20}) {
            Memory ended;
            ended.values[address] = 0;
            CHECK(!ended.load(m));
        }
    }

    std::puts("bret_lucia tests passed");
    return 0;
}
