#pragma once

// PlayStation controllers (DualShock 4, DualSense, DualSense Edge) are HID devices, not XInput
// ones, so XInputGetState never sees them unless Steam Input or DS4Windows translates them.
// This reads their HID input reports directly and turns them into an XINPUT_GAMEPAD, so the
// controller shortcut and the menu's gamepad navigation work the same with either kind.
//
// Report layouts (byte offsets include the report ID byte):
//   DualSense USB      0x01: sticks 1-4, L2 5, R2 6, buttons 8-10
//   DualSense BT basic 0x01: sticks 1-4, buttons 5-7, L2 8, R2 9 (before the full mode is on)
//   DualSense BT full  0x31: sticks 2-5, L2 6, R2 7, buttons 9-11
//   DualShock 4 USB/BT 0x01: sticks 1-4, buttons 5-7, L2 8, R2 9
//   DualShock 4 BT     0x11: sticks 3-6, buttons 7-9, L2 10, R2 11
// Buttons byte 0: low nibble D-pad hat (0 = up, clockwise, 8 = none), 0x10 Square, 0x20 Cross,
// 0x40 Circle, 0x80 Triangle. Byte 1: 0x01 L1, 0x02 R1, 0x10 Share/Create, 0x20 Options,
// 0x40 L3, 0x80 R3.

#include <windows.h>
#include <xinput.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace playstation_pad {

enum class Kind { DualShock4, DualSense };

inline constexpr std::uint16_t kSonyVendor = 0x054C;

// The kind for a Sony product ID, or nothing for other devices.
inline std::optional<Kind> kind_for_product(std::uint16_t vendor, std::uint16_t product) {
    if (vendor != kSonyVendor) return std::nullopt;
    switch (product) {
    case 0x05C4: case 0x09CC: case 0x0BA0: return Kind::DualShock4;  // v1, v2, USB wireless adapter
    case 0x0CE6: case 0x0DF2: return Kind::DualSense;                 // DualSense, DualSense Edge
    default: return std::nullopt;
    }
}

inline SHORT stick_axis(std::uint8_t value, bool invert) {
    // 0..255 with 128 at rest -> -32768..32767; HID Y grows downwards, XInput Y upwards.
    int centered = static_cast<int>(value) - 128;
    if (invert) centered = -centered - 1;
    const int scaled = centered >= 0 ? centered * 32767 / 127 : centered * 256;
    return static_cast<SHORT>(scaled < -32768 ? -32768 : scaled > 32767 ? 32767 : scaled);
}

// Parses one input report. `usb` tells the DualSense USB 0x01 layout apart from the Bluetooth
// basic 0x01 layout (the USB input report is 64 bytes long, the Bluetooth one 78).
inline std::optional<XINPUT_GAMEPAD> parse(Kind kind, bool usb, const std::uint8_t* data, std::size_t size) {
    if (!data || size == 0) return std::nullopt;
    std::size_t sticks{}, buttons{}, l2{}, r2{};
    const auto id = data[0];
    if (kind == Kind::DualSense && id == 0x01 && usb) { sticks = 1; l2 = 5; r2 = 6; buttons = 8; }
    else if (kind == Kind::DualSense && id == 0x31) { sticks = 2; l2 = 6; r2 = 7; buttons = 9; }
    else if (id == 0x01) { sticks = 1; buttons = 5; l2 = 8; r2 = 9; }
    else if (kind == Kind::DualShock4 && id == 0x11) { sticks = 3; buttons = 7; l2 = 10; r2 = 11; }
    else return std::nullopt;
    std::size_t needed = sticks + 4;
    for (const auto offset : {buttons + 2, l2 + 1, r2 + 1}) needed = offset > needed ? offset : needed;
    if (size < needed) return std::nullopt;

    XINPUT_GAMEPAD pad{};
    const auto b0 = data[buttons];
    const auto b1 = data[buttons + 1];
    static constexpr WORD hat_bits[8] = {
        XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT,
        XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN,
        XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT,
        XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT,
    };
    WORD bits = (b0 & 0x0F) < 8 ? hat_bits[b0 & 0x0F] : 0;
    if (b0 & 0x10) bits |= XINPUT_GAMEPAD_X;      // Square
    if (b0 & 0x20) bits |= XINPUT_GAMEPAD_A;      // Cross
    if (b0 & 0x40) bits |= XINPUT_GAMEPAD_B;      // Circle
    if (b0 & 0x80) bits |= XINPUT_GAMEPAD_Y;      // Triangle
    if (b1 & 0x01) bits |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (b1 & 0x02) bits |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (b1 & 0x10) bits |= XINPUT_GAMEPAD_BACK;   // Share / Create
    if (b1 & 0x20) bits |= XINPUT_GAMEPAD_START;  // Options
    if (b1 & 0x40) bits |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b1 & 0x80) bits |= XINPUT_GAMEPAD_RIGHT_THUMB;
    pad.wButtons = bits;
    pad.bLeftTrigger = data[l2];
    pad.bRightTrigger = data[r2];
    pad.sThumbLX = stick_axis(data[sticks], false);
    pad.sThumbLY = stick_axis(data[sticks + 1], true);
    pad.sThumbRX = stick_axis(data[sticks + 2], false);
    pad.sThumbRY = stick_axis(data[sticks + 3], true);
    return pad;
}

// Finds connected PlayStation controllers (every 3 s while none is open) and reads their reports without blocking. Owned and
// polled by one thread (the menu thread). Other readers, the game included, keep receiving
// every report: each open HID handle gets its own copy.
class Reader {
public:
    Reader();
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // Reads every pending report and returns the buttons of all connected pads combined, or
    // nothing when none is connected.
    std::optional<XINPUT_GAMEPAD> poll();

private:
    struct Device;
    void scan();
    std::vector<std::unique_ptr<Device>> devices_;
    unsigned long long next_scan_{};
};

} // namespace playstation_pad
