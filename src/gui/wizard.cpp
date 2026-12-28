#include "wizard.h"
#include "wizard_internal.h"
#include <algorithm>
#include <commctrl.h>
#include <filesystem>
#include <gdiplus.h>
#include <shellapi.h>
#include <vector>
#include <windowsx.h>

#include "conversion_prompt.h"
#include "recovery_filename.h"
#include "viewer.h"

namespace openmailstudio::gui {
using namespace wizard_detail;
using native_controls::caption;
using native_controls::text;
Wizard::Wizard(Strings strings, UINT test_dpi, bool test_high_contrast, std::wstring engine)
    : strings_(std::move(strings)), engine_(std::move(engine)), test_dpi_(test_dpi),
      test_high_contrast_(test_high_contrast) {}
Wizard::~Wizard() {
    if (gdiplus_token_)
        Gdiplus::GdiplusShutdown(gdiplus_token_);
    for (auto font : {body_font_, title_font_, small_font_, value_font_, emphasis_font_})
        if (font)
            DeleteObject(font);
    if (white_)
        DeleteObject(white_);
    if (background_)
        DeleteObject(background_);
}
int Wizard::px(int value) const {
    return MulDiv(value, static_cast<int>(dpi_), 96);
}
bool Wizard::create(HINSTANCE instance, int show) {
    Gdiplus::GdiplusStartupInput graphics_settings;
    if (!gdiplus_token_ &&
        Gdiplus::GdiplusStartup(&gdiplus_token_, &graphics_settings, nullptr) != Gdiplus::Ok)
        gdiplus_token_ = 0;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = procedure;
    wc.hInstance = instance;
    wc.lpszClassName = L"OpenMailStudio.Wizard";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    dpi_ = test_dpi_ ? test_dpi_ : GetDpiForSystem();
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName,
                              strings_.get(Text::app).c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                              CW_USEDEFAULT, px(900), px(660), nullptr, nullptr, instance, this);
    if (!window_)
        return false;
    ShowWindow(window_, show);
    UpdateWindow(window_);
    return true;
}
LRESULT CALLBACK Wizard::procedure(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Wizard*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        self = static_cast<Wizard*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->message(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
}
void Wizard::page(bool focus) {
    auto show = [](HWND w, bool yes) { ShowWindow(w, yes ? SW_SHOW : SW_HIDE); };
    show(heading_, true);
    show(language_, true);
    show(language_label_, true);
    show(intro_, step_ == 0);
    caption(intro_, strings_.get(Text::source_intro));
    caption(language_label_, strings_.get(Text::language));
    for (const auto& pair : {std::pair{back_, Text::back},
                             {close_, Text::close},
                             {details_, Text::details},
                             {report_, Text::report},
                             {folder_, Text::folder},
                             {resume_, Text::resume}})
        caption(pair.first, strings_.get(pair.second));
    for (int i = 0; i < 3; ++i)
        caption(stat_labels_[i], strings_.get(i == 0   ? Text::normal
                                              : i == 1 ? Text::fai
                                                       : Text::skipped));
    show(path_, step_ < 2);
    show(browse_, step_ < 2);
    show(label_, step_ < 2);
    show(location_, step_ == 1 || step_ == 3);
    show(back_, step_ == 1);
    show(compatibility_, step_ == 1);
    show(compatibility_hint_, step_ == 1);
    caption(compatibility_, strings_.get(Text::compatibility));
    caption(compatibility_hint_, strings_.get(Text::compat_hint));
    SendMessageW(compatibility_, BM_SETCHECK, outlook_compatibility_ ? BST_CHECKED : BST_UNCHECKED,
                 0);
    show(view_mailbox_, step_ == 0);
    caption(view_mailbox_, strings_.get(Text::viewer_open));
    show(primary_, true);
    show(close_, true);
    show(phase_, step_ == 2);
    show(progress_, step_ == 2);
    show(processed_, step_ == 2);
    show(elapsed_, step_ == 2);
    for (int i = 0; i < 3; ++i) {
        show(stat_labels_[i], step_ >= 2);
        show(stat_values_[i], step_ >= 2);
    }
    show(details_, step_ == 3);
    show(report_, step_ == 3 && snapshot_.session.result.has_value() &&
                      (snapshot_.verdict == Verdict::kComplete ||
                       snapshot_.verdict == Verdict::kIncomplete));
    show(folder_, step_ == 3 && !output_.empty());
    show(resume_,
         step_ == 3 && snapshot_.verdict != Verdict::kComplete && exists(output_ + L".work"));
    show(note_, step_ != 2);
    if (step_ < 2) {
        caption(heading_, strings_.get(step_ == 0 ? Text::source_title : Text::destination_title));
        caption(label_, strings_.get(step_ == 0 ? Text::source_label : Text::destination_label));
        caption(path_, step_ == 0 ? source_ : output_);
        const auto hint = step_ == 0 ? strings_.get(Text::path_hint) : std::wstring{};
        SendMessageW(path_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(hint.c_str()));
        caption(browse_, strings_.get(step_ == 1 ? Text::browse
                                                 : (source_.empty() ? Text::choose_file
                                                                    : Text::change_file)));
        caption(location_, strings_.get(Text::source) + L"   ·   " + source_);
        caption(note_, L"");
        note_key_ = Text::kSize;
    }
    caption(primary_,
            strings_.get(step_ < 1    ? Text::next
                         : step_ == 1 ? (exists(absolute(text(path_)) + L".work") ? Text::resume
                                                                                  : Text::start)
                         : step_ == 2 ? (stopping_ ? Text::stopping : Text::stop)
                                      : Text::another));
    if (step_ == 1 && exists(output_ + L".work"))
        set_note(Text::recovery);
    EnableWindow(primary_, !stopping_ && (step_ != 0 || GetWindowTextLengthW(path_) != 0));
    EnableWindow(close_, !closing_);
    if (step_ == 2)
        caption(heading_, strings_.get(Text::conversion_title));
    render_state();
    layout();
    if (focus)
        SetFocus(step_ == 0   ? (source_.empty() ? browse_ : primary_)
                 : step_ == 1 ? path_
                              : primary_);
}
void Wizard::change_language() {
    auto index = SendMessageW(language_, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR || static_cast<size_t>(index) >= std::size(kCatalogs))
        return;
    if (step_ == 0)
        source_ = text(path_);
    else if (step_ == 1)
        output_ = text(path_);
    const auto note = note_key_;
    strings_ = strings_.with_locale(kCatalogs[index].locale);
    fonts();
    page(false);
    if (step_ < 2 && note != Text::kSize)
        set_note(note);
    if (running_)
        SendMessageW(window_, WM_TIMER, 1, 0);
}
LRESULT Wizard::message(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case DM_GETDEFID:
        return MAKELONG(step_ == 0 && !GetWindowTextLengthW(path_) ? kBrowse : kPrimary,
                        DC_HASDEFID);
    case DM_SETDEFID:
        return TRUE;
    case WM_CREATE:
        dpi_ = test_dpi_ ? test_dpi_ : GetDpiForWindow(window_);
        build_controls();
        page();
        return 0;
    case WM_SIZE:
        if (heading_)
            layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lp);
        limits->ptMinTrackSize = {px(900), px(540)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        auto* r = reinterpret_cast<RECT*>(lp);
        fonts();
        SetWindowPos(window_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        fonts();
        layout();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == kPath && HIWORD(wp) == EN_CHANGE && step_ < 2) {
            caption(note_, L"");
            note_key_ = Text::kSize;
            if (step_ == 0) {
                const bool entered = GetWindowTextLengthW(path_) != 0;
                EnableWindow(primary_, entered);
                caption(browse_, strings_.get(entered ? Text::change_file : Text::choose_file));
                InvalidateRect(browse_, nullptr, TRUE);
            } else {
                const auto value = absolute(text(path_));
                const bool recovery = exists(value + L".work");
                caption(primary_, strings_.get(recovery ? Text::resume : Text::start));
                if (recovery)
                    set_note(Text::recovery);
            }
        } else if (LOWORD(wp) == kLanguage && HIWORD(wp) == CBN_SELCHANGE)
            change_language();
        else if (HIWORD(wp) == BN_CLICKED)
            command(LOWORD(wp));
        return 0;
    case WM_DROPFILES: {
        auto drop = reinterpret_cast<HDROP>(wp);
        if (step_ == 0 && DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) == 1) {
            auto n = DragQueryFileW(drop, 0, nullptr, 0);
            std::wstring path(n + 1, L'\0');
            DragQueryFileW(drop, 0, path.data(), n + 1);
            path.resize(n);
            select_source(path);
        }
        DragFinish(drop);
        return 0;
    }
    case WM_DRAWITEM:
        if (reinterpret_cast<const DRAWITEMSTRUCT*>(lp)->CtlType == ODT_BUTTON) {
            draw_button(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
            return TRUE;
        }
        break;
    case WM_SETCURSOR:
        if (step_ == 0 && reinterpret_cast<HWND>(wp) == browse_ && LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        const HWND child = reinterpret_cast<HWND>(lp);
        const bool value = std::find(std::begin(stat_values_), std::end(stat_values_), child) !=
                           std::end(stat_values_);
        const bool metric = value || std::find(std::begin(stat_labels_), std::end(stat_labels_),
                                               child) != std::end(stat_labels_);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, high_contrast_               ? GetSysColor(COLOR_WINDOWTEXT)
                         : child == heading_ || value ? kInk
                                                      : kMuted);
        if (metric && !high_contrast_) {
            SetDCBrushColor(dc, kMetricFill);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        return reinterpret_cast<LRESULT>(white_);
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint();
        return 0;
    case WM_TIMER:
        if (running_) {
            auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::steady_clock::now() - started_)
                            .count();
            std::wostringstream out;
            out << strings_.get(Text::elapsed) << L"   " << secs / 3600 << L":" << std::setw(2)
                << std::setfill(L'0') << secs / 60 % 60 << L":" << std::setw(2) << secs % 60;
            caption(elapsed_, out.str());
        }
        return 0;
    case kWorkerChanged:
        updated();
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_RETURN) {
            command(kPrimary);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (running_) {
            if (!closing_ && confirm_stop_conversion(window_, strings_)) {
                closing_ = true;
                stopping_ = true;
                host_.stop();
                caption(primary_, strings_.get(Text::stopping));
                EnableWindow(primary_, FALSE);
                EnableWindow(close_, FALSE);
            }
        } else
            DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, m, wp, lp);
}
} // namespace openmailstudio::gui
