#define NOMINMAX
// clang-format off
#include <windows.h>
#include <commctrl.h>
// clang-format on
#include <filesystem>
#include <fstream>
#include <functional>

#include "../../src/gui/viewer.h"
#include "../browse_fixture.h"
#include "test_support.h"
namespace gui = openmailstudio::gui;
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        if (message.message != WM_QUIT) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
}
bool until(const std::function<bool()>& done) {
    auto deadline = GetTickCount64() + 10000;
    while (GetTickCount64() < deadline) {
        pump();
        if (done())
            return true;
        Sleep(5);
    }
    return false;
}
std::wstring text(HWND window) {
    std::wstring value(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    value.resize(GetWindowTextW(window, value.data(), static_cast<int>(value.size())));
    return value;
}
bool capture(HWND window, const std::filesystem::path& path) {
    RECT r{};
    GetClientRect(window, &r);
    HDC dc = GetDC(window), memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
    auto old = SelectObject(memory, bitmap);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    pump();
    Sleep(30);
    BOOL printed = PrintWindow(window, memory, PW_CLIENTONLY | 2);
    SelectObject(memory, old);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB};
    std::vector<uint8_t> pixels(static_cast<size_t>(r.right) * r.bottom * 4);
    bool read = GetDIBits(memory, bitmap, 0, r.bottom, pixels.data(), &info, DIB_RGB_COLORS) != 0;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(pixels.size());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    out.write(reinterpret_cast<const char*>(pixels.data()),
              static_cast<std::streamsize>(pixels.size()));
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, dc);
    return printed && read && bool(out);
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 3)
        return 1;
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    TEST_CHECK(SUCCEEDED(com));
    if (FAILED(com))
        return openmailstudio::test::finish("viewer_ime_test");
    auto evidence = std::filesystem::path(argv[2]);
    std::filesystem::create_directories(evidence);
    auto source = evidence / L"search-synthetic.ost";
    TEST_CHECK(browse_fixture::write(source, true));
    gui::Viewer viewer([](const auto&) {}, gui::Strings({L"en"}), argv[1], 144);
    TEST_CHECK(viewer.create(nullptr, source.wstring()));
    HWND window = viewer.window(), list = GetDlgItem(window, gui::kViewerList),
         body = GetDlgItem(window, gui::kViewerBody),
         edit = GetDlgItem(window, gui::kViewerSearchEdit),
         status = GetDlgItem(window, gui::kViewerStatus);
    TEST_CHECK(until([&] { return ListView_GetItemCount(list) == 70; }));
    ListView_SetItemState(list, 65, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list, 65, FALSE);
    TEST_CHECK(until([&] { return text(body).find(L"Synthetic body 49") != std::wstring::npos; }));
    int top = ListView_GetTopIndex(list);
    SetWindowTextW(edit, L"采购合同");
    SendMessageW(GetDlgItem(window, gui::kViewerSearchBody), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(window, WM_COMMAND, gui::kViewerSearchBody, 0);
    pump();
    TEST_CHECK(ListView_GetItemCount(list) == 70);
    SendMessageW(edit, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    SendMessageW(edit, WM_IME_ENDCOMPOSITION, 0, 0);
    SendMessageW(edit, WM_KEYUP, VK_RETURN, 0);
    pump();
    TEST_CHECK(ListView_GetItemCount(list) == 70);
    SendMessageW(GetDlgItem(window, gui::kViewerSearchBody), BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(window, WM_COMMAND, gui::kViewerSearchBody, 0);
    SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    SendMessageW(edit, WM_KEYUP, VK_RETURN, 0);
    TEST_CHECK(until([&] {
        return ListView_GetItemCount(list) == 2 &&
               text(status).find(L"Search complete") != std::wstring::npos;
    }));
    TEST_CHECK(until([&] { return text(body).find(L"Synthetic body 13") != std::wstring::npos; }));
    TEST_CHECK(viewer.layout_valid());
    TEST_CHECK(capture(window, evidence / L"search-en.bmp"));
    viewer.language(gui::Strings({L"zh-Hans"}));
    TEST_CHECK(until([&] { return text(body).find(L"Synthetic body 13") != std::wstring::npos; }));
    TEST_CHECK(ListView_GetItemCount(list) == 2 && text(edit) == L"采购合同");
    TEST_CHECK(text(status).find(L"搜索完成") != std::wstring::npos);
    TEST_CHECK(capture(window, evidence / L"search-zh-Hans.bmp"));
    viewer.language(gui::Strings({L"en"}));
    SetWindowTextW(edit, L"AcrossFolderNeedle");
    SendMessageW(GetDlgItem(window, gui::kViewerSearchScope), CB_SETCURSEL, 1, 0);
    SendMessageW(window, WM_COMMAND, gui::kViewerSearch, 0);
    TEST_CHECK(until([&] {
        return ListView_GetItemCount(list) == 1 &&
               text(body).find(L"Synthetic body 70") != std::wstring::npos;
    }));
    SetWindowTextW(edit, L"needlebody42");
    SendMessageW(GetDlgItem(window, gui::kViewerSearchBody), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(window, WM_COMMAND, gui::kViewerSearch, 0);
    SendMessageW(window, WM_COMMAND, gui::kViewerCancel, 0);
    TEST_CHECK(text(status).find(L"Search canceled") != std::wstring::npos);
    SetWindowTextW(edit, L"HtmlOnlyNeedle 中文");
    SendMessageW(window, WM_COMMAND, gui::kViewerSearch, 0);
    TEST_CHECK(until([&] {
        return ListView_GetItemCount(list) == 1 &&
               text(status).find(L"Search complete") != std::wstring::npos;
    }));
    TEST_CHECK(until(
        [&] { return text(body).find(L"HtmlOnlyNeedle 采购合同 中文") != std::wstring::npos; }));
    TEST_CHECK(text(status).find(L"not fully checked") == std::wstring::npos);
    SendMessageW(window, WM_COMMAND, gui::kViewerSearchClear, 0);
    TEST_CHECK(until([&] {
        return ListView_GetItemCount(list) == 70 &&
               text(body).find(L"Synthetic body 49") != std::wstring::npos;
    }));
    TEST_CHECK(ListView_GetNextItem(list, -1, LVNI_SELECTED) == 65 &&
               ListView_GetTopIndex(list) == top);
    SetWindowTextW(edit, L"  　");
    SendMessageW(window, WM_COMMAND, gui::kViewerSearch, 0);
    pump();
    TEST_CHECK(ListView_GetItemCount(list) == 70);
    SendMessageW(window, WM_CLOSE, 0, 0);
    pump();
    CoUninitialize();
    return openmailstudio::test::finish("viewer_ime_test");
}
