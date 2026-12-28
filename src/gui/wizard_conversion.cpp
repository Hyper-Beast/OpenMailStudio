#include "wizard.h"
#include "wizard_internal.h"
#include <memory>
#include <wrl/client.h>

#include <algorithm>
#include <commctrl.h>
#include <cwctype>
#include <filesystem>
#include <gdiplus.h>
#include <iomanip>
#include <shellapi.h>
#include <shobjidl.h>
#include <sstream>
#include <vector>
#include <windowsx.h>

#include "conversion_prompt.h"
#include "recovery_filename.h"
#include "viewer.h"

namespace openmailstudio::gui {
using namespace wizard_detail;
using native_controls::caption;
using native_controls::text;
namespace {
std::wstring byte_size(uint64_t bytes) {
    std::wostringstream out;
    if (bytes < 1024)
        out << bytes << L" B";
    else if (bytes < 1024 * 1024)
        out << std::fixed << std::setprecision(1) << double(bytes) / 1024 << L" KiB";
    else if (bytes >= 1024 * 1024 * 1024)
        out << std::fixed << std::setprecision(2) << double(bytes) / (1024 * 1024 * 1024)
            << L" GiB";
    else
        out << std::fixed << std::setprecision(1) << double(bytes) / (1024 * 1024) << L" MiB";
    return out.str();
}
struct DetailState {
    std::wstring contents;
    Strings strings;
    HWND edit = nullptr;
    HFONT font = nullptr;
};
LRESULT CALLBACK detail_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    auto* s = reinterpret_cast<DetailState*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        s = static_cast<DetailState*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    }
    if (!s)
        return DefWindowProcW(w, m, wp, lp);
    if (m == WM_CREATE) {
        s->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", s->contents.c_str(),
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_READONLY |
                                      ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL,
                                  0, 0, 0, 0, w, reinterpret_cast<HMENU>(1), nullptr, nullptr);
        SendMessageW(s->edit, WM_SETFONT, reinterpret_cast<WPARAM>(s->font), TRUE);
        for (auto id : {2, 3}) {
            HWND b = CreateWindowW(
                L"BUTTON", s->strings.get(id == 2 ? Text::copy : Text::close).c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | (id == 3 ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                0, 0, 0, 0, w, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
            SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(s->font), TRUE);
        }
    }
    if (m == WM_SIZE) {
        const int scale = static_cast<int>(GetDpiForWindow(w));
        const auto p = [&](int v) { return MulDiv(v, scale, 96); };
        const int width = LOWORD(lp), height = HIWORD(lp);
        MoveWindow(s->edit, p(20), p(20), width - p(40), height - p(100), TRUE);
        MoveWindow(GetDlgItem(w, 2), width - p(252), height - p(60), p(108), p(36), TRUE);
        MoveWindow(GetDlgItem(w, 3), width - p(132), height - p(60), p(108), p(36), TRUE);
    }
    if (m == WM_COMMAND && LOWORD(wp) == 2 && OpenClipboard(w)) {
        EmptyClipboard();
        auto block = GlobalAlloc(GMEM_MOVEABLE, (s->contents.size() + 1) * sizeof(wchar_t));
        if (block) {
            auto p = GlobalLock(block);
            if (p) {
                memcpy(p, s->contents.c_str(), (s->contents.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(block);
                if (!SetClipboardData(CF_UNICODETEXT, block))
                    GlobalFree(block);
            } else
                GlobalFree(block);
        }
        CloseClipboard();
        return 0;
    }
    if ((m == WM_COMMAND && LOWORD(wp) == 3) || m == WM_CLOSE) {
        DestroyWindow(w);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}
} // namespace
void Wizard::set_note(Text t) {
    note_key_ = t;
    caption(note_, strings_.get(t));
}
bool Wizard::validate_source() {
    source_ = absolute(text(path_));
    DWORD attr = GetFileAttributesW(source_.c_str());
    if (source_.empty() || attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        set_note(Text::invalid_source);
        return false;
    }
    return true;
}
bool Wizard::validate_destination(bool& resume) {
    const auto entered = text(path_);
    const auto original_leaf = std::filesystem::path(entered).filename().wstring();
    output_ = absolute(entered);
    const auto path = std::filesystem::path(output_);
    auto extension = path.extension().wstring();
    for (auto& c : extension)
        c = static_cast<wchar_t>(towlower(c));
    std::error_code ec;
    auto device = original_leaf.substr(0, original_leaf.find(L'.'));
    while (!device.empty() && device.back() == L' ')
        device.pop_back();
    for (auto& c : device)
        c = static_cast<wchar_t>(towupper(c));
    const bool reserved =
        device == L"CON" || device == L"PRN" || device == L"AUX" || device == L"NUL" ||
        device == L"CONIN$" || device == L"CONOUT$" ||
        (device.size() == 4 && (device.starts_with(L"COM") || device.starts_with(L"LPT")) &&
         (device[3] >= L'1' && device[3] <= L'9'));
    if (output_.empty() || original_leaf.empty() || original_leaf.back() == L'.' ||
        original_leaf.back() == L' ' ||
        original_leaf.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos || extension != L".pst" ||
        reserved ||
        std::any_of(original_leaf.begin(), original_leaf.end(), [](wchar_t c) { return c < 32; }) ||
        !std::filesystem::is_directory(path.parent_path(), ec)) {
        set_note(Text::invalid_destination);
        return false;
    }
    resume = exists(output_ + L".work");
    ec.clear();
    if (CompareStringOrdinal(source_.c_str(), -1, output_.c_str(), -1, TRUE) == CSTR_EQUAL ||
        std::filesystem::equivalent(std::filesystem::path(source_), path, ec)) {
        set_note(Text::collision);
        return false;
    }
    if (!resume && (exists(output_) || exists(output_ + L".report.json") ||
                    exists(output_ + L".items.jsonl"))) {
        set_note(Text::collision);
        return false;
    }
    return true;
}
void Wizard::select_source(const std::wstring& path) {
    // Only probe a file explicitly picked/dropped, never probe disk per keystroke.
    picked_path_ = path;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    picked_size_.clear();
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) &&
        !(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        picked_size_ = byte_size((uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow);
    caption(path_, path);
    SetFocus(primary_);
}
void Wizard::browse() {
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    HRESULT hr = CoCreateInstance(step_ == 0 ? CLSID_FileOpenDialog : CLSID_FileSaveDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr))
        return;
    COMDLG_FILTERSPEC filter{step_ == 0 ? L"Outlook OST (*.ost)" : L"Outlook PST (*.pst)",
                             step_ == 0 ? L"*.ost" : L"*.pst"};
    dialog->SetFileTypes(1, &filter);
    dialog->SetDefaultExtension(step_ == 0 ? L"ost" : L"pst");
    dialog->SetTitle(
        strings_.get(step_ == 0 ? Text::source_title : Text::destination_title).c_str());
    DWORD options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    if (step_ == 0)
        options |= FOS_FILEMUSTEXIST;
    else {
        options &= ~FOS_OVERWRITEPROMPT;
        if (!output_.empty())
            dialog->SetFileName(std::filesystem::path(output_).filename().c_str());
    }
    dialog->SetOptions(options);
    if (SUCCEEDED(dialog->Show(window_))) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
                if (step_ == 0)
                    select_source(path);
                else
                    caption(path_, path);
                caption(note_, L"");
                note_key_ = Text::kSize;
            }
        }
    }
}
void Wizard::start(bool resume) {
    running_ = true;
    stopping_ = false;
    snapshot_ = {};
    snapshot_.run = ++run_id_;
    started_ = std::chrono::steady_clock::now();
    step_ = 2;
    page();
    caption(phase_, strings_.get(Text::phase_identity));
    caption(processed_, L"");
    caption(elapsed_, L"");
    for (auto h : stat_values_)
        caption(h, L"0");
    render_progress(false);
    SetTimer(window_, 1, 1000, nullptr);
    host_.start(window_, run_id_, engine_.empty() ? worker_path() : engine_, source_, output_,
                resume, outlook_compatibility_);
}
void Wizard::updated() {
    auto s = host_.snapshot();
    if (s.run != run_id_)
        return;
    snapshot_ = std::move(s);
    render_state();
    if (!snapshot_.finished)
        return;
    running_ = false;
    stopping_ = false;
    KillTimer(window_, 1);
    if (closing_) {
        DestroyWindow(window_);
        return;
    }
    step_ = 3;
    page();
}
void Wizard::render_state() {
    const auto& session = snapshot_.session;
    if (step_ >= 2) {
        Text phase = Text::phase_identity;
        const std::pair<const char*, Text> phases[] = {{"index", Text::phase_index},
                                                       {"items", Text::phase_items},
                                                       {"folders", Text::phase_folders},
                                                       {"assembly", Text::phase_assembly},
                                                       {"verification", Text::phase_verification},
                                                       {"publication", Text::phase_publication},
                                                       {"published", Text::phase_published}};
        for (const auto& p : phases)
            if (session.phase == p.first)
                phase = p.second;
        caption(phase_, strings_.get(phase));
        const bool items = session.phase == "items" && session.total && *session.total > 0;
        render_progress(items,
                        items ? static_cast<int>(static_cast<long double>(session.counts.terminal) *
                                                 1000 / *session.total)
                              : 0);
        caption(processed_,
                strings_.get(Text::processed) + L"   " +
                    (session.total
                         ? strings_.format(Text::count, std::to_wstring(session.counts.terminal),
                                           std::to_wstring(*session.total))
                         : std::to_wstring(session.counts.terminal)));
        caption(stat_values_[0], std::to_wstring(session.counts.normal));
        caption(stat_values_[1], std::to_wstring(session.counts.fai));
        caption(stat_values_[2], std::to_wstring(session.counts.skipped));
    }
    if (step_ != 3)
        return;
    const auto verdict = snapshot_.verdict;
    caption(heading_, strings_.get(verdict == Verdict::kComplete     ? Text::complete
                                   : verdict == Verdict::kIncomplete ? Text::incomplete
                                   : verdict == Verdict::kStopped    ? Text::stopped
                                                                     : Text::failed));
    caption(location_, output_);
    if (verdict == Verdict::kComplete) {
        const auto& r = *session.result;
        caption(note_, strings_.get(Text::folders) + L"   " + std::to_wstring(r.folders) +
                           L"     ·     " + strings_.get(Text::size) + L"   " + byte_size(r.bytes));
    } else if (verdict == Verdict::kIncomplete)
        set_note(Text::incomplete_note);
    else if (verdict == Verdict::kStopped)
        set_note(Text::retained);
    else if (snapshot_.destination_changed)
        set_note(Text::destination_changed);
    else if (snapshot_.launch_error)
        set_note(Text::worker_missing);
    else if (session.broken || !session.terminal || !session.error_seen)
        set_note(Text::protocol_error);
    else if (session.error_kind == "unsupported")
        set_note(Text::unsupported);
    else if (session.error_scope == "input")
        set_note(Text::input_error);
    else
        set_note(Text::operation_error);
}
void Wizard::render_progress(bool items, int position) {
    const bool marquee = !items && running_ && !snapshot_.finished;
    if (marquee != progress_marquee_) {
        // Changing range/style or reissuing SETMARQUEE on each snapshot restarts native
        // animation. Change mode only once at a phase boundary, including language refreshes.
        if (progress_marquee_)
            SendMessageW(progress_, PBM_SETMARQUEE, FALSE, 0);
        LONG_PTR style = GetWindowLongPtrW(progress_, GWL_STYLE);
        SetWindowLongPtrW(progress_, GWL_STYLE,
                          marquee ? style | PBS_MARQUEE : style & ~PBS_MARQUEE);
        if (marquee)
            SendMessageW(progress_, PBM_SETMARQUEE, TRUE, 30);
        progress_marquee_ = marquee;
        progress_position_ = -1;
    }
    if (!marquee) {
        position = std::clamp(position, 0, 1000);
        if (position != progress_position_) {
            SendMessageW(progress_, PBM_SETPOS, position, 0);
            progress_position_ = position;
        }
    }
}
void Wizard::command(int id) {
    if (id == kViewMailbox && step_ == 0) {
        if (!viewer_)
            viewer_ = std::make_unique<Viewer>(
                [this](const std::wstring& source) {
                    if (running_) {
                        SetForegroundWindow(window_);
                        return;
                    }
                    source_ = source;
                    output_.clear();
                    outlook_compatibility_ = false;
                    step_ = 1;
                    page();
                    ShowWindow(window_, SW_SHOW);
                    SetForegroundWindow(window_);
                },
                strings_, engine_);
        viewer_->language(strings_);
        viewer_->create(window_, text(path_));
        return;
    }
    if (id == kCompatibility && step_ == 1 && !running_) {
        outlook_compatibility_ =
            !outlook_compatibility_ && confirm_outlook_compatibility(window_, strings_);
        SendMessageW(compatibility_, BM_SETCHECK,
                     outlook_compatibility_ ? BST_CHECKED : BST_UNCHECKED, 0);
    } else if (id == kBrowse && step_ < 2)
        browse();
    else if (id == kBack && step_ == 1) {
        output_ = text(path_);
        outlook_compatibility_ = false;
        step_ = 0;
        page();
    } else if (id == kPrimary) {
        if (step_ == 0 && validate_source()) {
            if (output_.empty()) {
                const std::filesystem::path source(source_);
                const auto dir = source.parent_path();
                output_ = (dir / recovery_pst_filename(source)).wstring();
                for (int n = 2;
                     exists(output_) || exists(output_ + L".work") ||
                     exists(output_ + L".report.json") || exists(output_ + L".items.jsonl");
                     ++n)
                    output_ = (dir / recovery_pst_filename(source, n)).wstring();
            }
            step_ = 1;
            page();
        } else if (step_ == 1) {
            bool resume = false;
            if (validate_destination(resume))
                start(resume);
        } else if (step_ == 2 && !stopping_) {
            stopping_ = true;
            caption(primary_, strings_.get(Text::stopping));
            EnableWindow(primary_, FALSE);
            host_.stop();
        } else if (step_ == 3) {
            source_.clear();
            output_.clear();
            outlook_compatibility_ = false;
            picked_path_.clear();
            picked_size_.clear();
            step_ = 0;
            page();
        }
    } else if (id == kClose)
        SendMessageW(window_, WM_CLOSE, 0, 0);
    else if (id == kResume && step_ == 3 && !running_)
        start(true);
    else if (id == kDetails && step_ == 3)
        show_details();
    else if (id == kReport && step_ == 3 && snapshot_.session.result &&
             (snapshot_.verdict == Verdict::kComplete || snapshot_.verdict == Verdict::kIncomplete))
        open_path(output_ + L".report.json");
    else if (id == kFolder && step_ == 3)
        open_path(std::filesystem::path(output_).parent_path().wstring());
}
void Wizard::open_path(const std::wstring& path, Text on_error) {
    if (reinterpret_cast<INT_PTR>(
            ShellExecuteW(window_, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        MessageBoxW(window_, strings_.get(on_error).c_str(), strings_.get(Text::app).c_str(),
                    MB_OK | MB_ICONERROR);
}
void Wizard::show_details() {
    DetailState state;
    state.strings = strings_;
    state.font = body_font_;
    state.contents =
        snapshot_.diagnostics_truncated ? strings_.get(Text::truncated) + L"\r\n\r\n" : L"";
    state.contents +=
        from_utf8(snapshot_.session.error_detail) + L"\r\n" + from_utf8(snapshot_.diagnostics);
    state.contents += L"\r\nexit=" + std::to_wstring(snapshot_.exit_code) + L"  Win32=" +
                      std::to_wstring(snapshot_.launch_error);
    // Read-only edit controls require CRLF for diagnostics produced with Unix newlines.
    for (size_t i = 0; (i = state.contents.find(L'\n', i)) != std::wstring::npos; ++i)
        if (i == 0 || state.contents[i - 1] != L'\r') {
            state.contents.insert(i, 1, L'\r');
            ++i;
        }
    WNDCLASSW wc{};
    wc.lpfnWndProc = detail_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"OpenMailStudio.Details";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    RegisterClassW(&wc);
    RECT parent;
    GetWindowRect(window_, &parent);
    HWND detail =
        CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, strings_.get(Text::details).c_str(),
                        WS_OVERLAPPEDWINDOW, parent.left + px(20), parent.top + px(20), px(800),
                        px(500), window_, nullptr, wc.hInstance, &state);
    if (!detail)
        return;
    EnableWindow(window_, FALSE);
    ShowWindow(detail, SW_SHOW);
    SetFocus(state.edit);
    MSG msg{};
    while (IsWindow(detail) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            DestroyWindow(detail);
            continue;
        }
        if (!IsDialogMessageW(detail, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(detail))
        DestroyWindow(detail);
    if (msg.message == WM_QUIT)
        PostQuitMessage(static_cast<int>(msg.wParam));
    EnableWindow(window_, TRUE);
    SetActiveWindow(window_);
    SetFocus(details_);
}
} // namespace openmailstudio::gui
