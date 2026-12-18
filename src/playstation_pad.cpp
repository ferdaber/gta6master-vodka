#include "playstation_pad.hpp"

#include "logger.hpp"

#include <hidsdi.h>
#include <setupapi.h>

#include <string>

namespace playstation_pad {

namespace {

const char* kind_name(Kind kind) { return kind == Kind::DualSense ? "DualSense" : "DualShock 4"; }

std::string narrow(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for (const auto c : text) out.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return out;
}

} // namespace

struct Reader::Device {
    HANDLE handle{INVALID_HANDLE_VALUE};
    HANDLE event{};
    OVERLAPPED overlapped{};
    std::vector<std::uint8_t> buffer;
    std::wstring path;
    Kind kind{};
    bool usb{};
    bool pending{};
    std::optional<XINPUT_GAMEPAD> state;

    ~Device() {
        if (handle != INVALID_HANDLE_VALUE) {
            if (pending) {
                // The buffer must outlive the read, so wait for the cancel to land.
                CancelIoEx(handle, &overlapped);
                DWORD ignored{};
                GetOverlappedResult(handle, &overlapped, &ignored, TRUE);
            }
            CloseHandle(handle);
        }
        if (event) CloseHandle(event);
    }

    // Reads every report that is already there and keeps the newest. False when the device is gone.
    bool drain() {
        for (int i = 0; i < 256; ++i) {
            DWORD read{};
            if (!pending) {
                ResetEvent(event);
                overlapped = OVERLAPPED{};
                overlapped.hEvent = event;
                if (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &read, &overlapped)) {
                    take(read);
                    continue;
                }
                if (GetLastError() != ERROR_IO_PENDING) return false;
                pending = true;
            }
            if (!GetOverlappedResult(handle, &overlapped, &read, FALSE)) {
                return GetLastError() == ERROR_IO_INCOMPLETE;
            }
            pending = false;
            take(read);
        }
        return true;
    }

    void take(DWORD size) {
        if (auto pad = parse(kind, usb, buffer.data(), size)) state = pad;
    }
};

Reader::Reader() = default;
Reader::~Reader() = default;

void Reader::scan() {
    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);
    const auto set = SetupDiGetClassDevsW(&hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    SP_DEVICE_INTERFACE_DATA interface_data{sizeof(SP_DEVICE_INTERFACE_DATA)};
    for (DWORD index = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hid_guid, index, &interface_data); ++index) {
        DWORD required{};
        SetupDiGetDeviceInterfaceDetailW(set, &interface_data, nullptr, 0, &required, nullptr);
        if (required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<std::uint8_t> storage(required);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &interface_data, detail, required, nullptr, nullptr)) continue;
        const std::wstring path = detail->DevicePath;
        bool open_already = false;
        for (const auto& device : devices_) open_already = open_already || _wcsicmp(device->path.c_str(), path.c_str()) == 0;
        if (open_already) continue;

        // No access rights are needed to read the IDs, so devices opened exclusively are skipped quietly.
        const HANDLE probe = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (probe == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES attributes{sizeof(HIDD_ATTRIBUTES)};
        const bool got_attributes = HidD_GetAttributes(probe, &attributes) != FALSE;
        CloseHandle(probe);
        if (!got_attributes) continue;
        const auto kind = kind_for_product(attributes.VendorID, attributes.ProductID);
        if (!kind) continue;

        auto device = std::make_unique<Device>();
        device->path = path;
        device->kind = *kind;
        device->handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (device->handle == INVALID_HANDLE_VALUE) {
            gta6master_log::write(std::string("PlayStation controller found (") + kind_name(*kind) +
                ") but it could not be opened for reading, error " + std::to_string(GetLastError()) + ".");
            continue;
        }
        PHIDP_PREPARSED_DATA preparsed{};
        HIDP_CAPS caps{};
        const bool got_caps = HidD_GetPreparsedData(device->handle, &preparsed) &&
            HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS;
        if (preparsed) HidD_FreePreparsedData(preparsed);
        // Only the gamepad collection (Generic Desktop / Game Pad) carries the input report.
        if (!got_caps || caps.UsagePage != 0x01 || caps.Usage != 0x05 || caps.InputReportByteLength < 10) continue;
        device->buffer.resize(caps.InputReportByteLength);
        device->usb = caps.InputReportByteLength == 64;
        device->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!device->event) continue;
        gta6master_log::write(std::string("PlayStation controller connected: ") + kind_name(*kind) +
            (device->usb ? " over USB" : " over Bluetooth") + " (" + narrow(path) + ").");
        devices_.push_back(std::move(device));
    }
    SetupDiDestroyDeviceInfoList(set);
}

std::optional<XINPUT_GAMEPAD> Reader::poll() {
    const auto now = GetTickCount64();
    if (devices_.empty() && now >= next_scan_) {
        // Looking for devices takes a few milliseconds, so only every 3 s and only while none is open.
        next_scan_ = now + 3000;
        scan();
    }
    std::optional<XINPUT_GAMEPAD> combined;
    for (auto it = devices_.begin(); it != devices_.end();) {
        auto& device = **it;
        if (!device.drain()) {
            gta6master_log::write(std::string("PlayStation controller disconnected: ") + kind_name(device.kind) + ".");
            it = devices_.erase(it);
            next_scan_ = 0;
            continue;
        }
        if (device.state) {
            if (!combined) combined = XINPUT_GAMEPAD{};
            const auto& pad = *device.state;
            combined->wButtons |= pad.wButtons;
            if (pad.bLeftTrigger > combined->bLeftTrigger) combined->bLeftTrigger = pad.bLeftTrigger;
            if (pad.bRightTrigger > combined->bRightTrigger) combined->bRightTrigger = pad.bRightTrigger;
            const auto bigger = [](SHORT a, SHORT b) { return (a < 0 ? -a : a) >= (b < 0 ? -b : b) ? a : b; };
            combined->sThumbLX = bigger(combined->sThumbLX, pad.sThumbLX);
            combined->sThumbLY = bigger(combined->sThumbLY, pad.sThumbLY);
            combined->sThumbRX = bigger(combined->sThumbRX, pad.sThumbRX);
            combined->sThumbRY = bigger(combined->sThumbRY, pad.sThumbRY);
        }
        ++it;
    }
    return combined;
}

} // namespace playstation_pad
