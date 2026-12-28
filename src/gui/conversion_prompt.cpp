#include "conversion_prompt.h"

#include <algorithm>
#include <commctrl.h>

namespace openmailstudio::gui {
namespace {
// Keep confirmation in the native owner. The same dialog is available even without WebView2.
struct Prompt {
    std::wstring title, heading, lead, detail, cancel, accept;
    int cancelId;
    std::string locale;
    int dpi = 96;
    HFONT headingFont{}, bodyFont{};
    bool contrast = false;

    ~Prompt() {
        if (headingFont)
            DeleteObject(headingFont);
        if (bodyFont)
            DeleteObject(bodyFont);
    }

    int px(int value) const { return MulDiv(value, dpi, 96); }

    bool layout(HWND dialog) {
        const auto parent = GetWindow(dialog, GW_OWNER);
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &monitor))
            return false;
        const auto area = monitor.rcWork;
        RECT owner = area;
        if (parent && !GetWindowRect(parent, &owner))
            return false;
        dpi = GetDpiForWindow(parent ? parent : dialog);
        HIGHCONTRASTW hc{sizeof(hc)};
        contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
                   (hc.dwFlags & HCF_HIGHCONTRASTON);
        const auto family = locale == "zh-Hans"   ? L"Microsoft YaHei UI"
                            : locale == "zh-Hant" ? L"Microsoft JhengHei UI"
                            : locale == "ja"      ? L"Yu Gothic UI"
                            : locale == "ko"      ? L"Malgun Gothic"
                                                  : L"Segoe UI";
        auto font = [&](int size, int weight) {
            return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH, family);
        };
        headingFont = font(19, FW_SEMIBOLD);
        bodyFont = font(15, FW_NORMAL);
        if (!headingFont || !bodyFont)
            return false;
        SetWindowTextW(dialog, title.c_str());
        const int width = (std::min)(px(552), int(area.right - area.left) - px(32));
        const int edge = px(24), indent = contrast ? edge : px(66);
        const int column = width - indent - edge;
        if (column < px(220))
            return false;
        auto dc = GetDC(dialog);
        if (!dc)
            return false;
        auto measure = [&](HFONT face, const std::wstring& text, UINT flags) {
            RECT bounds{0, 0, column, 0};
            auto prev = SelectObject(dc, face);
            DrawTextW(dc, text.c_str(), -1, &bounds, DT_CALCRECT | DT_NOPREFIX | flags);
            SelectObject(dc, prev);
            return bounds;
        };
        const int h = measure(headingFont, heading, DT_WORDBREAK).bottom + px(3);
        const int a = measure(bodyFont, lead, DT_WORDBREAK).bottom + px(3);
        const int b = detail.empty() ? 0 : measure(bodyFont, detail, DT_WORDBREAK).bottom + px(3);
        const int buttonWidth =
            (std::max)({px(106), int(measure(bodyFont, cancel, DT_SINGLELINE).right) + px(36),
                        int(measure(bodyFont, accept, DT_SINGLELINE).right) + px(36)});
        ReleaseDC(dialog, dc);
        const int first = edge + h + px(10), second = first + a + (b ? px(8) : 0);
        const int buttons = second + b + px(24);
        RECT frame{0, 0, width, buttons + px(36) + edge};
        if (!AdjustWindowRectExForDpi(&frame, GetWindowLongW(dialog, GWL_STYLE), FALSE,
                                      GetWindowLongW(dialog, GWL_EXSTYLE), dpi))
            return false;
        const int w = frame.right - frame.left, height = frame.bottom - frame.top;
        if (w > area.right - area.left || height > area.bottom - area.top ||
            2 * buttonWidth + px(10) > width - edge * 2)
            return false;
        const auto x = std::clamp((owner.left + owner.right - w) / 2, area.left, area.right - w);
        const auto y =
            std::clamp((owner.top + owner.bottom - height) / 2, area.top, area.bottom - height);
        SetWindowPos(dialog, nullptr, x, y, w, height, SWP_NOACTIVATE | SWP_NOZORDER);
        auto control = [&](int id, const std::wstring& text, int left, int top, int cx, int cy,
                           DWORD style, HFONT face) {
            HWND child = CreateWindowExW(0, face ? L"STATIC" : L"BUTTON", text.c_str(),
                                         WS_VISIBLE | WS_CHILD | style, left, top, cx, cy, dialog,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            if (child)
                SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(face ? face : bodyFont),
                             FALSE);
            return child != nullptr;
        };
        return control(101, heading, indent, edge, column, h, SS_NOPREFIX, headingFont) &&
               control(102, lead, indent, first, column, a, SS_NOPREFIX, bodyFont) &&
               (!b || control(103, detail, indent, second, column, b, SS_NOPREFIX, bodyFont)) &&
               control(cancelId, cancel, width - edge - buttonWidth * 2 - px(10), buttons,
                       buttonWidth, px(36), WS_TABSTOP | BS_DEFPUSHBUTTON, nullptr) &&
               control(IDYES, accept, width - edge - buttonWidth, buttons, buttonWidth, px(36),
                       WS_TABSTOP | BS_PUSHBUTTON, nullptr);
    }

    void paintButton(NMCUSTOMDRAW& draw) const {
        const auto dc = draw.hdc;
        const int saved = SaveDC(dc);
        auto r = draw.rc;
        const bool primary = draw.hdr.idFrom == static_cast<UINT_PTR>(cancelId);
        const bool pressed = draw.uItemState & CDIS_SELECTED, hot = draw.uItemState & CDIS_HOT;
        const auto fill = primary ? (pressed ? RGB(14, 65, 114)
                                     : hot   ? RGB(16, 84, 148)
                                             : RGB(18, 95, 163))
                                  : (pressed ? RGB(222, 234, 246)
                                     : hot   ? RGB(240, 246, 252)
                                             : RGB(255, 255, 255));
        SelectObject(dc, GetStockObject(DC_PEN));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCPenColor(dc, primary ? fill : RGB(175, 194, 212));
        SetDCBrushColor(dc, fill);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, px(12), px(12));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, primary ? RGB(255, 255, 255) : RGB(25, 43, 62));
        SelectObject(dc, bodyFont);
        DrawTextW(dc, (primary ? cancel : accept).c_str(), -1, &r,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if ((draw.uItemState & CDIS_FOCUS) &&
            !(SendMessageW(draw.hdr.hwndFrom, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
            InflateRect(&r, -px(4), -px(4));
            DrawFocusRect(dc, &r);
        }
        RestoreDC(dc, saved);
    }

    static INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<Prompt*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<Prompt*>(lp);
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            if (!self->layout(hwnd)) {
                EndDialog(hwnd, -1);
                return TRUE;
            }
            SendMessageW(hwnd, DM_SETDEFID, self->cancelId, 0);
            SetFocus(GetDlgItem(hwnd, self->cancelId));
            return FALSE;
        }
        if (!self)
            return FALSE;
        if (msg == WM_CLOSE ||
            (msg == WM_COMMAND &&
             (LOWORD(wp) == IDCANCEL || LOWORD(wp) == self->cancelId || LOWORD(wp) == IDYES))) {
            EndDialog(hwnd, msg == WM_COMMAND && LOWORD(wp) == IDYES ? IDYES : self->cancelId);
            return TRUE;
        }
        if (self->contrast)
            return FALSE;
        if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORDLG || msg == WM_CTLCOLORBTN) {
            auto dc = reinterpret_cast<HDC>(wp);
            SetBkColor(dc, RGB(255, 255, 255));
            SetTextColor(dc,
                         msg == WM_CTLCOLORSTATIC && GetDlgCtrlID(reinterpret_cast<HWND>(lp)) == 103
                             ? RGB(76, 95, 114)
                             : RGB(25, 43, 62));
            return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            auto dc = BeginPaint(hwnd, &ps);
            const int left = self->px(24), size = self->px(32);
            RECT icon{left, left, left + size, left + size};
            const int saved = SaveDC(dc);
            SelectObject(dc, GetStockObject(NULL_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, RGB(255, 239, 202));
            Ellipse(dc, icon.left, icon.top, icon.right, icon.bottom);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(144, 81, 0));
            SelectObject(dc, self->headingFont);
            DrawTextW(dc, L"!", 1, &icon, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
            RestoreDC(dc, saved);
            EndPaint(hwnd, &ps);
            return TRUE;
        }
        if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code == NM_CUSTOMDRAW) {
            auto draw = reinterpret_cast<NMCUSTOMDRAW*>(lp);
            if (draw->dwDrawStage == CDDS_PREPAINT) {
                self->paintButton(*draw);
                SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
                return TRUE;
            }
        }
        return FALSE;
    }

    bool show(HWND owner) {
        struct alignas(DWORD) {
            DLGTEMPLATE dlg;
            WORD menu, cls, caption;
        } resource{};
        resource.dlg.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
        const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &resource.dlg, owner,
                                                    proc, reinterpret_cast<LPARAM>(this));
        if (result != -1)
            return result == IDYES;
        // If the translated content cannot fit the monitor, let Windows lay it out.
        const auto text = lead + (detail.empty() ? L"" : L"\n\n" + detail);
        TASKDIALOG_BUTTON options[] = {{cancelId, cancel.c_str()}, {IDYES, accept.c_str()}};
        TASKDIALOGCONFIG config{};
        config.cbSize = sizeof(config);
        config.hwndParent = owner;
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        config.pszWindowTitle = title.c_str();
        config.pszMainInstruction = heading.c_str();
        config.pszContent = text.c_str();
        config.pszMainIcon = TD_WARNING_ICON;
        config.cButtons = 2;
        config.pButtons = options;
        config.nDefaultButton = cancelId;
        int choice = cancelId;
        return SUCCEEDED(TaskDialogIndirect(&config, &choice, nullptr, nullptr)) && choice == IDYES;
    }
};
} // namespace

bool confirm_outlook_compatibility(HWND owner, const Strings& s) {
    auto warning = s.get(Text::compat_warning);
    const auto split = warning.find(L"\n\n");
    return Prompt{s.get(Text::app),
                  s.get(Text::compat_title),
                  warning.substr(0, split),
                  split == std::wstring::npos ? L"" : warning.substr(split + 2),
                  s.get(Text::keep_off),
                  s.get(Text::enable_compat),
                  IDCANCEL,
                  s.locale()}
        .show(owner);
}

bool confirm_stop_conversion(HWND owner, const Strings& s) {
    return Prompt{s.get(Text::app),
                  s.get(Text::conversion_title),
                  s.get(Text::confirm_close),
                  {},
                  s.get(Text::back),
                  s.get(Text::stop),
                  IDNO,
                  s.locale()}
        .show(owner);
}
} // namespace openmailstudio::gui
