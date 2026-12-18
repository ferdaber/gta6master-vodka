#include "playstation_pad.hpp"

#include <array>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

// A report at rest (sticks centred, hat released) with the given buttons and triggers placed
// at the layout's offsets.
template <std::size_t N>
std::array<std::uint8_t, N> report(std::uint8_t id, std::size_t sticks, std::size_t buttons, std::size_t l2,
    std::size_t r2, std::uint8_t b0, std::uint8_t b1, std::uint8_t left = 0, std::uint8_t right = 0) {
    std::array<std::uint8_t, N> data{};
    data[0] = id;
    for (std::size_t i = 0; i < 4; ++i) data[sticks + i] = 0x80;
    data[buttons] = b0;
    data[buttons + 1] = b1;
    data[l2] = left;
    data[r2] = right;
    return data;
}

} // namespace

int main() {
    using namespace playstation_pad;

    // Product IDs.
    CHECK(kind_for_product(0x054C, 0x0CE6) == Kind::DualSense);
    CHECK(kind_for_product(0x054C, 0x0DF2) == Kind::DualSense);
    CHECK(kind_for_product(0x054C, 0x09CC) == Kind::DualShock4);
    CHECK(kind_for_product(0x054C, 0x05C4) == Kind::DualShock4);
    CHECK(!kind_for_product(0x045E, 0x0CE6));
    CHECK(!kind_for_product(0x054C, 0x0268));  // DualShock 3: not supported

    constexpr WORD combo = XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT;

    // DualSense over USB: R1 + D-pad Left (hat 6) is the shortcut.
    {
        const auto data = report<64>(0x01, 1, 8, 5, 6, 0x06, 0x02, 0, 200);
        const auto pad = parse(Kind::DualSense, true, data.data(), data.size());
        CHECK(pad);
        CHECK(pad->wButtons == combo);
        CHECK(pad->bRightTrigger == 200);
        CHECK(pad->sThumbLX > -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE && pad->sThumbLX < XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
        CHECK(pad->sThumbLY > -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE && pad->sThumbLY < XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    }
    // Same bytes read as the Bluetooth basic layout would be misread: the flag matters.
    {
        const auto data = report<78>(0x01, 1, 5, 8, 9, 0x48, 0x00);  // Circle, hat released
        const auto pad = parse(Kind::DualSense, false, data.data(), data.size());
        CHECK(pad);
        CHECK(pad->wButtons == XINPUT_GAMEPAD_B);
    }
    // DualSense over Bluetooth, full report 0x31.
    {
        const auto data = report<78>(0x31, 2, 9, 6, 7, 0x26, 0x02);  // Cross + left + R1
        const auto pad = parse(Kind::DualSense, false, data.data(), data.size());
        CHECK(pad);
        CHECK(pad->wButtons == (combo | XINPUT_GAMEPAD_A));
    }
    // DualShock 4 over USB and over Bluetooth (0x11).
    {
        const auto usb = report<64>(0x01, 1, 5, 8, 9, 0x96, 0x21);  // Square + Triangle + left, L1 + Options
        const auto pad = parse(Kind::DualShock4, true, usb.data(), usb.size());
        CHECK(pad);
        CHECK(pad->wButtons == (XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_DPAD_LEFT |
            XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_START));
        const auto bt = report<547>(0x11, 3, 7, 10, 11, 0x06, 0x02);
        const auto bt_pad = parse(Kind::DualShock4, false, bt.data(), bt.size());
        CHECK(bt_pad);
        CHECK(bt_pad->wButtons == combo);
    }
    // Diagonals and the released hat.
    {
        auto data = report<64>(0x01, 1, 8, 5, 6, 0x05, 0x00);
        auto pad = parse(Kind::DualSense, true, data.data(), data.size());
        CHECK(pad && pad->wButtons == (XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT));
        data[8] = 0x07;
        pad = parse(Kind::DualSense, true, data.data(), data.size());
        CHECK(pad && pad->wButtons == (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT));
        data[8] = 0x08;
        pad = parse(Kind::DualSense, true, data.data(), data.size());
        CHECK(pad && pad->wButtons == 0);
    }
    // Sticks: full left/up and right/down, Y flipped to XInput's up-is-positive.
    {
        auto data = report<64>(0x01, 1, 8, 5, 6, 0x08, 0x00);
        data[1] = 0x00; data[2] = 0x00; data[3] = 0xFF; data[4] = 0xFF;
        const auto pad = parse(Kind::DualSense, true, data.data(), data.size());
        CHECK(pad);
        CHECK(pad->sThumbLX == -32768);
        CHECK(pad->sThumbLY == 32767);
        CHECK(pad->sThumbRX == 32767);
        CHECK(pad->sThumbRY == -32768);
    }
    // Unknown report IDs and short reports are ignored.
    {
        const auto other = report<64>(0x02, 1, 8, 5, 6, 0x06, 0x02);
        CHECK(!parse(Kind::DualSense, true, other.data(), other.size()));
        const auto data = report<64>(0x01, 1, 8, 5, 6, 0x06, 0x02);
        CHECK(!parse(Kind::DualSense, true, data.data(), 9));
        CHECK(!parse(Kind::DualSense, true, nullptr, 0));
        const auto ds4_31 = report<78>(0x31, 2, 9, 6, 7, 0x06, 0x02);
        CHECK(!parse(Kind::DualShock4, false, ds4_31.data(), ds4_31.size()));
    }
    std::puts("playstation_pad: all checks passed");
    return 0;
}
