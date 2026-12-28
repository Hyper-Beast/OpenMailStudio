#pragma once
#include <algorithm>
#include <cmath>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>

namespace openmailstudio::gui::ws {
// Both engines decode the same validated image, including EXIF orientation.
inline winrt::Windows::Graphics::Imaging::SoftwareBitmap
ocrBitmap(winrt::array_view<const uint8_t> bytes, uint32_t maxDimension) {
    using namespace winrt::Windows::Graphics::Imaging;
    using namespace winrt::Windows::Storage::Streams;
    InMemoryRandomAccessStream stream;
    DataWriter writer(stream);
    writer.WriteBytes(bytes);
    writer.StoreAsync().get();
    writer.DetachStream();
    stream.Seek(0);
    auto decoder = BitmapDecoder::CreateAsync(stream).get();
    double w = decoder.PixelWidth(), h = decoder.PixelHeight();
    if (!w || !h)
        throw winrt::hresult_invalid_argument();
    const double scale = std::min({1., maxDimension / std::max(w, h),
                                   std::sqrt(10000000. / (w * h))});
    BitmapTransform transform;
    transform.ScaledWidth(std::max(1u, uint32_t(w * scale)));
    transform.ScaledHeight(std::max(1u, uint32_t(h * scale)));
    return decoder.GetSoftwareBitmapAsync(
        BitmapPixelFormat::Bgra8, BitmapAlphaMode::Premultiplied, transform,
        ExifOrientationMode::RespectExifOrientation, ColorManagementMode::DoNotColorManage).get();
}
} // namespace openmailstudio::gui::ws
