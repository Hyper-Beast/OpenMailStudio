#include "reading_window.h"

#include <algorithm>
#include <commctrl.h>

#include "viewer.h"

namespace openmailstudio::gui {
ReadingWindow::ReadingWindow(Strings strings, Json item, uint64_t generation, std::string snapshot,
                             OfflinePreview::Send send, bool formatted_available, UINT dpi,
                             std::shared_ptr<PreviewEnvironmentGroup> group)
    : strings_(std::move(strings)), item_(std::move(item)), generation_(generation),
      snapshot_(std::move(snapshot)), send_(std::move(send)),
      formatted_available_(formatted_available), dpi_(dpi), group_(std::move(group)) {}
ReadingWindow::~ReadingWindow() {
    close();
    formatted_.reset();
    if (font_)
        DeleteObject(font_);
}
int ReadingWindow::px(int value) const {
    return MulDiv(value, static_cast<int>(dpi_), 96);
}
bool ReadingWindow::create(HWND owner, const std::wstring& header, const std::wstring& body,
                           const std::wstring& text_status) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = procedure;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"OpenMailStudio.ReadOnlyMessage";
    RegisterClassExW(&wc);
    if (!CreateWindowExW(0, wc.lpszClassName, strings_.viewer_title().c_str(),
                         WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                         px(700), px(600), owner, nullptr, wc.hInstance, this))
        return false;
    auto control = [&](const wchar_t* cls, int id, DWORD style) {
        return CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), wc.hInstance,
                               nullptr);
    };
    header_ = control(L"EDIT", kViewerHeader, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY);
    body_ = control(L"EDIT", kViewerBody, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY);
    status_ = control(L"STATIC", kViewerStatus, SS_PATHELLIPSIS);
    if (!header_ || !body_ || !status_) {
        close();
        return false;
    }
    SetWindowSubclass(body_, pane_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(header_, pane_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    if (OfflinePreview::supported()) {
        auto checkbox = control(L"BUTTON", kViewerFormatted, WS_TABSTOP | BS_AUTOCHECKBOX);
        EnableWindow(checkbox, formatted_available_);
        SetWindowSubclass(checkbox, pane_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        formatted_ = std::make_unique<OfflinePreview>(window_, send_, group_);
    }
    fonts();
    language(strings_, header, body, text_status);
    ShowWindow(window_, SW_SHOW);
    return true;
}
void ReadingWindow::fonts() {
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    metrics.lfMessageFont.lfHeight = -MulDiv(10, static_cast<int>(dpi_), 72);
    auto old = font_;
    font_ = CreateFontIndirectW(&metrics.lfMessageFont);
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (old)
        DeleteObject(old);
}
void ReadingWindow::language(Strings strings, const std::wstring& header, const std::wstring& body,
                             const std::wstring& text_status) {
    strings_ = std::move(strings);
    text_status_ = text_status;
    if (!window_)
        return;
    SetWindowTextW(window_, strings_.viewer_title().c_str());
    SetWindowTextW(header_, header.c_str());
    SetWindowTextW(body_, body.c_str());
    SetWindowTextW(GetDlgItem(window_, kViewerFormatted),
                   strings_.get(Text::preview_format).c_str());
    changed();
    layout();
}
void ReadingWindow::layout() {
    if (!body_ || !window_)
        return;
    RECT client{};
    GetClientRect(window_, &client);
    int margin = px(10), height = static_cast<int>(client.bottom),
        width = std::max(0, static_cast<int>(client.right) - 2 * margin), top = px(134);
    MoveWindow(header_, margin, margin, width, px(118), TRUE);
    if (formatted_) {
        MoveWindow(GetDlgItem(window_, kViewerFormatted), margin, top, width, px(28), TRUE);
        top += px(32);
    }
    RECT bounds{margin, top, margin + width, std::max(top, height - px(36))};
    MoveWindow(body_, bounds.left, bounds.top, bounds.right - bounds.left,
               bounds.bottom - bounds.top, TRUE);
    if (formatted_)
        formatted_->bounds(bounds);
    MoveWindow(status_, margin, std::max(0, height - px(28)), width, px(24), TRUE);
}
void ReadingWindow::changed() {
    if (!window_)
        return;
    auto state = preview_state();
    ShowWindow(body_, state.phase == PreviewPhase::shown ? SW_HIDE : SW_SHOW);
    const auto value =
        state.phase == PreviewPhase::unavailable ? strings_.get(Text::preview_unavailable)
        : state.phase == PreviewPhase::shown
            ? strings_.get(state.incomplete ? Text::preview_partial : Text::preview_format)
            : text_status_;
    SetWindowTextW(status_, value.c_str());
}
void ReadingWindow::close() {
    if (IsWindow(window_))
        DestroyWindow(window_);
}
void ReadingWindow::reset() {
    if (formatted_)
        formatted_->reset();
}
bool ReadingWindow::receive(const Json& reply) {
    return formatted_ && formatted_->receive(reply);
}
void ReadingWindow::pump() {
    if (formatted_)
        formatted_->pump();
}
bool ReadingWindow::retired() const {
    return !window_ && (!formatted_ || formatted_->settled());
}
bool ReadingWindow::layout_valid() const {
    if (!window_)
        return false;
    RECT client{};
    GetClientRect(window_, &client);
    int previous_bottom = 0;
    for (int id : {kViewerHeader, kViewerFormatted, kViewerBody, kViewerStatus}) {
        auto child = GetDlgItem(window_, id);
        if (!child)
            continue;
        RECT bounds{};
        GetWindowRect(child, &bounds);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
        if (bounds.left < 0 || bounds.right > client.right || bounds.top < previous_bottom ||
            bounds.bottom > client.bottom || bounds.right <= bounds.left ||
            bounds.bottom <= bounds.top)
            return false;
        previous_bottom = bounds.bottom;
        if (id == kViewerFormatted) {
            auto label = strings_.get(Text::preview_format);
            HDC dc = GetDC(child);
            auto old = SelectObject(dc, font_);
            SIZE size{};
            GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()), &size);
            SelectObject(dc, old);
            ReleaseDC(child, dc);
            if (size.cx + px(28) > bounds.right - bounds.left)
                return false;
        }
    }
    return true;
}
PreviewState ReadingWindow::preview_state() const {
    return formatted_ ? formatted_->state() : PreviewState{};
}
void ReadingWindow::capture(IStream* stream, std::function<void(bool)> done) {
    if (formatted_)
        formatted_->capture(stream, std::move(done));
    else
        done(false);
}
LRESULT CALLBACK ReadingWindow::pane_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR,
                                          DWORD_PTR ref) {
    if (m == WM_KEYDOWN && wp == VK_F6) {
        return reinterpret_cast<ReadingWindow*>(ref)->message(m, wp, lp);
    }
    return DefSubclassProc(w, m, wp, lp);
}
LRESULT CALLBACK ReadingWindow::procedure(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    auto self = reinterpret_cast<ReadingWindow*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        self = static_cast<ReadingWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->message(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
}
LRESULT ReadingWindow::message(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto info = reinterpret_cast<MINMAXINFO*>(lp);
        info->ptMinTrackSize = {px(500), px(400)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        auto bounds = reinterpret_cast<RECT*>(lp);
        SetWindowPos(window_, nullptr, bounds->left, bounds->top, bounds->right - bounds->left,
                     bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        fonts();
        layout();
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_F6) {
            if (GetFocus() == GetDlgItem(window_, kViewerFormatted) && formatted_ &&
                formatted_->focus())
                return 0;
            auto checkbox = GetDlgItem(window_, kViewerFormatted);
            SetFocus(checkbox && IsWindowEnabled(checkbox) && GetFocus() != checkbox ? checkbox
                                                                                     : body_);
            return 0;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wp) == kViewerFormatted && HIWORD(wp) == BN_CLICKED && formatted_) {
            formatted_->clear();
            if (formatted_available_ && SendMessageW(GetDlgItem(window_, kViewerFormatted),
                                                     BM_GETCHECK, 0, 0) == BST_CHECKED)
                formatted_->show(generation_, snapshot_,
                                 static_cast<uint32_t>(*item_.uint_at("nid")));
            changed();
            return 0;
        }
        break;
    case kPreviewChanged:
        changed();
        return 0;
    case WM_CLOSE:
        close();
        return 0;
    case WM_DESTROY:
        if (formatted_)
            formatted_->retire();
        return 0;
    case WM_NCDESTROY: {
        auto result = DefWindowProcW(window_, m, wp, lp);
        SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
        window_ = header_ = body_ = status_ = nullptr;
        return result;
    }
    }
    return DefWindowProcW(window_, m, wp, lp);
}
} // namespace openmailstudio::gui
