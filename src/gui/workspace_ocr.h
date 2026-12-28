#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace openmailstudio::gui::ws {
struct OcrBox {
    // UTF-16 offsets match DOM text offsets. Coordinates refer to the decoded bitmap.
    uint32_t start, length, x, y, width, height;
    uint32_t clockwiseMilliDegrees = 0;
};
struct OcrResult {
    const char* status = "error";
    std::wstring text;
    std::vector<OcrBox> boxes;
    uint32_t width = 0, height = 0;
    double angle = 0;
    bool oneOcr = false;
};
// Called from a dedicated background thread, never the WebView STA.
OcrResult recognizePicture(const std::vector<uint8_t>& bytes) noexcept;
using PictureRecognizer = std::function<OcrResult(const std::vector<uint8_t>&)>;
PictureRecognizer previewRecognizer();
void stopPreviewRecognizer();
int runVisionWorker() noexcept;
} // namespace openmailstudio::gui::ws
