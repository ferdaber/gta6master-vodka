#include "script_heap.hpp"

#include <Windows.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

// Only the Lua pattern search asks for it.
namespace native_invoker {
std::uintptr_t game_image_base() noexcept { return 0; }
}  // namespace native_invoker

namespace {

using script_heap::Found;
using script_heap::Type;

constexpr std::uint64_t kHash = 0x1122334455667788ull;
constexpr std::uint32_t kProgram = 0xA4DA4D5B;

std::uintptr_t address_of(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }

template <typename T>
void put(void* at, std::size_t offset, T value) {
    std::memcpy(static_cast<std::uint8_t*>(at) + offset, &value, sizeof(value));
}

// A program with a table of type records, as the game loads it.
struct Program {
    alignas(8) std::array<std::uint8_t, 0x200> header{};
    alignas(8) std::array<std::uint8_t, 4 * 0x88> types{};
    explicit Program(std::uint32_t hash = kProgram) {
        put(header.data(), 0x10, hash);
        put(header.data(), 0x28, std::uint32_t{4});
        put(header.data(), 0x30, address_of(types.data()));
        for (std::size_t i = 0; i < 4; ++i) type(i, 0x100 + i);
    }
    void type(std::size_t index, std::uint64_t hash) {
        put(types.data(), index * 0x88 + 0x10, hash);
        put(types.data(), index * 0x88 + 0x50, address_of(header.data()));
    }
    std::uintptr_t record(std::size_t index) const { return address_of(types.data()) + index * 0x88; }
    std::uintptr_t address() const { return address_of(header.data()); }
};

struct Space {
    static constexpr std::size_t kSize = 0x30000;
    std::uint8_t* memory = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, kSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    ~Space() { VirtualFree(memory, 0, MEM_RELEASE); }
    std::uintptr_t object(std::size_t offset, std::uintptr_t record) {
        put(memory, offset, 0x5A00000000000000ull | record);  // the high byte holds GC bits
        return address_of(memory) + offset;
    }
};

// The code prepare() looks for, with the two globals it names behind it.
struct Globals {
    alignas(8) std::array<std::uint8_t, 0x80> code{
        0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x89, 0x1E, 0x48, 0x8D, 0x88, 0xFF, 0xFF, 0x1F, 0x00, 0x48, 0x39, 0xD8, 0x0F, 0x96,
        0xC0, 0x48, 0x39, 0xD9, 0x0F, 0x93, 0xC1, 0x20, 0xC1, 0x80, 0xF9, 0x01, 0x75, 0x00, 0x48, 0x2B, 0x35};
    Globals(const Space& old_space, const Space& young_space) {
        put(code.data(), 3, std::int32_t{0x60 - 7});
        put(code.data(), 39, std::int32_t{0x68 - 43});
        put(code.data(), 0x60, address_of(young_space.memory));
        put(code.data(), 0x68, address_of(old_space.memory));
        script_heap::prepare(address_of(code.data()), address_of(code.data()) + 0x60);
    }
};

std::vector<std::uintptr_t> all(const Type& type) {
    std::vector<std::uintptr_t> out;
    Found none;
    const auto collect = [](void* user, std::uintptr_t object) noexcept {
        static_cast<std::vector<std::uintptr_t>*>(user)->push_back(object);
        return false;
    };
    if (script_heap::find_matching(type, collect, &out, none) || none.object || none.record) out.clear();
    return out;
}

}  // namespace

int main() {
    using List = std::vector<std::uintptr_t>;
    Program program, other, foreign{0x1234};
    program.type(2, kHash);
    other.type(0, kHash);
    foreign.type(0, kHash);
    const Type by_hash{kHash, kProgram}, by_program{kHash, kProgram, program.address()};

    Space old_space, young_space;
    const auto first = old_space.object(0x100, program.record(2));
    old_space.object(0x200, program.record(1));       // another type
    old_space.object(0x300, foreign.record(0));       // the same type hash in another program
    old_space.object(0x400, first);                   // a reference, not a header
    const auto second = old_space.object(0x20000, program.record(2));
    const auto third = young_space.object(0x80, program.record(2));

    // Both ways of finding the type give the same objects, in the same order.
    {
        const Globals globals(old_space, young_space);
        CHECK(script_heap::available());
        for (const auto& type : {by_hash, by_program}) {
            CHECK((all(type) == List{first, second, third}));
            Found found;
            CHECK(script_heap::find_first(type, found));
            CHECK(found.object == first && found.record == program.record(2) && found.program == program.address());
            CHECK(script_heap::still_there(found.object, found.record));
        }
        // An object of another loaded copy of the program does not count when the program is given.
        old_space.object(0x50, other.record(0));
        CHECK((all(by_program) == List{first, second, third}));
        CHECK((all({kHash, kProgram, other.address()}) == List{address_of(old_space.memory) + 0x50}));
        std::memset(old_space.memory + 0x50, 0, 8);
        CHECK(all({0x999, kProgram, program.address()}).empty() && all({kHash, 0x999, program.address()}).empty());
    }

    // One memory block behind both globals is read once.
    {
        const Globals globals(old_space, old_space);
        for (const auto& type : {by_hash, by_program}) CHECK((all(type) == List{first, second}));
    }

    // Without one clear record in the program's table the heap is searched the slow way, with the same result.
    {
        const Globals globals(old_space, young_space);
        const auto good = program;
        const auto same = [&] { return all(by_program) == List{first, second, third}; };
        put(program.header.data(), 0x28, std::uint32_t{0});  // not in the table
        CHECK(same());
        put(program.header.data(), 0x28, std::uint32_t{0xFFFFFFFF});
        CHECK(same());
        program.header = good.header;
        put(program.header.data(), 0x30, std::uintptr_t{0x10008});  // the table can't be read
        CHECK(same());
        program.header = good.header;
        program.type(3, kHash);  // twice
        CHECK(same());
        program.type(3, 0x103);
        put(program.types.data(), 2 * 0x88 + 0x50, foreign.address());  // the record names another program
        CHECK(all(by_program).empty());
    }

    std::puts("script_heap: all checks passed");
    return 0;
}
