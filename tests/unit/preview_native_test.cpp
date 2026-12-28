#define NOMINMAX
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <shlwapi.h>
// clang-format on
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>

#include "../../src/gui/process_host.h"
#include "../../src/gui/viewer.h"
#include "../browse_fixture.h"
#include "test_support.h"

namespace gui = openmailstudio::gui;
namespace fs = std::filesystem;
namespace {
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message != WM_QUIT) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}
bool until(const std::function<bool()>& done, DWORD timeout = 20000) {
    auto end = GetTickCount64() + timeout;
    do {
        pump();
        if (done())
            return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
    } while (GetTickCount64() < end);
    return false;
}
std::wstring text(HWND window) {
    std::wstring value(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    value.resize(GetWindowTextW(window, value.data(), static_cast<int>(value.size())));
    return value;
}
void select(HWND list, int row) {
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list, row, FALSE);
}
void click(HWND window, int control) {
    SendMessageW(GetDlgItem(window, control), BM_CLICK, 0, 0);
}
std::vector<HWND> readings(HWND owner) {
    struct State {
        HWND owner;
        std::vector<HWND> windows;
    } state{owner, {}};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM raw) -> BOOL {
            auto& state = *reinterpret_cast<State*>(raw);
            wchar_t name[128]{};
            GetClassNameW(window, name, 128);
            if (std::wstring(name) == L"OpenMailStudio.ReadOnlyMessage" &&
                GetWindow(window, GW_OWNER) == state.owner)
                state.windows.push_back(window);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&state));
    return state.windows;
}
HWND open_reading(HWND window, HWND list) {
    auto prior = readings(window);
    NMHDR activated{list, gui::kViewerList, NM_DBLCLK};
    SendMessageW(window, WM_NOTIFY, gui::kViewerList, reinterpret_cast<LPARAM>(&activated));
    HWND opened = nullptr;
    TEST_CHECK(until([&] {
        for (auto reading : readings(window))
            if (std::find(prior.begin(), prior.end(), reading) == prior.end())
                opened = reading;
        return opened != nullptr;
    }));
    return opened;
}
bool accessible_text(HWND window, const fs::path& report) {
    auto helper = fs::path(gui::module_directory()) / L"preview_accessibility_probe.exe";
    auto command = gui::quote_argument(helper.wstring()) + L" " +
                   std::to_wstring(reinterpret_cast<uintptr_t>(window)) + L" " +
                   std::to_wstring(GetCurrentProcessId()) + L" " +
                   gui::quote_argument(report.wstring());
    auto job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    bool launched =
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
        CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process);
    if (!launched) {
        CloseHandle(job);
        return false;
    }
    bool assigned = AssignProcessToJobObject(job, process.hProcess) != FALSE;
    if (assigned)
        ResumeThread(process.hThread);
    bool ended = assigned &&
                 until([&] { return WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0; });
    if (!ended)
        TerminateProcess(process.hProcess, 9); // Only this explicitly launched probe.
    WaitForSingleObject(process.hProcess, 3000);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(job);
    if (!ended || code) {
        std::cout << "accessibility_probe_exit=" << code << " ended=" << ended << '\n';
        std::ifstream input(report);
        std::cout << input.rdbuf(); // Counts/booleans only, never body or clipboard data.
    }
    return ended && code == 0;
}
std::vector<uint8_t> read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool capture(HWND window, const fs::path& path) {
    RECT r{};
    GetClientRect(window, &r);
    HDC dc = GetDC(window), memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
    auto old = SelectObject(memory, bitmap);
    // Window DC captures can omit Chromium's compositor surface. Save its own PNG separately;
    // this bitmap checks native layout and must not be taken as evidence of HTML visibility.
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    pump();
    Sleep(150);
    BOOL printed = BitBlt(memory, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, old);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = r.right;
    info.bmiHeader.biHeight = -r.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    std::vector<uint8_t> bytes(static_cast<size_t>(r.right) * r.bottom * 4);
    bool copied = GetDIBits(memory, bitmap, 0, r.bottom, bytes.data(), &info, DIB_RGB_COLORS) != 0;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(bytes.size());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, dc);
    return printed && copied && bool(out);
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    const bool legacy = argc == 4 && std::wstring(argv[3]) == L"--legacy";
    if (argc != 3 && !legacy)
        return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    TEST_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    auto evidence = fs::path(argv[2]);
    fs::create_directories(evidence);
    auto source = evidence / "synthetic-render.ost";
    TEST_CHECK(browse_fixture::write(source, false, true));
    auto original = read(source);
    gui::Viewer viewer([](const std::wstring&) {}, gui::Strings({L"zh-Hans"}), argv[1]);
    TEST_CHECK(viewer.create(nullptr, source.wstring()));
    auto window = viewer.window(), list = GetDlgItem(window, gui::kViewerList),
         body = GetDlgItem(window, gui::kViewerBody);
    TEST_CHECK(until([&] { return ListView_GetItemCount(list) == 70; }));
    TEST_CHECK(viewer.preview_state().profile.empty()); // Listing/text never starts Chromium.
    select(list, 12); // message 26, after unreadable PCs sort last.
    TEST_CHECK(until([&] { return text(body).find(L"Synthetic body 26") != std::wstring::npos; }));
    if (legacy) {
        TEST_CHECK(!IsWindowEnabled(GetDlgItem(window, gui::kViewerFormatted)));
        if (IsWindowEnabled(GetDlgItem(window, gui::kViewerFormatted))) {
            SendMessageW(window, WM_CLOSE, 0, 0);
            return openmailstudio::test::finish("preview_legacy_capability_test");
        }
        click(window, gui::kViewerFormatted);
        pump();
        TEST_CHECK(viewer.preview_state().phase == gui::PreviewPhase::idle &&
                   viewer.preview_state().profile.empty());
        TEST_CHECK(text(body).find(L"Synthetic body 26") != std::wstring::npos);
        auto reading = open_reading(window, list);
        TEST_CHECK(reading && !IsWindowEnabled(GetDlgItem(reading, gui::kViewerFormatted)));
        if (reading)
            SendMessageW(reading, WM_CLOSE, 0, 0);
        SendMessageW(window, WM_CLOSE, 0, 0);
        TEST_CHECK(read(source) == original);
        CoUninitialize();
        return openmailstudio::test::finish("preview_legacy_capability_test");
    }
    TEST_CHECK(IsWindowEnabled(GetDlgItem(window, gui::kViewerFormatted)));
    click(window, gui::kViewerFormatted);
    bool shown = until([&] {
        auto state = viewer.preview_state();
        return state.phase == gui::PreviewPhase::shown && state.images == 1;
    });
    TEST_CHECK(shown);
    if (!shown) {
        std::wcout << L"preview_status=" << text(GetDlgItem(window, gui::kViewerStatus)) << L'\n';
        SendMessageW(window, WM_CLOSE, 0, 0);
        return 1;
    }
    auto profile = viewer.preview_state().profile;
    TEST_CHECK(!profile.empty() && fs::is_directory(profile));
    TEST_CHECK(!IsWindowVisible(body));
    TEST_CHECK(!viewer.preview_state().incomplete);
    TEST_CHECK(viewer.layout_valid());
    TEST_CHECK(capture(window, evidence / "main-html.bmp"));
    IStream* render_png = nullptr;
    TEST_CHECK(SUCCEEDED(SHCreateStreamOnFileEx(
        (evidence / "main-render.png").c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
        FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &render_png)));
    auto captured = std::make_shared<std::pair<bool, bool>>(false, false);
    viewer.capture_preview(render_png, [captured](bool ok) { *captured = {true, ok}; });
    TEST_CHECK(until([&] { return captured->first; }) && captured->second);
    if (render_png)
        render_png->Release();
    SetForegroundWindow(window);
    SetActiveWindow(window);
    SetFocus(list);
    SendMessageW(window, WM_KEYDOWN, VK_F6, 0);
    TEST_CHECK(until([&] { return GetFocus() != list && GetFocus() != body; }));
    TEST_CHECK(accessible_text(window, evidence / "main-accessibility.json"));
    SendMessageW(window, WM_KEYDOWN, VK_F6, 0);
    TEST_CHECK(GetFocus() == GetDlgItem(window, gui::kViewerTree));
    // Independent windows start with text and retain their own immutable message identity.
    auto popup = open_reading(window, list);
    auto reader = viewer.reading_window(popup);
    TEST_CHECK(reader && reader->preview_state().profile.empty());
    if (!reader) {
        SendMessageW(window, WM_CLOSE, 0, 0);
        return 1;
    }
    TEST_CHECK(text(GetDlgItem(popup, gui::kViewerBody)).find(L"Synthetic body 26") !=
               std::wstring::npos);
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(until([&] {
        auto state = reader->preview_state();
        return state.phase == gui::PreviewPhase::shown && state.images == 1;
    }));
    auto popup_state = reader->preview_state();
    TEST_CHECK(reader->layout_valid());
    TEST_CHECK(capture(popup, evidence / "independent-native.bmp"));
    TEST_CHECK(popup_state.token && popup_state.token != viewer.preview_state().token &&
               popup_state.profile == profile);
    TEST_CHECK(!IsWindowVisible(GetDlgItem(popup, gui::kViewerBody)));
    IStream* popup_png = nullptr;
    TEST_CHECK(SUCCEEDED(SHCreateStreamOnFileEx((evidence / "independent-render.png").c_str(),
                                                STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
                                                FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &popup_png)));
    auto popup_captured = std::make_shared<std::pair<bool, bool>>(false, false);
    reader->capture(popup_png, [popup_captured](bool ok) { *popup_captured = {true, ok}; });
    TEST_CHECK(until([&] { return popup_captured->first; }) && popup_captured->second);
    if (popup_png)
        popup_png->Release();
    SetForegroundWindow(popup);
    SetActiveWindow(popup);
    SetFocus(GetDlgItem(popup, gui::kViewerFormatted));
    SendMessageW(popup, WM_KEYDOWN, VK_F6, 0);
    TEST_CHECK(until([&] { return GetFocus() != GetDlgItem(popup, gui::kViewerFormatted); }));
    TEST_CHECK(accessible_text(popup, evidence / "independent-accessibility.json"));
    SendMessageW(popup, WM_KEYDOWN, VK_F6, 0);
    TEST_CHECK(GetFocus() == GetDlgItem(popup, gui::kViewerFormatted));
    for (const auto& catalog : gui::kCatalogs) {
        gui::Strings strings({gui::from_utf8(std::string(catalog.locale))});
        viewer.language(strings);
        TEST_CHECK(text(GetDlgItem(window, gui::kViewerStatus)) ==
                   strings.get(viewer.preview_state().incomplete ? gui::Text::preview_partial
                                                                 : gui::Text::preview_format));
        TEST_CHECK(text(GetDlgItem(popup, gui::kViewerFormatted)) ==
                   strings.get(gui::Text::preview_format));
        TEST_CHECK(reader->layout_valid());
        TEST_CHECK(reader->preview_state().token == popup_state.token &&
                   reader->preview_state().documents == popup_state.documents);
    }
    viewer.language(gui::Strings({L"zh-Hans"}));
    select(list, 2);
    TEST_CHECK(until([&] {
        return viewer.preview_state().phase == gui::PreviewPhase::shown &&
               text(body).find(L"Synthetic body 27") != std::wstring::npos;
    }));
    TEST_CHECK(reader->preview_state().token == popup_state.token);
    TEST_CHECK(text(GetDlgItem(popup, gui::kViewerBody)).find(L"Synthetic body 26") !=
               std::wstring::npos);
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(IsWindowVisible(GetDlgItem(popup, gui::kViewerBody)));
    TEST_CHECK(fs::exists(popup_state.profile)); // Main controller still owns the shared group.
    SendMessageW(popup, WM_CLOSE, 0, 0);
    TEST_CHECK(until([&] { return viewer.reading_window_count() == 0; }));
    // Main + four independent contexts fit the worker's five-context bound.
    std::vector<std::wstring> popup_profiles;
    for (unsigned n = 0; n < 4; ++n) {
        auto child = open_reading(window, list);
        auto independent = viewer.reading_window(child);
        TEST_CHECK(independent != nullptr);
        if (!independent) {
            SendMessageW(window, WM_CLOSE, 0, 0);
            return 1;
        }
        click(child, gui::kViewerFormatted);
        TEST_CHECK(
            until([&] { return independent->preview_state().phase == gui::PreviewPhase::shown; }));
        popup_profiles.push_back(independent->preview_state().profile);
        TEST_CHECK(independent->preview_state().profile == profile);
    }
    TEST_CHECK(readings(window).size() == 4);
    // Closing the main controller must leave the four independent views alive.
    click(window, gui::kViewerFormatted);
    TEST_CHECK(IsWindowVisible(body) && fs::exists(profile));
    for (auto child : readings(window))
        TEST_CHECK(viewer.reading_window(child)->preview_state().phase == gui::PreviewPhase::shown);
    click(window, gui::kViewerFormatted);
    TEST_CHECK(until([&] { return viewer.preview_state().phase == gui::PreviewPhase::shown; }));
    TEST_CHECK(viewer.preview_state().profile == profile);
    NMHDR fifth{list, gui::kViewerList, NM_DBLCLK};
    SendMessageW(window, WM_NOTIFY, gui::kViewerList, reinterpret_cast<LPARAM>(&fifth));
    TEST_CHECK(until([&] {
        return text(GetDlgItem(window, gui::kViewerStatus)) ==
               gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_busy);
    }));
    TEST_CHECK(readings(window).size() == 4);
    for (auto child : readings(window))
        SendMessageW(child, WM_CLOSE, 0, 0);
    TEST_CHECK(until([&] { return viewer.reading_window_count() == 0; }));
    TEST_CHECK(std::all_of(popup_profiles.begin(), popup_profiles.end(),
                           [&](const auto& path) { return path == profile && fs::exists(path); }));
    // Close before the render result arrives. The retired backend must drain the token.
    for (unsigned n = 0; n < 8; ++n) {
        auto child = open_reading(window, list);
        click(child, gui::kViewerFormatted);
        SendMessageW(child, WM_CLOSE, 0, 0);
        TEST_CHECK(until([&] { return viewer.reading_window_count() == 0; }));
    }
    popup = open_reading(window, list);
    reader = viewer.reading_window(popup);
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(
        until([&] { return reader && reader->preview_state().phase == gui::PreviewPhase::shown; }));
    auto drained_profile = reader ? reader->preview_state().profile : L"";
    SendMessageW(popup, WM_CLOSE, 0, 0);
    TEST_CHECK(fs::exists(drained_profile));
    select(list, 12);
    TEST_CHECK(until([&] {
        return viewer.preview_state().phase == gui::PreviewPhase::shown &&
               text(body).find(L"Synthetic body 26") != std::wstring::npos;
    }));
    auto started = GetTickCount64();
    for (unsigned n = 0; n < 50; ++n) {
        auto prior = viewer.preview_state();
        select(list, n % 2 == 0
                         ? 2
                         : 12); // Message 6 has no PC/date and sorts last; message 27 is row 2.
        bool switched = until([&] {
            auto state = viewer.preview_state();
            return state.phase == gui::PreviewPhase::shown && state.token != prior.token &&
                   state.images == prior.images + 1;
        });
        TEST_CHECK(switched);
        if (!switched) {
            auto state = viewer.preview_state();
            std::cout << "switch=" << n << " phase=" << static_cast<int>(state.phase)
                      << " token=" << state.token << " documents=" << state.documents
                      << " images=" << state.images << " denied=" << state.denied
                      << " error=" << std::hex << state.error << std::dec
                      << " navigation_error=" << state.navigation_error << '\n';
            std::cout << "failure=" << state.failure << " text=";
            for (auto c : text(body))
                if (c < 128)
                    std::cout << static_cast<char>(c);
            std::cout << '\n';
            SendMessageW(window, WM_CLOSE, 0, 0);
            return 1;
        }
        TEST_CHECK(viewer.preview_state().profile == profile); // Reuse one isolated environment.
    }
    std::cout << "main_switches=50 elapsed_ms=" << GetTickCount64() - started << '\n';
    auto prior_token = viewer.preview_state().token;
    select(list,
           62); // Message 28: duplicate CID; document displays, image is explicitly incomplete.
    TEST_CHECK(until([&] {
        auto state = viewer.preview_state();
        return state.token != prior_token && state.phase == gui::PreviewPhase::shown &&
               state.incomplete;
    }));
    TEST_CHECK(IsWindowVisible(body) == FALSE);
    TEST_CHECK(text(GetDlgItem(window, gui::kViewerStatus)) ==
               gui::Strings({L"zh-Hans"}).get(gui::Text::preview_partial));
    select(list, 12);
    TEST_CHECK(until([&] {
        return viewer.preview_state().phase == gui::PreviewPhase::shown &&
               !viewer.preview_state().incomplete;
    }));
    click(window, gui::kViewerFormatted);
    TEST_CHECK(IsWindowVisible(body));
    TEST_CHECK(until([&] { return !fs::exists(profile); }));
    // Two readers can join a fresh environment while its asynchronous creation is pending.
    popup = open_reading(window, list);
    auto concurrent_popup = open_reading(window, list);
    auto first_reader = viewer.reading_window(popup);
    auto second_reader = viewer.reading_window(concurrent_popup);
    click(popup, gui::kViewerFormatted);
    click(concurrent_popup, gui::kViewerFormatted);
    TEST_CHECK(until([&] {
        return first_reader && second_reader &&
               first_reader->preview_state().phase == gui::PreviewPhase::shown &&
               second_reader->preview_state().phase == gui::PreviewPhase::shown;
    }));
    auto concurrent_profile = first_reader ? first_reader->preview_state().profile : L"";
    TEST_CHECK(second_reader && second_reader->preview_state().profile == concurrent_profile);
    SendMessageW(popup, WM_CLOSE, 0, 0);
    TEST_CHECK(until([&] { return viewer.reading_window_count() == 1; }));
    TEST_CHECK(fs::exists(concurrent_profile) &&
               second_reader->preview_state().phase == gui::PreviewPhase::shown);
    SendMessageW(concurrent_popup, WM_CLOSE, 0, 0);
    TEST_CHECK(until(
        [&] { return viewer.reading_window_count() == 0 && !fs::exists(concurrent_profile); }));
    // Reenable, then return an RTF-only message to its labeled text fallback.
    click(window, gui::kViewerFormatted);
    TEST_CHECK(until([&] { return viewer.preview_state().phase == gui::PreviewPhase::shown; }));
    profile = viewer.preview_state().profile;
    select(list, 20);
    TEST_CHECK(
        until([&] { return viewer.preview_state().phase == gui::PreviewPhase::unavailable; }));
    TEST_CHECK(IsWindowVisible(body) && text(body).find(L"采购 contract") != std::wstring::npos);
    TEST_CHECK(until([&] { return !fs::exists(profile); }));
    click(window, gui::kViewerFormatted);
    TEST_CHECK(until([&] {
        return viewer.preview_state().phase == gui::PreviewPhase::idle &&
               text(GetDlgItem(window, gui::kViewerStatus)) ==
                   gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_simplified);
    }));
    popup = open_reading(window, list);
    reader = viewer.reading_window(popup);
    TEST_CHECK(text(GetDlgItem(popup, gui::kViewerStatus)) ==
               gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_simplified));
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(until(
        [&] { return reader && reader->preview_state().phase == gui::PreviewPhase::unavailable; }));
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(until([&] {
        return reader->preview_state().phase == gui::PreviewPhase::idle &&
               text(GetDlgItem(popup, gui::kViewerStatus)) ==
                   gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_simplified);
    }));
    SendMessageW(popup, WM_CLOSE, 0, 0);
    TEST_CHECK(until([&] { return viewer.reading_window_count() == 0; }));
    click(window, gui::kViewerFormatted);
    TEST_CHECK(
        until([&] { return viewer.preview_state().phase == gui::PreviewPhase::unavailable; }));
    // A close while a render request is queued must not carry that request ID into a new worker.
    select(list, 12);
    TEST_CHECK(until([&] { return viewer.preview_state().phase == gui::PreviewPhase::shown; }));
    popup = open_reading(window, list);
    reader = viewer.reading_window(popup);
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(
        until([&] { return reader && reader->preview_state().phase == gui::PreviewPhase::shown; }));
    auto closing_popup_profile = reader ? reader->preview_state().profile : L"";
    auto pending_popup = open_reading(window, list);
    click(pending_popup, gui::kViewerFormatted);
    click(window, gui::kViewerCloseMailbox);
    TEST_CHECK(viewer.reading_window_count() == 0 && !IsWindow(popup) && !IsWindow(pending_popup));
    TEST_CHECK(until([&] { return !fs::exists(closing_popup_profile); }));
    viewer.open(source.wstring());
    TEST_CHECK(until([&] { return ListView_GetItemCount(list) == 70; }));
    select(list, 12);
    TEST_CHECK(until([&] { return viewer.preview_state().phase == gui::PreviewPhase::shown; }));
    profile = viewer.preview_state().profile;
    click(
        window,
        gui::kViewerFormatted); // Release the whole browser collection before missing-runtime test.
    TEST_CHECK(until([&] { return !fs::exists(profile); }));
    wchar_t previous[32768]{};
    DWORD previous_size =
        GetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", previous, 32768);
    TEST_CHECK(previous_size < 32768);
    auto missing = (evidence / "no-installed-runtime-here").wstring();
    TEST_CHECK(SetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", missing.c_str()));
    click(window, gui::kViewerFormatted);
    TEST_CHECK(
        until([&] { return viewer.preview_state().phase == gui::PreviewPhase::unavailable; }));
    TEST_CHECK(IsWindowVisible(body) &&
               text(body).find(L"Synthetic body 26") != std::wstring::npos);
    popup = open_reading(window, list);
    reader = viewer.reading_window(popup);
    click(popup, gui::kViewerFormatted);
    TEST_CHECK(until(
        [&] { return reader && reader->preview_state().phase == gui::PreviewPhase::unavailable; }));
    TEST_CHECK(IsWindowVisible(GetDlgItem(popup, gui::kViewerBody)) &&
               text(GetDlgItem(popup, gui::kViewerBody)).find(L"Synthetic body 26") !=
                   std::wstring::npos);
    SendMessageW(popup, WM_CLOSE, 0, 0);
    TEST_CHECK(SetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER",
                                       previous_size ? previous : nullptr));
    TEST_CHECK(capture(window, evidence / "missing-runtime.bmp"));
    // Returning to text must clear a formatting-only failure from the main status bar.
    click(window, gui::kViewerFormatted);
    TEST_CHECK(until([&] {
        return viewer.preview_state().phase == gui::PreviewPhase::idle && IsWindowVisible(body) &&
               text(GetDlgItem(window, gui::kViewerStatus)) ==
                   gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_readonly);
    }));
    SendMessageW(window, WM_CLOSE, 0, 0);
    TEST_CHECK(read(source) == original);
    pump();
    CoUninitialize();
    return openmailstudio::test::finish("preview_native_test");
}
