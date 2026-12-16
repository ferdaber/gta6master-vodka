#pragma once

// Minimal 24-bit image with PNG load and save through WIC, so the preview needs no image library.

#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace ui_preview {

struct Image {
    int width{};
    int height{};
    std::vector<std::uint8_t> bgr; // 3 bytes per pixel, no row padding.

    Image() = default;
    Image(int w, int h) : width(w), height(h), bgr(static_cast<std::size_t>(w) * h * 3) {}

    [[nodiscard]] std::uint8_t* at(int x, int y) { return &bgr[(static_cast<std::size_t>(y) * width + x) * 3]; }
    [[nodiscard]] const std::uint8_t* at(int x, int y) const {
        return &bgr[(static_cast<std::size_t>(y) * width + x) * 3];
    }

    [[nodiscard]] Image rows(int top, int count) const {
        Image part(width, count);
        std::copy_n(bgr.begin() + static_cast<std::size_t>(top) * width * 3, part.bgr.size(), part.bgr.begin());
        return part;
    }

    void outline(int left, int top, int right, int bottom, int thickness) {
        for (int y = std::max(0, top); y < std::min(height, bottom); ++y)
            for (int x = std::max(0, left); x < std::min(width, right); ++x) {
                if (x >= left + thickness && x < right - thickness && y >= top + thickness && y < bottom - thickness)
                    continue;
                auto* p = at(x, y);
                p[0] = 60, p[1] = 60, p[2] = 255;
            }
    }

    void paste(const Image& other, int left) {
        for (int y = 0; y < std::min(height, other.height); ++y)
            std::copy_n(other.at(0, y), static_cast<std::size_t>(other.width) * 3, at(left, y));
    }
};

// Pixels that differ visibly; a size change counts the rows that only one image has.
inline std::size_t changed_pixels(const Image& a, const Image& b) {
    if (a.width != b.width) return static_cast<std::size_t>(std::max(a.width, b.width)) * std::max(a.height, b.height);
    const int common = std::min(a.height, b.height);
    std::size_t changed = static_cast<std::size_t>(std::abs(a.height - b.height)) * a.width;
    for (int y = 0; y < common; ++y)
        for (int x = 0; x < a.width; ++x) {
            const auto *p = a.at(x, y), *q = b.at(x, y);
            if (std::abs(p[0] - q[0]) > 8 || std::abs(p[1] - q[1]) > 8 || std::abs(p[2] - q[2]) > 8) ++changed;
        }
    return changed;
}

inline IWICImagingFactory* wic() {
    static Microsoft::WRL::ComPtr<IWICImagingFactory> factory = [] {
        Microsoft::WRL::ComPtr<IWICImagingFactory> created;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&created));
        return created;
    }();
    return factory.Get();
}

inline bool save_png(const Image& image, const std::wstring& path) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    auto format = GUID_WICPixelFormat24bppBGR;
    const UINT stride = static_cast<UINT>(image.width) * 3;
    return wic() && SUCCEEDED(wic()->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic()->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(static_cast<UINT>(image.width), static_cast<UINT>(image.height))) &&
        SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat24bppBGR &&
        SUCCEEDED(frame->WritePixels(static_cast<UINT>(image.height), stride, static_cast<UINT>(image.bgr.size()),
            const_cast<BYTE*>(image.bgr.data()))) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

inline bool load_png(const std::wstring& path, Image& image) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT width{}, height{};
    if (!wic() || FAILED(wic()->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic()->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone,
            nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->GetSize(&width, &height))) return false;
    image = Image(static_cast<int>(width), static_cast<int>(height));
    return SUCCEEDED(converter->CopyPixels(nullptr, width * 3, static_cast<UINT>(image.bgr.size()), image.bgr.data()));
}

} // namespace ui_preview
