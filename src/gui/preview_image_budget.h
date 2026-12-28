#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>

#include "openmailstudio/msg/viewer_limits.h"
#include "preview_gif.h"

namespace openmailstudio::gui {
struct PreviewImagePool {
    uint64_t encoded = 0, pixels = 0;
};

// Probe dimensions through the OS codec API; never allocate a decoded bitmap.
// IWICBitmapFrameDecode::GetSize and GIF logical-screen metadata are documented at
// https://learn.microsoft.com/windows/win32/wic/-wic-native-image-format-metadata-queries
inline uint64_t preview_image_pixels(std::span<const uint8_t> bytes) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    if (bytes.empty() || bytes.size() > msg::viewer_limits::image_file ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),
                                            static_cast<DWORD>(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                WICDecodeMetadataCacheOnDemand, &decoder)))
        return 0;
    UINT frames = 0, width = 0, height = 0;
    if (FAILED(decoder->GetFrameCount(&frames)) || !frames || frames > 512)
        return 0;
    GUID format{};
    if (FAILED(decoder->GetContainerFormat(&format)))
        return 0;
    if (format == GUID_ContainerFormatGif) {
        ComPtr<IWICMetadataQueryReader> metadata;
        if (FAILED(decoder->GetMetadataQueryReader(&metadata)))
            return 0;
        auto dimension = [&](const wchar_t* name) {
            PROPVARIANT value{};
            const auto hr = metadata->GetMetadataByName(name, &value);
            UINT result = SUCCEEDED(hr) && value.vt == VT_UI2 ? value.uiVal : 0;
            PropVariantClear(&value);
            return result;
        };
        width = dimension(L"/logscrdesc/Width");
        height = dimension(L"/logscrdesc/Height");
        if (!width || !height)
            return 0;
    }
    for (UINT n = 0; n < frames; ++n) {
        ComPtr<IWICBitmapFrameDecode> frame;
        UINT w = 0, h = 0;
        if (FAILED(decoder->GetFrame(n, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
            return 0;
        width = (std::max)(width, w);
        height = (std::max)(height, h);
    }
    // Charge WIC-reported frames as full canvases, including GIF disposal buffers.
    // Browser-only extensions (for example APNG animation) may expose more frames;
    // this admission estimate is not a browser allocation/commitment hard cap.
    // Saturation avoids overflow and lets the caller report a budget limit.
    const auto pixels = uint64_t{width} * height;
    return pixels > msg::viewer_limits::image_pixels / frames ? msg::viewer_limits::image_pixels + 1
                                                              : pixels * frames;
}

class PreviewImageBudget {
    struct Charge {
        uint64_t encoded = 0, pixels = 0;
        bool still = false;
    };
    std::shared_ptr<PreviewImagePool> pool_;
    std::map<std::string, Charge> resources_;
    uint64_t encoded_ = 0, pixels_ = 0;

  public:
    PreviewImageBudget() = default;
    PreviewImageBudget(const PreviewImageBudget&) = delete;
    PreviewImageBudget& operator=(const PreviewImageBudget&) = delete;
    ~PreviewImageBudget() { clear(); }
    void bind(std::shared_ptr<PreviewImagePool> pool) {
        clear();
        pool_ = std::move(pool);
    }
    void clear() {
        if (pool_) {
            pool_->encoded -= encoded_;
            pool_->pixels -= pixels_;
        }
        encoded_ = pixels_ = 0;
        resources_.clear();
    }
    // Reserve once per URL before accumulating a resource. Failed resources stay
    // charged until selection changes, so retries cannot bypass the mail budget.
    bool reserve(const std::string& url, uint64_t bytes) {
        using namespace msg::viewer_limits;
        if (auto it = resources_.find(url); it != resources_.end())
            return bytes == it->second.encoded;
        if (!pool_ || bytes > image_file || bytes > message_images - encoded_ ||
            bytes > 2 * message_images - pool_->encoded)
            return false;
        resources_.emplace(url, Charge{bytes, 0});
        encoded_ += bytes;
        pool_->encoded += bytes;
        return true;
    }
    std::string validate(const std::string& url, std::span<const uint8_t> bytes) {
        return validate_impl(url, bytes, nullptr);
    }
    std::string validate_reader(const std::string& url, std::vector<uint8_t>& copy) {
        return validate_impl(url, copy, &copy);
    }

  private:
    std::string validate_impl(const std::string& url, std::span<const uint8_t> bytes,
                              std::vector<uint8_t>* reader) {
        using namespace msg::viewer_limits;
        auto it = resources_.find(url);
        if (it == resources_.end() || it->second.encoded != bytes.size())
            return "preview.image_budget";
        auto& charge = it->second;
        if (charge.pixels && !charge.still)
            return {};
        auto pixels = charge.still ? image_pixels + 1 : preview_image_pixels(bytes);
        // The full encoded length stays reserved. Only shorten a disposable
        // reader response, and recheck its canvas under the normal limits.
        if (pixels > image_pixels && reader && retain_first_gif_frame(*reader)) {
            pixels = preview_image_pixels(*reader);
            if (charge.still)
                return pixels == charge.pixels ? "" : "preview.image_pixel_limit";
        }
        if (!pixels)
            return "preview.image_dimensions";
        if (pixels > image_pixels || pixels > message_pixels - pixels_ ||
            pixels > shared_pixels - pool_->pixels)
            return "preview.image_pixel_limit";
        charge.still = reader && reader->size() < charge.encoded;
        charge.pixels = pixels;
        pixels_ += pixels;
        pool_->pixels += pixels;
        return {};
    }
};
} // namespace openmailstudio::gui
