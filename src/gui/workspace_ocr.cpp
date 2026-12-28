#include "workspace_ocr.h"
#include "workspace_ocr_bitmap.h"
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Media.Ocr.h>

namespace openmailstudio::gui::ws {
namespace {
bool ideograph(wchar_t c) {
    return (c >= 0x3400 && c <= 0x4dbf) || (c >= 0x4e00 && c <= 0x9fff) ||
           (c >= 0xf900 && c <= 0xfaff);
}
} // namespace
OcrResult recognizePicture(const std::vector<uint8_t>& bytes) noexcept try {
    using namespace winrt::Windows::Media::Ocr;
    winrt::init_apartment();
    struct Apartment {
        ~Apartment() { winrt::uninit_apartment(); }
    } apartment;
    auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
    if (!engine) {
        for (auto language : OcrEngine::AvailableRecognizerLanguages())
            if ((engine = OcrEngine::TryCreateFromLanguage(language)))
                break;
        if (!engine)
            return {"unavailable", {}};
    }
    auto bitmap = ocrBitmap(bytes, OcrEngine::MaxImageDimension());
    auto result = engine.RecognizeAsync(bitmap).get();
    OcrResult out;
    out.status = "ok";
    out.width = bitmap.PixelWidth();
    out.height = bitmap.PixelHeight();
    if (auto angle = result.TextAngle())
        out.angle = angle.Value();
    auto& text = out.text;
    for (const auto& line : result.Lines()) {
        bool first = true;
        for (const auto& word : line.Words()) {
            const auto value = word.Text();
            if (value.empty())
                continue;
            if (!text.empty()) {
                if (first)
                    text += L'\n';
                else if (!ideograph(text.back()) || !ideograph(value[0]))
                    text += L' ';
            }
            first = false;
            if (text.size() + value.size() > 65536 || out.boxes.size() >= 8192)
                return {"limit", {}};
            const auto rect = word.BoundingRect();
            auto pixel = [](float n) { return uint32_t(std::max(0.f, std::round(n))); };
            out.boxes.push_back({uint32_t(text.size()), value.size(), pixel(rect.X), pixel(rect.Y),
                                 std::max(1u, pixel(rect.Width)), std::max(1u, pixel(rect.Height))});
            text += value;
        }
    }
    return out;
} catch (const winrt::hresult_class_not_available&) {
    return {"unavailable", {}};
} catch (...) {
    return {};
}
} // namespace openmailstudio::gui::ws
