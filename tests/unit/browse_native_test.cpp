#define NOMINMAX
// Windows extension headers depend on base types; preserve this order when formatting.
// clang-format off
#include <windows.h>
#include <commctrl.h>
// clang-format on
#include <filesystem>
#include <fstream>
#include <functional>

#include "../../src/gui/viewer.h"
#include "../../src/gui/wizard.h"
#include "../browse_fixture.h"
#include "test_support.h"
namespace gui = openmailstudio::gui;
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message != WM_QUIT) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}
bool until(const std::function<bool()>& done) {
    auto end = GetTickCount64() + 10000;
    while (GetTickCount64() < end) {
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
HTREEITEM folder(HWND tree, uint32_t nid, HTREEITEM node = nullptr) {
    if (!node)
        node = TreeView_GetRoot(tree);
    for (; node; node = TreeView_GetNextSibling(tree, node)) {
        TVITEMW item{};
        item.mask = TVIF_PARAM;
        item.hItem = node;
        TreeView_GetItem(tree, &item);
        if (item.lParam == nid)
            return node;
        if (auto child = TreeView_GetChild(tree, node))
            if (auto found = folder(tree, nid, child))
                return found;
    }
    return nullptr;
}
void select(HWND list, int row) {
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list, row, FALSE);
}
bool capture(HWND window, const std::filesystem::path& path) {
    // A minimized test window has no drawable client area. Restore only the
    // fixture's own window before measuring it, without activating it.
    if (IsIconic(window))
        ShowWindow(window, SW_SHOWNOACTIVATE);
    RECT r{};
    if (!GetClientRect(window, &r) || r.right <= 0 || r.bottom <= 0)
        return false;
    HDC dc = GetDC(window), memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
    auto old = SelectObject(memory, bitmap);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    pump();
    Sleep(30);
    BOOL printed = PrintWindow(window, memory, PW_CLIENTONLY | 2);
    SelectObject(memory, old);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = r.right;
    info.bmiHeader.biHeight = -r.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    std::vector<uint8_t> data(static_cast<size_t>(r.right) * r.bottom * 4);
    bool read = GetDIBits(memory, bitmap, 0, r.bottom, data.data(), &info, DIB_RGB_COLORS) != 0;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(data.size());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    out.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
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
        return openmailstudio::test::finish("browse_native_test");
    auto evidence = std::filesystem::path(argv[2]);
    std::filesystem::create_directories(evidence);
    auto source = evidence / L"synthetic.ost";
    TEST_CHECK(browse_fixture::write(source));
    for (const auto& catalog : gui::kCatalogs)
        for (UINT dpi : {96u, 144u, 192u}) {
            std::wstring handed_off;
            gui::Viewer viewer([&](const std::wstring& path) { handed_off = path; },
                               gui::Strings({gui::from_utf8(std::string(catalog.locale))}), argv[1],
                               dpi);
            TEST_CHECK(viewer.create(nullptr, source.wstring()));
            HWND window = viewer.window(), tree = GetDlgItem(window, gui::kViewerTree),
                 list = GetDlgItem(window, gui::kViewerList),
                 body = GetDlgItem(window, gui::kViewerBody);
            bool ready = until([&] { return ListView_GetItemCount(list) == 70; });
            TEST_CHECK(ready);
            if (!ready) {
                capture(window, evidence / "failed-open.bmp");
                return 1;
            }
            if (IsIconic(window))
                ShowWindow(window, SW_SHOWNOACTIVATE);
            TEST_CHECK(viewer.layout_valid());
            // Fixed fixture order: two unreadable PCs sort last; dates tie by NID.
            select(list, 31); // message 17 has a stylesheet; message 10's simple color is supported
            TEST_CHECK(until([&] { return text(body).find(L"采购合同") != std::wstring::npos; }));
            auto localized = gui::Strings({gui::from_utf8(std::string(catalog.locale))});
            TEST_CHECK(text(GetDlgItem(window, gui::kViewerStatus)) ==
                       localized.get(gui::Text::viewer_simplified_partial));
            TEST_CHECK(text(body).find(L"hidden") == std::wstring::npos);
            // Independent windows must retain the body's incomplete-text warning.
            NMHDR partial_activated{list, gui::kViewerList, NM_DBLCLK};
            SendMessageW(window, WM_NOTIFY, gui::kViewerList,
                         reinterpret_cast<LPARAM>(&partial_activated));
            HWND partial_reading = nullptr;
            TEST_CHECK(until([&] {
                partial_reading = FindWindowW(L"OpenMailStudio.ReadOnlyMessage", nullptr);
                return partial_reading != nullptr;
            }));
            TEST_CHECK(text(GetDlgItem(partial_reading, gui::kViewerStatus)) ==
                       localized.get(gui::Text::viewer_simplified_partial));
            gui::Strings alternate({catalog.locale == "en" ? L"zh-Hans" : L"en"});
            viewer.language(alternate);
            TEST_CHECK(text(GetDlgItem(partial_reading, gui::kViewerStatus)) ==
                       alternate.get(gui::Text::viewer_simplified_partial));
            viewer.language(localized);
            TEST_CHECK(text(GetDlgItem(partial_reading, gui::kViewerStatus)) ==
                       localized.get(gui::Text::viewer_simplified_partial));
            SendMessageW(partial_reading, WM_CLOSE, 0, 0);
            if ((catalog.locale == "en" || catalog.locale == "zh-Hans") && dpi == 144)
                TEST_CHECK(
                    capture(window, evidence / ("html-" + std::string(catalog.locale) + ".bmp")));
            select(list, 20); // message 11: bounded MELA RTF text
            TEST_CHECK(
                until([&] { return text(body).find(L"采购 contract") != std::wstring::npos; }));
            select(list, 10); // message 12: declared GB936 HTML
            TEST_CHECK(until([&] {
                return text(body).find(L"采购") != std::wstring::npos &&
                       text(GetDlgItem(window, gui::kViewerStatus)) ==
                           localized.get(gui::Text::viewer_simplified);
            }));
            select(list, 65);
            TEST_CHECK(
                until([&] { return text(body).find(L"Synthetic body 49") != std::wstring::npos; }));
            TEST_CHECK(text(body).find(L"synthetic.bin (12038 B)") != std::wstring::npos);
            TEST_CHECK(text(GetDlgItem(window, gui::kViewerHeader)).find(L"Synthetic copy") !=
                       std::wstring::npos);
            int top = ListView_GetTopIndex(list);
            TreeView_SelectItem(tree, folder(tree, browse_fixture::empty));
            TEST_CHECK(until([&] {
                return ListView_GetItemCount(list) == 0 &&
                       text(body).find(L"Synthetic body") == std::wstring::npos;
            }));
            TreeView_SelectItem(tree, folder(tree, browse_fixture::inbox));
            TEST_CHECK(until([&] {
                return ListView_GetItemCount(list) == 70 &&
                       text(body).find(L"Synthetic body 49") != std::wstring::npos;
            }));
            TEST_CHECK(ListView_GetNextItem(list, -1, LVNI_SELECTED) == 65);
            TEST_CHECK(ListView_GetTopIndex(list) == top);
            SetFocus(list);
            SendMessageW(list, WM_KEYDOWN, VK_DOWN, 0);
            TEST_CHECK(
                until([&] { return text(body).find(L"Synthetic body 56") != std::wstring::npos; }));
            SendMessageW(GetDlgItem(window, gui::kViewerAssociated), BM_CLICK, 0, 0);
            TEST_CHECK(until([&] {
                return ListView_GetItemCount(list) == 1 &&
                       text(body).find(L"Synthetic body 72") != std::wstring::npos;
            }));
            SendMessageW(GetDlgItem(window, gui::kViewerAssociated), BM_CLICK, 0, 0);
            TEST_CHECK(until([&] {
                return ListView_GetItemCount(list) == 70 &&
                       text(body).find(L"Synthetic body 56") != std::wstring::npos;
            }));
            NMHDR activated{list, gui::kViewerList, NM_DBLCLK};
            SendMessageW(window, WM_NOTIFY, gui::kViewerList, reinterpret_cast<LPARAM>(&activated));
            HWND reading = nullptr;
            TEST_CHECK(until([&] {
                reading = FindWindowW(L"OpenMailStudio.ReadOnlyMessage", nullptr);
                return reading != nullptr;
            }));
            auto reader = viewer.reading_window(reading);
            TEST_CHECK(reader && reader->layout_valid());
            // Headers stay selectable with the native text controls, including when HTML is off.
            auto reading_header = GetDlgItem(reading, gui::kViewerHeader);
            SendMessageW(reading_header, EM_SETSEL, 0, 5);
            DWORD header_begin = MAXDWORD, header_end = MAXDWORD;
            SendMessageW(reading_header, EM_GETSEL, reinterpret_cast<WPARAM>(&header_begin),
                         reinterpret_cast<LPARAM>(&header_end));
            TEST_CHECK(header_begin == 0 && header_end == 5);
            auto original_header = text(reading_header);
            SendMessageW(reading_header, WM_CHAR, L'x', 0);
            TEST_CHECK(text(reading_header) == original_header);
            TEST_CHECK(text(GetDlgItem(reading, gui::kViewerBody)).find(L"Synthetic body 56") !=
                       std::wstring::npos);
            auto reading_name =
                std::string(catalog.locale) + "-" + std::to_string(dpi) + "-reading.bmp";
            TEST_CHECK(capture(reading, evidence / reading_name));
            if (catalog.locale == "en" && dpi == 96) {
                select(list, 60);
                TEST_CHECK(until(
                    [&] { return text(body).find(L"Synthetic body 14") != std::wstring::npos; }));
                TEST_CHECK(text(GetDlgItem(reading, gui::kViewerBody)).find(L"Synthetic body 56") !=
                           std::wstring::npos);
                SendMessageW(reading, WM_CLOSE, 0, 0);
                for (int i = 0; i < 24; ++i) {
                    select(list, i);
                    pump();
                }
                Sleep(100);
                pump();
                select(list, 65);
                TEST_CHECK(until(
                    [&] { return text(body).find(L"Synthetic body 49") != std::wstring::npos; }));
                SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(220, 110));
                SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(250, 110));
                SendMessageW(window, WM_LBUTTONUP, 0, 0);
                TEST_CHECK(viewer.layout_valid());
                SetFocus(tree);
                SendMessageW(tree, WM_KEYDOWN, VK_F6, 0);
                TEST_CHECK(GetFocus() == list);
                // Live language switch preserves item and folder position.
                auto combo = GetDlgItem(window, gui::kViewerLanguage);
                SendMessageW(combo, CB_SETCURSEL, 2, 0);
                SendMessageW(window, WM_COMMAND, MAKEWPARAM(gui::kViewerLanguage, CBN_SELCHANGE),
                             reinterpret_cast<LPARAM>(combo));
                TEST_CHECK(text(body).find(L"Synthetic body 49") != std::wstring::npos);
            } else
                SendMessageW(reading, WM_CLOSE, 0, 0);
            auto name = std::string(catalog.locale) + "-" + std::to_string(dpi) + ".bmp";
            TEST_CHECK(capture(window, evidence / name));
            SendMessageW(window, WM_COMMAND, gui::kViewerConvert, 0);
            TEST_CHECK(!handed_off.empty() && std::filesystem::equivalent(handed_off, source));
            SendMessageW(window, WM_COMMAND, gui::kViewerCloseMailbox, 0);
            pump();
            TEST_CHECK(TreeView_GetCount(tree) == 0 && ListView_GetItemCount(list) == 0);
            SendMessageW(window, WM_CLOSE, 0, 0);
            pump();
        }
    // Production wizard integration: viewer conversion only enters destination selection.
    {
        auto engine = std::filesystem::path(gui::module_directory()) / L"engine";
        auto worker = engine / L"openmailstudio-cli.exe";
        bool copied = !std::filesystem::exists(worker);
        if (copied) {
            std::filesystem::create_directories(engine);
            std::filesystem::copy_file(argv[1], worker);
        }
        gui::Wizard wizard(gui::Strings({L"en"}, L"OpenMailStudio"));
        TEST_CHECK(wizard.create(GetModuleHandleW(nullptr), SW_SHOW));
        TEST_CHECK(text(wizard.window()) == L"OpenMailStudio");
        SetWindowTextW(GetDlgItem(wizard.window(), gui::kPath), source.c_str());
        SendMessageW(wizard.window(), WM_COMMAND, gui::kViewMailbox, 0);
        HWND viewer = FindWindowW(L"OpenMailStudio.ReadOnlyViewer", nullptr);
        TEST_CHECK(viewer != nullptr);
        if (viewer) {
            TEST_CHECK(text(viewer) == L"OpenMailStudio — Read-only mail");
            HWND language = GetDlgItem(viewer, gui::kViewerLanguage);
            SendMessageW(language, CB_SETCURSEL, 1, 0);
            SendMessageW(viewer, WM_COMMAND, MAKEWPARAM(gui::kViewerLanguage, CBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(language));
            TEST_CHECK(text(viewer) == L"OpenMailStudio — 只读邮件");
            TEST_CHECK(until(
                [&] { return IsWindowEnabled(GetDlgItem(viewer, gui::kViewerConvert)) != FALSE; }));
            SendMessageW(viewer, WM_COMMAND, gui::kViewerConvert, 0);
            pump();
            TEST_CHECK(text(GetDlgItem(wizard.window(), gui::kPath)).empty());
            TEST_CHECK(IsWindowVisible(GetDlgItem(wizard.window(), gui::kBack)));
            SendMessageW(viewer, WM_CLOSE, 0, 0);
        }
        SendMessageW(wizard.window(), WM_CLOSE, 0, 0);
        pump();
        if (copied) {
            std::filesystem::remove(worker);
            std::error_code ignored;
            std::filesystem::remove(engine, ignored);
        }
    }
    CoUninitialize();
    return openmailstudio::test::finish("browse_native_test");
}
