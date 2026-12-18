#include "script_statics.hpp"

#include <cstdio>
#include <cstring>
#include <map>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

// Sparse byte memory: anything that was not written is unreadable.
class FakeMemory final : public script_context::MemoryReader {
public:
    template <typename T>
    void put(std::uintptr_t address, T value) {
        unsigned char raw[sizeof(T)];
        std::memcpy(raw, &value, sizeof(T));
        for (std::size_t i = 0; i < sizeof(T); ++i) bytes_[address + i] = raw[i];
    }
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        for (std::size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(address + i);
            if (it == bytes_.end()) return false;
            static_cast<unsigned char*>(out)[i] = it->second;
        }
        return true;
    }

private:
    std::map<std::uintptr_t, unsigned char> bytes_;
};

constexpr std::uintptr_t kContext = 0x100000, kRoot = 0x200000, kTable = 0x300000, kStatics = 0x400000;
constexpr std::uintptr_t kProgramA = 0x500000, kProgramB = 0x600000;
constexpr std::uint32_t kRootHash = 0x5B5EEFFE, kHashA = 0xC3607FD5, kHashB = 0x0E8E47D1;

// Root statics 0x100 bytes, then A with 0x498, then B (last).
FakeMemory world() {
    FakeMemory m;
    m.put<std::uint32_t>(kContext + 0x348, 7);
    m.put<std::uint8_t>(kContext + 0x344, 2);
    m.put<std::uint64_t>(kContext + 0x270, kRoot);
    m.put<std::uint64_t>(kContext + 0x2C0, kStatics);
    m.put<std::uint32_t>(kRoot + 0x10, kRootHash);
    m.put<std::uint32_t>(kRoot + 0x144, 3);
    m.put<std::uint64_t>(kRoot + 0x148, kTable);
    m.put<std::uint64_t>(kTable, 0);
    m.put<std::uint32_t>(kTable + 0x0C, 0);
    m.put<std::uint64_t>(kTable + 24, kProgramA);
    m.put<std::uint32_t>(kTable + 24 + 0x0C, 0x100);
    m.put<std::uint64_t>(kTable + 48, kProgramB);
    m.put<std::uint32_t>(kTable + 48 + 0x0C, 0x598);
    m.put<std::uint32_t>(kProgramA + 0x10, kHashA);
    m.put<std::uint32_t>(kProgramB + 0x10, kHashB);
    return m;
}

} // namespace

int main() {
    using namespace script_statics;

    // 1. Imports, the last import, and the root itself.
    {
        const auto m = world();
        const auto a = locate(m, kContext, kHashA);
        CHECK(a.ok() && a.program == kProgramA && a.size == 0x498);
        CHECK(address(m, a, 0x238, 8) == kStatics + 0x100 + 0x238);
        const auto b = locate(m, kContext, kHashB);
        CHECK(b.ok() && b.size == 0);
        CHECK(address(m, b, 0x10, 8) == kStatics + 0x598 + 0x10);
        const auto root = locate(m, kContext, kRootHash);
        CHECK(root.ok() && root.program == kRoot && root.size == 0x100);
        CHECK(address(m, root, 0x20, 4) == kStatics + 0x20);
    }
    // 2. Never outside the program's own statics.
    {
        const auto m = world();
        const auto a = locate(m, kContext, kHashA);
        CHECK(address(m, a, 0x490, 8) != 0);
        CHECK(address(m, a, 0x491, 8) == 0);
        CHECK(address(m, a, 0xFFFFFFF8u, 8) == 0);
    }
    // 3. Refusals.
    {
        CHECK(!locate(world(), kContext, 0x12345678).ok());
        CHECK(!locate(FakeMemory{}, kContext, kHashA).ok());
        CHECK(!Location{}.ok());
        auto m = world();
        m.put<std::uint32_t>(kProgramB + 0x10, kHashA);  // named twice
        CHECK(!locate(m, kContext, kHashA).ok());
        m = world();
        m.put<std::uint32_t>(kTable + 48 + 0x0C, 0x80);  // offsets run backwards
        CHECK(!locate(m, kContext, kHashA).ok());
        m = world();
        m.put<std::uint32_t>(kRoot + 0x144, 100000);
        CHECK(!locate(m, kContext, kHashA).ok());
    }
    // 4. A location stops working when its context ends or changes.
    {
        const auto a = locate(world(), kContext, kHashA);
        auto m = world(); m.put<std::uint8_t>(kContext + 0x344, 5);
        CHECK(address(m, a, 0x238, 8) == 0);
        m = world(); m.put<std::uint32_t>(kContext + 0x348, 8);
        CHECK(address(m, a, 0x238, 8) == 0);
        m = world(); m.put<std::uint64_t>(kContext + 0x270, kProgramB);
        CHECK(address(m, a, 0x238, 8) == 0);
        m = world(); m.put<std::uint64_t>(kTable + 24, kProgramB);
        CHECK(address(m, a, 0x238, 8) == 0);
        m = world(); m.put<std::uint64_t>(kContext + 0x2C0, 0);
        CHECK(address(m, a, 0x238, 8) == 0);
        m = world(); m.put<std::uint64_t>(kContext + 0x2C0, 0x700000);  // the block moved: followed
        CHECK(address(m, a, 0x238, 8) == 0x700000 + 0x100 + 0x238);
    }
    std::puts("script_statics: ok");
    return 0;
}
