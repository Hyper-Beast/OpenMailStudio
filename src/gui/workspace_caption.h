#pragma once
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <optional>
#include <string_view>

#pragma comment(lib, "msimg32.lib")

namespace openmailstudio::gui::workspace_ui {
// The shell and the separate HTML mail window stay below this client-area strip.
// Keep WS_OVERLAPPEDWINDOW so the OS owns moving, sizing and system commands.
class WorkspaceCaption {
    bool custom = false;
    int hot = HTNOWHERE, pressed = HTNOWHERE;

    static bool enabled() {
        HIGHCONTRASTW hc{sizeof(hc)};
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
               !(hc.dwFlags & HCF_HIGHCONTRASTON);
    }
    static int px(HWND hwnd, int dip) { return MulDiv(dip, GetDpiForWindow(hwnd), 96); }
    static bool button(int hit) {
        return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE;
    }
    static RECT strip(HWND hwnd) {
        RECT r{};
        GetClientRect(hwnd, &r);
        r.bottom = std::min<LONG>(r.bottom, px(hwnd, 34));
        return r;
    }
    static int hitClient(HWND hwnd, POINT pt) {
        const RECT r = strip(hwnd);
        if (!PtInRect(&r, pt))
            return HTNOWHERE;
        const int width = px(hwnd, 46);
        if (pt.x >= r.right - width)
            return HTCLOSE;
        if (pt.x >= r.right - 2 * width)
            return HTMAXBUTTON;
        if (pt.x >= r.right - 3 * width)
            return HTMINBUTTON;
        if (pt.x < px(hwnd, 36))
            return HTSYSMENU;
        return HTCAPTION;
    }
    static void invalidate(HWND hwnd) {
        const auto r = strip(hwnd);
        InvalidateRect(hwnd, &r, FALSE);
    }
    void hover(HWND hwnd, int hit) {
        const int next = button(hit) ? hit : HTNOWHERE;
        if (next != hot) {
            hot = next;
            invalidate(hwnd);
        }
    }
    static void fill(HDC dc, const RECT& r, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void draw(HWND hwnd, HDC dest) const {
        const auto r = strip(hwnd);
        if (IsRectEmpty(&r))
            return;
        const auto dc = CreateCompatibleDC(dest);
        const auto surface = CreateCompatibleBitmap(dest, r.right, r.bottom);
        if (!dc || !surface) {
            if (dc) DeleteDC(dc);
            if (surface) DeleteObject(surface);
            return;
        }
        const auto oldSurface = SelectObject(dc, surface);
        const bool active = GetActiveWindow() == hwnd;
        const COLORREF ink = active ? RGB(25, 43, 62) : RGB(100, 117, 135);
        const int width = px(hwnd, 46);
        const LONG end = r.right - 3 * width;
        fill(dc, r, RGB(245, 247, 250));
        if (active) {
            TRIVERTEX stops[] = {{0, 0, 0xe600, 0xf100, 0xfd00, 0xffff},
                                 {std::min<LONG>(px(hwnd, 600),r.right), r.bottom,
                                  0xf500, 0xf700, 0xfa00, 0xffff}};
            GRADIENT_RECT ramp{0, 1};
            GradientFill(dc, stops, 2, &ramp, 1, GRADIENT_FILL_RECT_H);
        }
        fill(dc, {0, r.bottom - 1, r.right, r.bottom}, RGB(220, 227, 234));
        const auto saved = SaveDC(dc);
        IntersectClipRect(dc, 0, 0, end, r.bottom);
        auto icon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
        const auto size = px(hwnd, 20);
        if (icon) {
            const int x = px(hwnd, 13), y = (r.bottom - size) / 2;
            const auto clip = CreateRoundRectRgn(x, y, x + size + 1, y + size + 1,
                                                  px(hwnd, 8), px(hwnd, 8));
            const auto beforeIcon = SaveDC(dc);
            if (clip)
                ExtSelectClipRgn(dc, clip, RGN_AND);
            DrawIconEx(dc, x, y, icon, size, size, 0, nullptr, DI_NORMAL);
            RestoreDC(dc, beforeIcon);
            if (clip)
                DeleteObject(clip);
        }
        wchar_t title[1024]{};
        GetWindowTextW(hwnd, title, ARRAYSIZE(title));
        const auto font = CreateFontW(-px(hwnd, 13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ink);
        RECT label{px(hwnd, 42), 0, end - px(hwnd, 8), r.bottom};
        constexpr UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (std::wstring_view(title) == L"OpenMailStudio" && label.right - label.left > px(hwnd, 128)) {
            const auto text = L"OpenMail";
            SIZE extent{};
            GetTextExtentPoint32W(dc, text, 8, &extent);
            DrawTextW(dc, text, 8, &label, format);
            label.left += extent.cx;
            if (active)
                SetTextColor(dc, RGB(18, 95, 163));
            DrawTextW(dc, L"Studio", -1, &label, format);
        } else if (label.right > label.left) {
            DrawTextW(dc, title, -1, &label, format);
        }
        RestoreDC(dc, saved);
        DeleteObject(font);
        const auto symbols = CreateFontW(-px(hwnd, 10), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe MDL2 Assets");
        const auto oldFont = SelectObject(dc, symbols);
        SetBkMode(dc, TRANSPARENT);
        RECT box{end, 0, end + width, r.bottom - 1};
        for (int part : {HTMINBUTTON, HTMAXBUTTON, HTCLOSE}) {
            const bool over = hot == part && (pressed == HTNOWHERE || pressed == part);
            if (over) {
                const auto tint = pressed == part ? RGB(204, 222, 241) : RGB(224, 234, 243);
                const auto red = pressed == part ? RGB(183, 30, 49) : RGB(196, 43, 28);
                fill(dc, box, part == HTCLOSE ? red : tint);
            }
            SetTextColor(dc, over && part == HTCLOSE ? RGB(255,255,255) : ink);
            const auto glyph = part == HTMINBUTTON ? L"\ue921" : part == HTCLOSE ? L"\ue8bb"
                               : IsZoomed(hwnd) ? L"\ue923" : L"\ue922";
            DrawTextW(dc, glyph, 1, &box, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            OffsetRect(&box, width, 0);
        }
        SelectObject(dc, oldFont);
        DeleteObject(symbols);
        BitBlt(dest, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldSurface);
        DeleteObject(surface);
        DeleteDC(dc);
    }

  public:
    int height(HWND hwnd) const { return custom ? strip(hwnd).bottom : 0; }
    std::optional<LRESULT> handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE)
            custom = enabled();
        if (msg == WM_SETTINGCHANGE && custom != enabled()) {
            if (pressed != HTNOWHERE && GetCapture() == hwnd)
                ReleaseCapture();
            hot = pressed = HTNOWHERE;
            custom = !custom;
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOZORDER |
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        if (!custom)
            return {};
        switch (msg) {
        case WM_NCCALCSIZE: {
            // The first RECT has the same layout for both forms of WM_NCCALCSIZE.
            auto& client = *reinterpret_cast<RECT*>(l);
            const auto outer = client;
            DefWindowProcW(hwnd, msg, w, l);
            // A maximized window extends beyond the monitor by the resize border.
            client.top = outer.top + (IsZoomed(hwnd) ? client.left - outer.left : 0);
            return 0;
        }
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &p);
            if (!IsZoomed(hwnd) && p.y >= 0 && p.y < px(hwnd, 5)) {
                const auto r = strip(hwnd);
                return p.x < px(hwnd, 8) ? HTTOPLEFT : p.x >= r.right - px(hwnd, 8) ? HTTOPRIGHT : HTTOP;
            }
            const int part = hitClient(hwnd, p);
            if (part != HTNOWHERE)
                return part;
            break;
        }
        case WM_NCMOUSEMOVE:
            hover(hwnd, static_cast<int>(w));
            if (button(hot)) {
                TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
                TrackMouseEvent(&t);
            }
            break;
        case WM_NCMOUSELEAVE:
            hover(hwnd, HTNOWHERE);
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (button(static_cast<int>(w))) {
                pressed = hot = static_cast<int>(w);
                SetCapture(hwnd);
                invalidate(hwnd);
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
        case WM_LBUTTONUP:
            if (pressed != HTNOWHERE) {
                const int part = hitClient(hwnd, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
                hover(hwnd, part);
                if (msg == WM_LBUTTONUP) {
                    const bool invoke = pressed == part;
                    ReleaseCapture();
                    if (invoke)
                        PostMessageW(hwnd, WM_SYSCOMMAND, part == HTCLOSE ? SC_CLOSE :
                                     part == HTMINBUTTON ? SC_MINIMIZE :
                                     IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
                }
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            pressed = hot = HTNOWHERE;
            invalidate(hwnd);
            break;
        case WM_NCACTIVATE:
            invalidate(hwnd);
            return DefWindowProcW(hwnd, msg, w, -1);
        case WM_SETTEXT:
        case WM_SIZE:
            invalidate(hwnd);
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            auto dc = BeginPaint(hwnd, &ps);
            draw(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            draw(hwnd, reinterpret_cast<HDC>(w));
            return 0;
        }
        return {};
    }
};
} // namespace openmailstudio::gui::workspace_ui
