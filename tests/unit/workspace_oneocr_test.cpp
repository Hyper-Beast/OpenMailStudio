// Opt-in integration test. No user images, mail, network, or installed OCR language required.
#include "workspace_ocr.h"
#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace ws = openmailstudio::gui::ws;

static std::vector<uint8_t> picture() {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), 480, -108, 1, 32, BI_RGB};
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(BITMAPINFOHEADER);
    file.bfSize = file.bfOffBits + 480 * 108 * 4;
    std::vector<uint8_t> result(file.bfSize);
    memcpy(result.data(), &file, sizeof(file));
    memcpy(result.data() + sizeof(file), &info.bmiHeader, sizeof(info.bmiHeader));
    HDC dc = CreateCompatibleDC(nullptr);
    void* pixels = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    auto font = CreateFontW(-52, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    if (!bitmap || !font || !dc)
        throw std::runtime_error("GDI fixture");
    SelectObject(dc, bitmap);
    SelectObject(dc, font);
    PatBlt(dc, 0, 0, 480, 108, WHITENESS);
    TextOutW(dc, 24, 20, L"TEST 234567", 11);
    GdiFlush();
    memcpy(result.data() + file.bfOffBits, pixels, file.bfSize - file.bfOffBits);
    DeleteDC(dc);
    DeleteObject(bitmap);
    DeleteObject(font);
    return result;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--picture-worker") {
        if (GetEnvironmentVariableW(L"OPENMAILSTUDIO_TEST_WORKER_EXIT", nullptr, 0))
            return 1;
        return ws::runVisionWorker();
    }
    auto image = picture();
    {
        auto read = ws::previewRecognizer();
        for (int i = 0; i < 2; ++i) {
            auto result = read(image);
            if (!result.oneOcr || result.width != 480 || result.height != 108 ||
                result.boxes.empty() || result.text.find(L"234567") == std::wstring::npos) {
                std::cerr << "Snipping Tool provider did not recognize the fixture\n";
                return 1;
            }
            for (const auto& box : result.boxes)
                if (!box.length || box.start + box.length > result.text.size() ||
                    !box.width || !box.height || box.x >= 480 || box.y >= 108 ||
                    box.clockwiseMilliDegrees >= 360000)
                    return 2;
        }
        ws::stopPreviewRecognizer();
        if (!read(image).text.empty())
            return 5;
    }
    // Only this test host simulates an unavailable provider in its next child.
    if (!SetEnvironmentVariableW(L"OPENMAILSTUDIO_TEST_WORKER_EXIT", L"1"))
        return 3;
    auto baseline = ws::recognizePicture(image);
    auto fallback = ws::previewRecognizer()(image);
    if (fallback.oneOcr || fallback.text != baseline.text ||
        std::string_view(fallback.status) != baseline.status || fallback.boxes.size() != baseline.boxes.size())
        return 4;
    return 0;
}
