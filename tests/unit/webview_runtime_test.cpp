#define NOMINMAX
// clang-format off
#include <windows.h>
#include <commctrl.h>
// clang-format on
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../src/gui/webview_runtime.h"

using namespace openmailstudio::gui;
using namespace openmailstudio::gui::webview;
namespace {
_Post_satisfies_(value) void check(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
struct Step {
    int button;
    bool installed;
};
struct Scenario {
    bool installed = false, launchWorks = true, correctUrl = true, correctLabel = true;
    int probes = 0, downloads = 0;
    size_t tick = 0;
    std::vector<Step> steps;
    std::wstring installLabel;
    std::filesystem::path capture;
};
Scenario* current = nullptr;
bool probe() {
    ++current->probes;
    return current->installed;
}
bool download(HWND, const wchar_t* url) {
    ++current->downloads;
    current->correctUrl &= std::wstring_view(url) == installerUrl;
    return current->launchWorks;
}
void screenshot(HWND window, const std::filesystem::path& path) {
    RECT rect{};
    GetWindowRect(window, &rect);
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    HDC dc = GetDC(window), memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    const auto old = SelectObject(memory, bitmap);
    const bool printed = PrintWindow(window, memory, 2) != FALSE;
    SelectObject(memory, old);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    std::vector<unsigned char> data(static_cast<size_t>(width) * height * 4);
    const bool read = GetDIBits(memory, bitmap, 0, height, data.data(), &info, DIB_RGB_COLORS) != 0;
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, dc);
    if (!printed || !read)
        return;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(data.size());
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&header), sizeof(header));
    output.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
}
void CALLBACK tick(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    auto& s = *current;
    if (s.tick == 0) {
        s.correctLabel = false;
        EnumChildWindows(
            hwnd,
            [](HWND child, LPARAM data) -> BOOL {
                auto& scenario = *reinterpret_cast<Scenario*>(data);
                wchar_t label[1024]{};
                GetWindowTextW(child, label, 1024);
                if (label == scenario.installLabel)
                    scenario.correctLabel = true;
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&s));
        if (!s.capture.empty())
            screenshot(hwnd, s.capture);
    }
    if (s.tick >= s.steps.size()) {
        KillTimer(hwnd, id);
        SendMessageW(hwnd, TDM_CLICK_BUTTON, IDCANCEL, 0);
        return;
    }
    const auto step = s.steps[s.tick++];
    s.installed = step.installed;
    SendMessageW(hwnd, TDM_CLICK_BUTTON, step.button, 0);
}
LRESULT CALLBACK hook(int code, WPARAM w, LPARAM l) {
    if (code == HCBT_ACTIVATE) {
        const auto hwnd = reinterpret_cast<HWND>(w);
        wchar_t name[64]{};
        GetClassNameW(hwnd, name, 64);
        if (std::wstring_view(name) == L"#32770")
            SetTimer(hwnd, 90, 200, tick);
    }
    return CallNextHookEx(nullptr, code, w, l);
}
RuntimeChoice run(Scenario& s, const Strings& strings) {
    current = &s;
    s.installLabel = strings.get(Text::runtime_install);
    const auto h = SetWindowsHookExW(WH_CBT, hook, nullptr, GetCurrentThreadId());
    check(h != nullptr, "install test dialog hook");
    const auto result = ensure_runtime(nullptr, strings, {probe, download});
    UnhookWindowsHookEx(h);
    check(s.correctUrl, "only Microsoft Evergreen URL is passed to browser launcher");
    check(s.correctLabel, "native install button is localized");
    return result;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    try {
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        check(SUCCEEDED(apartment), "initialize COM");
        const auto evidence = argc == 2 ? std::filesystem::path(argv[1]) : std::filesystem::path();
        if (!evidence.empty())
            std::filesystem::create_directories(evidence);
        Scenario present;
        present.installed = true;
        check(run(present, Strings({L"en"})) == RuntimeChoice::ready && !present.tick &&
                  !present.downloads && present.probes == 1,
              "installed runtime proceeds with no dialog or network");
        for (const auto& catalog : kCatalogs) {
            const auto lang = from_utf8(std::string(catalog.locale));
            Scenario cancel;
            cancel.steps = {{IDCANCEL, false}};
            if (!evidence.empty())
                cancel.capture = evidence / (std::string(catalog.locale) + ".bmp");
            check(run(cancel, Strings({lang})) == RuntimeChoice::canceled && !cancel.downloads &&
                      cancel.tick == 1,
                  "missing runtime cancel never downloads");
        }
        Scenario install;
        install.steps = {{installButton, false}, {retryButton, false}, {retryButton, true}};
        check(run(install, Strings({L"zh-Hans"})) == RuntimeChoice::ready &&
                  install.downloads == 1 && install.tick == 3 && install.probes == 3,
              "download stays open, failed recheck stays open, installed runtime proceeds");
        Scenario failed;
        failed.launchWorks = false;
        failed.steps = {{installButton, false}, {IDCANCEL, false}};
        check(run(failed, Strings({L"en"})) == RuntimeChoice::canceled && failed.downloads == 1 &&
                  failed.tick == 2,
              "browser launch failure stays in dialog and never grants ready");
        Scenario fallback;
        fallback.steps = {{fallbackButton, false}};
        check(run(fallback, Strings({L"en"})) == RuntimeChoice::fallback && !fallback.downloads,
              "native fallback stays distinct from runtime ready");
        std::printf("Native Runtime dialog passed: 10 locales, "
                    "installed/cancel/download/retry/error/fallback; live probe=%s\n",
                    runtime_available() ? "available" : "unavailable");
        CoUninitialize();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
