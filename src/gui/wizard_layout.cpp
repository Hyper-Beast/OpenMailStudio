#include "wizard.h"
#include "wizard_internal.h"
#include <algorithm>
#include <filesystem>
#include <commctrl.h>
#include <gdiplus.h>
#include <vector>
#include <windowsx.h>

namespace openmailstudio::gui {
using namespace wizard_detail;
using native_controls::caption;
using native_controls::text;
namespace {
int content_y(int height, int offset) {
    return height < 560 ? 95 + MulDiv(offset, 78, 100) : 112 + offset;
}
RECT metric_box(int width, int height, int step, int column) {
    const int col = (width - 128 + 12) / 3;
    const int x = 64 + column * col;
    const int y = step == 3 ? 129 : 210;
    return {x, content_y(height, y), x + col - 12, content_y(height, y + 87)};
}
// The caller saves/restores the DC around a group of shapes.
void panel(HDC dc, RECT box, int radius, COLORREF fill, COLORREF edge) {
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, edge);
    RoundRect(dc, box.left, box.top, box.right, box.bottom, radius, radius);
}
// Render the outline and fill in device pixels; leave the number to native text rendering.
bool step_circle(HDC dc, const RECT& box, float border, COLORREF fill, COLORREF edge) {
    Gdiplus::Graphics g(dc);
    g.SetPageUnit(Gdiplus::UnitPixel);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    auto disc = [&](float inset, COLORREF rgb) {
        Gdiplus::Color color;
        color.SetFromCOLORREF(rgb);
        Gdiplus::SolidBrush brush(color);
        const float size = static_cast<float>(box.right - box.left) - 2 * inset;
        return g.FillEllipse(&brush, static_cast<float>(box.left) + inset,
                             static_cast<float>(box.top) + inset, size, size) == Gdiplus::Ok;
    };
    return disc(0, edge) && (fill == edge || disc(border, fill));
}
} // namespace
void Wizard::fonts() {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    high_contrast_ = test_high_contrast_ || (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    if (white_)
        DeleteObject(white_);
    if (background_)
        DeleteObject(background_);
    white_ = CreateSolidBrush(high_contrast_ ? GetSysColor(COLOR_WINDOW) : RGB(255, 255, 255));
    background_ = CreateSolidBrush(high_contrast_ ? GetSysColor(COLOR_WINDOW) : kBackground);
    const auto locale = strings_.locale();
    const auto* face = locale == "zh-Hans"   ? L"Microsoft YaHei UI"
                       : locale == "zh-Hant" ? L"Microsoft JhengHei UI"
                       : locale == "ja"      ? L"Yu Gothic UI"
                       : locale == "ko"      ? L"Malgun Gothic"
                                             : L"Segoe UI";
    auto make = [&](int size, int weight) {
        return CreateFontW(-MulDiv(size, static_cast<int>(dpi_), 72), 0, 0, 0, weight, FALSE, FALSE,
                           FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    HFONT previous[] = {body_font_, title_font_, small_font_, value_font_, emphasis_font_};
    HFONT next[] = {make(11, FW_NORMAL), make(22, FW_SEMIBOLD), make(10, FW_NORMAL),
                    make(20, FW_SEMIBOLD), make(13, FW_SEMIBOLD)};
    if (std::find(std::begin(next), std::end(next), nullptr) != std::end(next)) {
        for (auto font : next)
            if (font)
                DeleteObject(font);
        return;
    }
    body_font_ = next[0];
    title_font_ = next[1];
    small_font_ = next[2];
    value_font_ = next[3];
    emphasis_font_ = next[4];
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(body_font_), FALSE);
    if (heading_)
        SendMessageW(heading_, WM_SETFONT, reinterpret_cast<WPARAM>(title_font_), FALSE);
    for (HWND h : {language_label_, compatibility_hint_})
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(small_font_), FALSE);
    for (auto h : stat_labels_)
        if (h)
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(small_font_), FALSE);
    for (auto h : stat_values_)
        if (h)
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(value_font_), FALSE);
    for (auto font : previous)
        if (font)
            DeleteObject(font);
}
void Wizard::build_controls() {
    auto control = [&](const wchar_t* type, const std::wstring& value, DWORD style, int id = 0,
                       DWORD ex = 0) {
        return CreateWindowExW(ex, type, value.c_str(), WS_CHILD | style, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               GetModuleHandleW(nullptr), nullptr);
    };
    heading_ = control(L"STATIC", L"", SS_LEFT);
    intro_ = control(L"STATIC", L"", SS_LEFT);
    label_ = control(L"STATIC", L"", SS_LEFT);
    browse_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, kBrowse);
    path_ = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kPath, WS_EX_CLIENTEDGE);
    SendMessageW(path_, EM_SETLIMITTEXT, 32760, 0);
    location_ = control(L"STATIC", L"", SS_PATHELLIPSIS);
    note_ = control(L"STATIC", L"", SS_LEFT);
    compatibility_ = control(L"BUTTON", L"", WS_TABSTOP | BS_CHECKBOX, kCompatibility);
    compatibility_hint_ = control(L"STATIC", L"", SS_LEFT);
    phase_ = control(L"STATIC", L"", SS_LEFT);
    progress_ = control(PROGRESS_CLASSW, L"", PBS_SMOOTH);
    SendMessageW(progress_, PBM_SETRANGE32, 0, 1000);
    processed_ = control(L"STATIC", L"", SS_LEFT);
    elapsed_ = control(L"STATIC", L"", SS_LEFT);
    for (int i = 0; i < 3; ++i) {
        stat_labels_[i] = control(L"STATIC",
                                  strings_.get(i == 0   ? Text::normal
                                               : i == 1 ? Text::fai
                                                        : Text::skipped),
                                  SS_LEFT);
        stat_values_[i] = control(L"STATIC", L"0", SS_LEFT);
    }
    back_ = control(L"BUTTON", strings_.get(Text::back), WS_TABSTOP | BS_OWNERDRAW, kBack);
    primary_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, kPrimary);
    close_ = control(L"BUTTON", strings_.get(Text::close), WS_TABSTOP | BS_OWNERDRAW, kClose);
    view_mailbox_ = control(L"BUTTON", strings_.get(Text::viewer_open), WS_TABSTOP | BS_OWNERDRAW,
                            kViewMailbox);
    details_ = control(L"BUTTON", strings_.get(Text::details), WS_TABSTOP | BS_OWNERDRAW, kDetails);
    report_ = control(L"BUTTON", strings_.get(Text::report), WS_TABSTOP | BS_OWNERDRAW, kReport);
    folder_ = control(L"BUTTON", strings_.get(Text::folder), WS_TABSTOP | BS_OWNERDRAW, kFolder);
    resume_ = control(L"BUTTON", strings_.get(Text::resume), WS_TABSTOP | BS_OWNERDRAW, kResume);
    language_label_ = control(L"STATIC", strings_.get(Text::language), SS_RIGHT);
    language_ = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kLanguage);
    INITCOMMONCONTROLSEX links{sizeof(links), ICC_LINK_CLASS};
    InitCommonControlsEx(&links);
    for (size_t i = 0; i < std::size(kCatalogs); ++i) {
        const auto& catalog = kCatalogs[i];
        SendMessageW(language_, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(
                         catalog.strings[static_cast<size_t>(Text::language_name)].data()));
        if (catalog.locale == strings_.locale())
            SendMessageW(language_, CB_SETCURSEL, i, 0);
    }
    fonts();
    DragAcceptFiles(window_, TRUE);
}
void Wizard::layout() {
    RECT r;
    GetClientRect(window_, &r);
    const int width = MulDiv(r.right, 96, static_cast<int>(dpi_)),
              height = MulDiv(r.bottom, 96, static_cast<int>(dpi_));
    auto place = [&](HWND w, int x, int y, int cx, int cy) {
        MoveWindow(w, px(x), px(y), px(cx), px(cy), TRUE);
    };
    const int left = 64, right = width - 64, content = right - left;
    place(language_label_, width - 358, 29, 140, 24);
    place(language_, width - 208, 22, 176, 300);
    const bool compact = height < 560;
    const auto y = [&](int offset) { return content_y(height, offset); };
    const bool complete = step_ == 3 && snapshot_.verdict == Verdict::kComplete;
    const int heading_inset = complete ? 52 : 0;
    place(heading_, left + heading_inset, y(22), content - heading_inset, 44);
    place(intro_, left, y(82), content, 24);
    place(label_, left, y(step_ == 1 ? 130 : 250), content, 24);
    const int browse_width = 160;
    if (step_ == 0) {
        place(browse_, left, y(116), content, compact ? 86 : 110);
        place(path_, left, y(282), content, compact ? 30 : 36);
        SendMessageW(path_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM(px(8), px(8)));
    } else {
        place(path_, left, y(164), content - browse_width - 12, 40);
        place(browse_, right - browse_width, y(164), browse_width, 40);
    }
    place(location_, left, y(compact ? 91 : 84), content, 24);
    if (step_ == 1) {
        const int check_y = y(164) + (compact ? 46 : 54);
        place(compatibility_, left, check_y, content, 24);
        place(compatibility_hint_, left + 20, check_y + 26, content - 20, 42);
        place(note_, left, check_y + 70, content, std::max(1, height - 164 - check_y));
    } else
        place(note_, left, y(332), content, step_ == 0 ? 24 : 76);
    if (step_ == 3)
        place(note_, left, y(241), content, compact ? 56 : 72);
    place(phase_, left, y(97), content, 28);
    place(progress_, left, y(141), content, 8);
    place(processed_, left, y(166), content, 24);
    place(elapsed_, left, y(308), content, 26);
    for (int i = 0; i < 3; ++i) {
        const RECT box = metric_box(width, height, step_, i);
        const int x = box.left + 16, cx = box.right - x - 12;
        place(stat_labels_[i], x, box.top + (compact ? 6 : 12), cx, 22);
        place(stat_values_[i], x, box.bottom - (compact ? 38 : 45), cx, 36);
    }
    const int bottom = height - 65;
    // Measure localized action labels, sharing remaining space without hardcoded English widths.
    HDC dc = GetDC(window_);
    auto old = SelectObject(dc, body_font_);
    auto button_width = [&](HWND w, int minimum) {
        SIZE size{};
        auto s = text(w);
        GetTextExtentPoint32W(dc, s.data(), static_cast<int>(s.size()), &size);
        return std::max(minimum, MulDiv(size.cx, 96, static_cast<int>(dpi_)) + 34);
    };
    int primary_width = button_width(primary_, 160), close_width = button_width(close_, 100),
        back_width = button_width(back_, 100);
    place(close_, width - 32 - close_width, bottom, close_width, 38);
    place(primary_, width - 44 - close_width - primary_width, bottom, primary_width, 38);
    place(back_, 32, bottom, back_width, 38);
    place(view_mailbox_, 32, bottom, button_width(view_mailbox_, 160), 38);
    if (step_ == 3) {
        // Every result action shares the footer baseline, including recovery actions.
        int x = 32;
        for (HWND button : {details_, report_, folder_, resume_}) {
            if (!IsWindowVisible(button))
                continue;
            int size = button_width(button, 70) - 10;
            place(button, x, bottom, size, 38);
            x += size + 8;
        }
        primary_width = button_width(primary_, 120) - 10;
        close_width = button_width(close_, 70) - 10;
        place(close_, width - 32 - close_width, bottom, close_width, 38);
        place(primary_, width - 40 - close_width - primary_width, bottom, primary_width, 38);
    }
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    InvalidateRect(window_, nullptr, TRUE);
}
void Wizard::draw_button(const DRAWITEMSTRUCT& item) {
    if (item.hwndItem == browse_ && step_ == 0) {
        draw_source_picker(item);
        return;
    }
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool secondary = item.hwndItem != primary_;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool highlighted = !disabled && (!secondary || pressed);
    const auto fill = high_contrast_ ? GetSysColor(highlighted ? COLOR_HIGHLIGHT : COLOR_WINDOW)
                      : disabled     ? RGB(228, 233, 241)
                      : secondary    ? (pressed ? kTint : RGB(255, 255, 255))
                      : pressed      ? RGB(25, 65, 170)
                                     : kAccent;
    const auto saved = SaveDC(item.hDC);
    FillRect(item.hDC, &item.rcItem, item.hwndItem == browse_ ? white_ : background_);
    panel(item.hDC, item.rcItem, px(10), fill,
          secondary ? (high_contrast_ ? GetSysColor(COLOR_WINDOWTEXT) : kLine) : fill);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, high_contrast_ ? GetSysColor(disabled      ? COLOR_GRAYTEXT
                                                        : highlighted ? COLOR_HIGHLIGHTTEXT
                                                                      : COLOR_WINDOWTEXT)
                           : disabled     ? kMuted
                           : secondary    ? kInk
                                          : RGB(255, 255, 255));
    SelectObject(item.hDC, body_font_);
    auto t = text(item.hwndItem);
    RECT r = item.rcItem;
    DrawTextW(item.hDC, t.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        InflateRect(&r, -px(4), -px(4));
        DrawFocusRect(item.hDC, &r);
    }
    RestoreDC(item.hDC, saved);
}
void Wizard::draw_source_picker(const DRAWITEMSTRUCT& item) {
    const HDC dc = item.hDC;
    const int saved = SaveDC(dc);
    const RECT r = item.rcItem;
    const int mid = (r.top + r.bottom) / 2;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const auto paper = high_contrast_ ? GetSysColor(COLOR_WINDOW) : RGB(255, 255, 255);
    const auto ink = high_contrast_ ? GetSysColor(COLOR_WINDOWTEXT) : kInk;
    const auto accent = high_contrast_ ? GetSysColor(COLOR_HIGHLIGHT) : kAccent;
    FillRect(dc, &r, white_);
    panel(dc, r, px(18),
          high_contrast_ ? paper
          : pressed      ? RGB(227, 237, 255)
                         : kTint,
          high_contrast_ ? ink : RGB(188, 206, 242));
    // A stacked envelope, drawn in logical pixels. No image assets or icon font.
    const int x = px(22);
    panel(dc, {x, mid - px(28), x + px(56), mid + px(28)}, px(14), paper,
          high_contrast_ ? ink : kLine);
    panel(dc, {x + px(18), mid - px(13), x + px(39), mid + px(6)}, px(4),
          high_contrast_ ? paper : RGB(217, 230, 255), accent);
    panel(dc, {x + px(11), mid - px(6), x + px(43), mid + px(14)}, px(4), paper, accent);
    POINT flap[] = {
        {x + px(12), mid - px(5)}, {x + px(27), mid + px(5)}, {x + px(41), mid - px(5)}};
    Polyline(dc, flap, 3);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, body_font_);
    const auto action = text(browse_);
    SIZE size{};
    GetTextExtentPoint32W(dc, action.c_str(), static_cast<int>(action.size()), &size);
    RECT button{r.right - px(20) - std::max(px(124), static_cast<int>(size.cx) + px(32)),
                mid - px(19), r.right - px(20), mid + px(19)};
    auto entered = text(path_);
    bool empty = entered.empty();
    const auto button_fill = empty || high_contrast_ ? accent : paper;
    panel(dc, button, px(9), button_fill, empty || high_contrast_ ? accent : kLine);
    SetTextColor(dc, high_contrast_ ? GetSysColor(COLOR_HIGHLIGHTTEXT)
                     : empty        ? RGB(255, 255, 255)
                                    : kAccent);
    DrawTextW(dc, action.c_str(), -1, &button,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    RECT name{x + px(72), mid - px(25), button.left - px(16), mid + px(3)};
    auto title = empty ? strings_.get(Text::drop_title)
                       : std::filesystem::path(entered).filename().wstring();
    if (title.empty())
        title = entered;
    SetTextColor(dc, ink);
    SelectObject(dc, emphasis_font_);
    DrawTextW(dc, title.c_str(), -1, &name,
              DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT type{name.left, mid + px(4), name.right, mid + px(27)};
    SelectObject(dc, small_font_);
    SetTextColor(dc, high_contrast_ ? ink : kMuted);
    std::wstring detail = L"Outlook  ·  .ost";
    if (!empty && entered == picked_path_ && !picked_size_.empty())
        detail += L"  ·  " + picked_size_;
    DrawTextW(dc, detail.c_str(), -1, &type, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = button;
        InflateRect(&focus, px(3), px(3));
        if (high_contrast_)
            DrawFocusRect(dc, &focus);
        else {
            SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
            SelectObject(dc, GetStockObject(DC_PEN));
            SetDCPenColor(dc, accent);
            RoundRect(dc, focus.left, focus.top, focus.right, focus.bottom, px(11), px(11));
        }
    }
    RestoreDC(dc, saved);
}
void Wizard::paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(window_, &ps);
    RECT r;
    GetClientRect(window_, &r);
    FillRect(dc, &r, background_);
    const bool compact = MulDiv(r.bottom, 96, static_cast<int>(dpi_)) < 560;
    const int saved = SaveDC(dc);
    const auto paper = high_contrast_ ? GetSysColor(COLOR_WINDOW) : RGB(255, 255, 255);
    const auto ink = high_contrast_ ? GetSysColor(COLOR_WINDOWTEXT) : kInk;
    RECT header{0, 0, r.right, px(56)};
    FillRect(dc, &header, white_);
    RECT card{px(32), px(compact ? 95 : 112), r.right - px(32), r.bottom - px(88)};
    panel(dc, card, px(18), paper, high_contrast_ ? ink : kLine);
    const int width = MulDiv(r.right, 96, static_cast<int>(dpi_));
    const int height = MulDiv(r.bottom, 96, static_cast<int>(dpi_));
    if (step_ >= 2) {
        for (int i = 0; i < 3; ++i) {
            const RECT box = metric_box(width, height, step_, i);
            panel(dc, {px(box.left), px(box.top), px(box.right), px(box.bottom)}, px(12),
                  high_contrast_ ? paper : kMetricFill, high_contrast_ ? ink : kLine);
        }
    }
    if (step_ == 3 && snapshot_.verdict == Verdict::kComplete) {
        const int top = px(content_y(height, 22) + 3);
        const auto green = high_contrast_ ? ink : RGB(26, 112, 79);
        const auto tint = high_contrast_ ? paper : RGB(229, 245, 235);
        panel(dc, {px(64), top, px(102), top + px(38)}, px(38), tint, high_contrast_ ? ink : tint);
        const auto pen = CreatePen(PS_SOLID, px(3), green);
        const auto old = SelectObject(dc, pen);
        POINT mark[] = {{px(74), top + px(19)}, {px(80), top + px(25)}, {px(92), top + px(12)}};
        Polyline(dc, mark, 3);
        SelectObject(dc, old);
        DeleteObject(pen);
        RECT rule{px(64), r.bottom - px(150), r.right - px(64), r.bottom - px(149)};
        SetDCBrushColor(dc, high_contrast_ ? ink : kLine);
        FillRect(dc, &rule, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ink);
    SelectObject(dc, emphasis_font_);
    auto icon = reinterpret_cast<HICON>(GetClassLongPtrW(window_, GCLP_HICON));
    DrawIconEx(dc, px(32), px(20), icon, px(30), px(30), 0, nullptr, DI_NORMAL);
    RECT brand{px(72), px(20), px(brand_right()), px(50)};
    DrawTextW(dc, strings_.get(Text::app).c_str(), -1, &brand,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, small_font_);
    const Text labels[] = {Text::source, Text::destination, Text::conversion, Text::result};
    const int col = (r.right - px(64)) / 4;
    for (int i = 0; i < 4; ++i) {
        const int left = px(32) + col * i;
        const COLORREF color = high_contrast_ ? GetSysColor(COLOR_WINDOWTEXT)
                               : i == step_   ? kAccent
                                              : kMuted;
        SetTextColor(dc, color);
        const int top = px(compact ? 61 : 69);
        const bool marked = i <= step_;
        const auto marker = high_contrast_ ? GetSysColor(COLOR_HIGHLIGHT) : kAccent;
        RECT number{left, top, left + px(23), top + px(23)};
        const auto fill = marked ? marker : paper;
        const auto edge = marked ? marker : (high_contrast_ ? ink : kLine);
        if (!gdiplus_token_ || !step_circle(dc, number, dpi_ / 96.0f, fill, edge))
            panel(dc, number, px(23), fill, edge);
        SetTextColor(
            dc, marked ? (high_contrast_ ? GetSysColor(COLOR_HIGHLIGHTTEXT) : RGB(255, 255, 255))
                       : color);
        const auto n = std::to_wstring(i + 1);
        DrawTextW(dc, n.c_str(), -1, &number, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        SetTextColor(dc, color);
        const auto s = strings_.get(labels[i]);
        RECT label{left + px(32), top, left + col - px(8), top + px(23)};
        DrawTextW(dc, s.c_str(), -1, &label, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        SIZE extent{};
        GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &extent);
        RECT line{label.left + extent.cx + px(12), top + px(11), left + col - px(12), top + px(12)};
        if (i != 3 && line.left < line.right) {
            SetDCBrushColor(dc, high_contrast_ ? ink : kLine);
            FillRect(dc, &line, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
    }
    RestoreDC(dc, saved);
    EndPaint(window_, &ps);
}
bool Wizard::layout_valid() const {
    RECT client;
    GetClientRect(window_, &client);
    std::vector<RECT> buttons;
    for (auto child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsWindowVisible(child))
            continue;
        RECT r;
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&r), 2);
        // A closed combo's window rect includes its drop-down height on some Windows versions.
        if (child == language_)
            r.bottom = r.top + px(32);
        if (r.left < 0 || r.top < 0 || r.right > client.right || r.bottom > client.bottom ||
            r.right <= r.left || r.bottom <= r.top) {
            std::fprintf(stderr, "Control %d bounds %ld,%ld,%ld,%ld outside %ldx%ld\n",
                         GetDlgCtrlID(child), r.left, r.top, r.right, r.bottom, client.right,
                         client.bottom);
            return false;
        }
        wchar_t name[32];
        GetClassNameW(child, name, 32);
        if (std::wstring(name) == L"Button") {
            for (const auto& b : buttons) {
                RECT overlap;
                if (IntersectRect(&overlap, &r, &b)) {
                    std::fprintf(stderr, "Control %d overlaps another button\n",
                                 GetDlgCtrlID(child));
                    return false;
                }
            }
            buttons.push_back(r);
            auto s = text(child);
            HDC dc = GetDC(child);
            if (!dc)
                return false;
            auto previous = SelectObject(dc, body_font_);
            SIZE sz{};
            const bool measured =
                previous && GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz);
            if (previous)
                SelectObject(dc, previous);
            ReleaseDC(child, dc);
            if (!measured)
                return false;
            if (sz.cx + px(12) > r.right - r.left || sz.cy > r.bottom - r.top) {
                std::fprintf(stderr, "Control %d size=%ldx%ld text=%ldx%ld\n", GetDlgCtrlID(child),
                             r.right - r.left, r.bottom - r.top, sz.cx, sz.cy);
                return false;
            }
        }
    }
    return true;
}
} // namespace openmailstudio::gui
