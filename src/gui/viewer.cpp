#include "viewer.h"
#include "native_control_text.h"
#include <memory>
#include <wrl/client.h>

#include "openmailstudio/util/mailbox_limits.h"

// clang-format off
#include <commctrl.h>
#include <shobjidl.h>
#include <windowsx.h>
// clang-format on
#include <algorithm>
#include <filesystem>
#include <set>

#include "process_host.h"

namespace openmailstudio::gui {
using native_controls::caption;
namespace {
LRESULT CALLBACK pane_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    HWND parent = reinterpret_cast<HWND>(ref);
    if (m == WM_KEYDOWN &&
        (wp == VK_F6 || (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) < 0 &&
                         (wp == VK_LEFT || wp == VK_RIGHT)))) {
        SendMessageW(parent, WM_KEYDOWN, wp, lp);
        return 0;
    }
    return DefSubclassProc(w, m, wp, lp);
}
} // namespace
Viewer::Viewer(std::function<void(const std::wstring&)> convert, Strings strings,
               std::wstring worker, UINT test_dpi)
    : strings_(std::move(strings)), convert_(std::move(convert)), worker_(std::move(worker)),
      test_dpi_(test_dpi) {}
Viewer::~Viewer() {
    for (const auto& reading : reading_windows_)
        reading->close();
    formatted_.reset();
    host_.stop();
    for (const auto& reading : reading_windows_)
        reading->reset();
    reading_windows_.clear();
    if (IsWindow(window_))
        DestroyWindow(window_);
    if (font_)
        DeleteObject(font_);
}
LRESULT CALLBACK Viewer::search_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR,
                                     DWORD_PTR ref) {
    auto* self = reinterpret_cast<Viewer*>(ref);
    auto& gate = self->search_input_;
    if (m == WM_IME_STARTCOMPOSITION)
        gate.start();
    if (m == WM_IME_ENDCOMPOSITION)
        gate.end(GetKeyState(VK_RETURN) < 0);
    if (m == WM_KEYUP && wp == VK_RETURN)
        gate.release();
    if (m == WM_KEYDOWN && wp == VK_RETURN) {
        bool submit = gate.enter((lp & (1ll << 30)) != 0);
        if (submit)
            self->begin_search();
        if (!gate.composing)
            return 0;
    }
    if (m == WM_CHAR && wp == '\r')
        return 0;
    if (m == WM_GETDLGCODE)
        return DefSubclassProc(w, m, wp, lp) | DLGC_WANTALLKEYS;
    return DefSubclassProc(w, m, wp, lp);
}
int Viewer::px(int n) const {
    return MulDiv(n, static_cast<int>(dpi_), 96);
}
bool Viewer::create(HWND owner, const std::wstring& source) {
    if (IsWindow(window_)) {
        ShowWindow(window_, SW_SHOW);
        SetForegroundWindow(window_);
        if (!source.empty() && source != source_)
            open(source);
        return true;
    }
    dpi_ = test_dpi_ ? test_dpi_ : GetDpiForSystem();
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = procedure;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"OpenMailStudio.ReadOnlyViewer";
    RegisterClassExW(&wc);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&common);
    HWND created = CreateWindowExW(
        0, wc.lpszClassName, strings_.viewer_title().c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, px(1240), px(780), owner, nullptr, wc.hInstance, this);
    if (!created)
        return false;
    ShowWindow(created, SW_SHOW);
    if (!source.empty())
        open(source);
    return true;
}
void Viewer::controls() {
    auto control = [&](const wchar_t* cls, int id, DWORD style, DWORD ex = 0) {
        return CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               GetModuleHandleW(nullptr), nullptr);
    };
    for (int id : {kViewerOpen, kViewerConvert, kViewerCloseMailbox, kViewerCancel})
        control(L"BUTTON", id, WS_TABSTOP);
    control(L"BUTTON", kViewerAssociated, BS_AUTOCHECKBOX | WS_TABSTOP);
    control(L"STATIC", kViewerSearchLabel, 0);
    control(L"EDIT", kViewerSearchEdit, WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE);
    SendMessageW(GetDlgItem(window_, kViewerSearchEdit), EM_LIMITTEXT, 256, 0);
    SetWindowSubclass(GetDlgItem(window_, kViewerSearchEdit), search_proc, 1,
                      reinterpret_cast<DWORD_PTR>(this));
    control(L"BUTTON", kViewerSearch, WS_TABSTOP);
    control(L"BUTTON", kViewerSearchClear, WS_TABSTOP);
    control(L"COMBOBOX", kViewerSearchScope, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
    control(L"BUTTON", kViewerSearchBody, WS_TABSTOP | BS_AUTOCHECKBOX);
    control(L"STATIC", kViewerSearchHint, SS_PATHELLIPSIS);
    language_ = control(L"COMBOBOX", kViewerLanguage, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    for (const auto& catalog : kCatalogs)
        SendMessageW(language_, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(
                         catalog.strings[static_cast<size_t>(Text::language_name)].data()));
    tree_ =
        control(WC_TREEVIEWW, kViewerTree,
                WS_TABSTOP | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS | TVS_SHOWSELALWAYS,
                WS_EX_CLIENTEDGE);
    list_ = control(WC_LISTVIEWW, kViewerList,
                    WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                    WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    for (int i = 0; i < 5; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(L"");
        c.cx = 100;
        ListView_InsertColumn(list_, i, &c);
    }
    header_ = control(L"EDIT", kViewerHeader, ES_MULTILINE | ES_READONLY | WS_VSCROLL);
    body_ = control(L"EDIT", kViewerBody,
                    WS_TABSTOP | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
                    WS_EX_CLIENTEDGE);
    SendMessageW(body_, EM_SETLIMITTEXT, 512 * 1024, 0);
    status_ = control(L"STATIC", kViewerStatus, SS_PATHELLIPSIS);
    if (OfflinePreview::supported()) {
        control(L"BUTTON", kViewerFormatted, WS_TABSTOP | BS_AUTOCHECKBOX);
        EnableWindow(GetDlgItem(window_, kViewerFormatted), FALSE);
        preview_group_ = OfflinePreview::environment_group();
        formatted_ = std::make_unique<OfflinePreview>(
            window_, [this](browse::Request request) { return host_.send(std::move(request)); },
            preview_group_);
        SetTimer(window_, 3, 20, nullptr);
    }
    for (HWND pane : {tree_, list_, body_})
        SetWindowSubclass(pane, pane_proc, 1, reinterpret_cast<DWORD_PTR>(window_));
    fonts();
    language(strings_);
    status(Text::viewer_choose);
    EnableWindow(GetDlgItem(window_, kViewerConvert), FALSE);
}
void Viewer::fonts() {
    HFONT old = font_;
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    metrics.lfMessageFont.lfHeight = -MulDiv(10, static_cast<int>(dpi_), 72);
    font_ = CreateFontIndirectW(&metrics.lfMessageFont);
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (old)
        DeleteObject(old);
}
void Viewer::language(Strings strings) {
    strings_ = std::move(strings);
    if (!window_)
        return;
    caption(window_, strings_.viewer_title());
    for (const auto& [id, key] : {std::pair{kViewerOpen, Text::viewer_open},
                                  {kViewerConvert, Text::viewer_convert},
                                  {kViewerCloseMailbox, Text::viewer_close_mailbox},
                                  {kViewerCancel, Text::viewer_cancel},
                                  {kViewerSearchLabel, Text::search_prompt},
                                  {kViewerSearch, Text::search_button},
                                  {kViewerSearchClear, Text::search_clear},
                                  {kViewerSearchBody, Text::search_body},
                                  {kViewerFormatted, Text::preview_format},
                                  {kViewerAssociated, Text::fai}})
        caption(GetDlgItem(window_, id), strings_.get(key));
    auto scope = GetDlgItem(window_, kViewerSearchScope);
    auto scope_index = std::max<LRESULT>(0, SendMessageW(scope, CB_GETCURSEL, 0, 0));
    SendMessageW(scope, CB_RESETCONTENT, 0, 0);
    for (auto key : {Text::search_current, Text::search_all})
        SendMessageW(scope, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(strings_.get(key).c_str()));
    SendMessageW(scope, CB_SETCURSEL, scope_index, 0);
    caption(GetDlgItem(window_, kViewerSearchHint),
            SendMessageW(GetDlgItem(window_, kViewerSearchBody), BM_GETCHECK, 0, 0) == BST_CHECKED
                ? strings_.get(Text::search_body_hint)
                : L"");
    if (search_view_)
        caption(GetDlgItem(window_, kViewerCancel), strings_.get(Text::search_cancel));
    for (size_t i = 0; i < std::size(kCatalogs); ++i)
        if (kCatalogs[i].locale == strings_.locale())
            SendMessageW(language_, CB_SETCURSEL, i, 0);
    int index = 0;
    for (auto key : {Text::viewer_subject, Text::viewer_sender, Text::viewer_date,
                     Text::viewer_state, Text::viewer_folder}) {
        auto s = strings_.get(key);
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT;
        c.pszText = s.data();
        ListView_SetColumn(list_, index++, &c);
    }
    if (preview_.kind == Json::Kind::kObject)
        render(preview_);
    for (const auto& reading : reading_windows_)
        reading->language(strings_, message_header(reading->item()), message_body(reading->item()),
                          message_status(reading->item()));
    if (search_view_)
        search_status();
    if (formatted_)
        SendMessageW(window_, kPreviewChanged, 0, 0);
    InvalidateRect(list_, nullptr, TRUE);
    layout();
}
void Viewer::layout() {
    if (!tree_)
        return;
    RECT r{};
    GetClientRect(window_, &r);
    int width = MulDiv(r.right, 96, static_cast<int>(dpi_)),
        height = MulDiv(r.bottom, 96, static_cast<int>(dpi_));
    split_left_ = std::clamp(split_left_, 150, std::max(150, width - 580));
    split_right_ =
        std::clamp(split_right_, split_left_ + 270, std::max(split_left_ + 270, width - 270));
    auto place = [&](HWND child, int x, int y, int w, int h) {
        MoveWindow(child, px(x), px(y), px(w), px(h), TRUE);
    };
    HDC dc = GetDC(window_);
    auto old = SelectObject(dc, font_);
    int x = 10;
    for (int id : {kViewerOpen, kViewerConvert, kViewerCloseMailbox, kViewerCancel}) {
        wchar_t label[256]{};
        GetWindowTextW(GetDlgItem(window_, id), label, 256);
        SIZE extent{};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &extent);
        int size = std::max(80, MulDiv(extent.cx, 96, static_cast<int>(dpi_)) + 24);
        place(GetDlgItem(window_, id), x, 8, size, 32);
        x += size + 8;
    }
    place(language_, std::max(x, width - 190), 8, 180, 260);
    auto label_width = [&](int id) {
        wchar_t label[512]{};
        GetWindowTextW(GetDlgItem(window_, id), label, 512);
        SIZE extent{};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &extent);
        return MulDiv(extent.cx, 96, static_cast<int>(dpi_)) + 26;
    };
    const int associated_width = std::max(130, label_width(kViewerAssociated));
    place(GetDlgItem(window_, kViewerAssociated), 10, 46, associated_width, 26);
    place(GetDlgItem(window_, kViewerSearchScope), associated_width + 24, 46, 230, 240);
    place(GetDlgItem(window_, kViewerSearchBody), associated_width + 270, 46,
          width - associated_width - 280, 26);
    place(GetDlgItem(window_, kViewerSearchHint), 10, 78, width - 20, 24);
    const int label = label_width(kViewerSearchLabel),
              button = std::max(80, label_width(kViewerSearch)),
              clear = std::max(80, label_width(kViewerSearchClear));
    place(GetDlgItem(window_, kViewerSearchLabel), 10, 112, label, 28);
    place(GetDlgItem(window_, kViewerSearchEdit), label + 14, 110,
          width - label - button - clear - 50, 30);
    place(GetDlgItem(window_, kViewerSearch), width - button - clear - 28, 110, button, 30);
    place(GetDlgItem(window_, kViewerSearchClear), width - clear - 10, 110, clear, 30);
    SelectObject(dc, old);
    ReleaseDC(window_, dc);
    const int top = 148, bottom = height - 36;
    place(tree_, 10, top, split_left_ - 14, bottom - top);
    place(list_, split_left_ + 4, top, split_right_ - split_left_ - 8, bottom - top);
    place(header_, split_right_ + 4, top, width - split_right_ - 14, 118);
    int format_height = formatted_ ? 30 : 0;
    if (formatted_)
        place(GetDlgItem(window_, kViewerFormatted), split_right_ + 4, top + 122,
              width - split_right_ - 14, 28);
    place(body_, split_right_ + 4, top + 122 + format_height, width - split_right_ - 14,
          bottom - top - 122 - format_height);
    if (formatted_) {
        RECT bounds{};
        GetWindowRect(body_, &bounds);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
        formatted_->bounds(bounds);
    }
    place(status_, 10, height - 28, width - 20, 24);
    int list_width = split_right_ - split_left_ - 28;
    for (int i = 0; i < 4; ++i)
        ListView_SetColumnWidth(list_, i,
                                px(i == 0   ? std::max(110, list_width * 4 / 10)
                                   : i == 1 ? 130
                                   : i == 2 ? 150
                                            : 120));
    ListView_SetColumnWidth(list_, 4, search_view_ ? px(190) : 0);
    InvalidateRect(window_, nullptr, TRUE);
}
void Viewer::pick() {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return;
    COMDLG_FILTERSPEC filter[] = {{L"OST", L"*.ost"}, {L"*", L"*.*"}};
    dialog->SetFileTypes(2, filter);
    dialog->SetOptions(FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(dialog->Show(window_))) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
                open(path);
            }
        }
    }
}
bool Viewer::layout_valid() const {
    RECT client{};
    GetClientRect(window_, &client);
    for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT r{};
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&r), 2);
        if (child == language_ || GetDlgCtrlID(child) == kViewerSearchScope)
            r.bottom = r.top + px(32);
        if (r.left < 0 || r.top < 0 || r.right > client.right || r.bottom > client.bottom ||
            r.right <= r.left || r.bottom <= r.top)
            return false;
    }
    return true;
}
LRESULT CALLBACK Viewer::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Viewer*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->message(message, wp, lp) : DefWindowProcW(window, message, wp, lp);
}
LRESULT Viewer::message(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE:
        dpi_ = test_dpi_ ? test_dpi_ : GetDpiForWindow(window_);
        controls();
        return 0;
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lp);
        info->ptMinTrackSize = {px(1000), px(560)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        fonts();
        auto* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(window_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_F6) {
            auto focus = GetFocus();
            if (focus == list_ && formatted_ && formatted_->focus())
                return 0;
            SetFocus(focus == tree_ ? list_ : focus == list_ ? body_ : tree_);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) < 0 &&
            (wp == VK_LEFT || wp == VK_RIGHT)) {
            (GetKeyState(VK_SHIFT) < 0 ? split_right_ : split_left_) += wp == VK_LEFT ? -20 : 20;
            layout();
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: {
        int x = MulDiv(GET_X_LPARAM(lp), 96, static_cast<int>(dpi_));
        if (std::abs(x - split_left_) <= 5)
            dragging_ = 1;
        if (std::abs(x - split_right_) <= 5)
            dragging_ = 2;
        if (dragging_)
            SetCapture(window_);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dragging_) {
            (dragging_ == 1 ? split_left_ : split_right_) =
                MulDiv(GET_X_LPARAM(lp), 96, static_cast<int>(dpi_));
            layout();
        }
        return 0;
    case WM_LBUTTONUP:
        dragging_ = 0;
        ReleaseCapture();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == kViewerSearchEdit && HIWORD(wp) == EN_CHANGE && search_view_ &&
            !search_input_.composing) {
            wchar_t text[257]{};
            GetWindowTextW(GetDlgItem(window_, kViewerSearchEdit), text, 257);
            if (std::all_of(text, text + lstrlenW(text), query_space))
                clear_search();
        } else if (LOWORD(wp) == kViewerLanguage && HIWORD(wp) == CBN_SELCHANGE) {
            auto index = SendMessageW(language_, CB_GETCURSEL, 0, 0);
            if (index >= 0 && static_cast<size_t>(index) < std::size(kCatalogs))
                language(strings_.with_locale(kCatalogs[index].locale));
        } else if (HIWORD(wp) == BN_CLICKED) {
            switch (LOWORD(wp)) {
            case kViewerOpen:
                pick();
                break;
            case kViewerConvert:
                if (generation_ && convert_)
                    convert_(source_);
                break;
            case kViewerCloseMailbox:
                close_mailbox();
                break;
            case kViewerCancel:
                clear_formatted();
                if (search_view_) {
                    cancel(search_request_);
                    search_request_ = 0;
                    search_running_ = false;
                    search_canceled_ = true;
                    search_failed_ = false;
                    KillTimer(window_, 2);
                    search_status();
                    break;
                }
                if (!generation_) {
                    close_mailbox();
                    status(Text::viewer_canceled);
                    break;
                }
                retry_read_ = retry_page_ = false;
                KillTimer(window_, 1);
                cancel(item_request_);
                cancel(page_request_);
                cancel(folders_request_);
                item_request_ = page_request_ = folders_request_ = 0;
                selected_nid_ = 0;
                caption(body_, strings_.get(Text::viewer_canceled));
                status(Text::viewer_canceled);
                break;
            case kViewerSearch:
                begin_search();
                break;
            case kViewerFormatted:
                clear_formatted(true);
                // Restore only on an explicit mode change. A generic clear also runs during
                // cancellation/source failure and must not overwrite those statuses later.
                if (active_ && preview_.kind == Json::Kind::kObject &&
                    SendMessageW(GetDlgItem(window_, kViewerFormatted), BM_GETCHECK, 0, 0) !=
                        BST_CHECKED)
                    text_status(preview_);
                show_formatted();
                break;
            case kViewerSearchClear:
                caption(GetDlgItem(window_, kViewerSearchEdit), L"");
                clear_search();
                break;
            case kViewerSearchBody:
                caption(GetDlgItem(window_, kViewerSearchHint),
                        SendMessageW(GetDlgItem(window_, kViewerSearchBody), BM_GETCHECK, 0, 0) ==
                                BST_CHECKED
                            ? strings_.get(Text::search_body_hint)
                            : L"");
                break;
            case kViewerAssociated: {
                auto next = SendMessageW(GetDlgItem(window_, kViewerAssociated), BM_GETCHECK, 0,
                                         0) == BST_CHECKED;
                auto previous = associated_;
                if (folder_)
                    positions_[{folder_, previous}] = {
                        ListView_GetNextItem(list_, -1, LVNI_SELECTED),
                        ListView_GetTopIndex(list_)};
                associated_ = next;
                auto current = folder_;
                folder_ = 0;
                if (current)
                    select_folder(current);
                break;
            }
            }
        }
        return 0;
    case WM_NOTIFY: {
        const auto* n = reinterpret_cast<NMHDR*>(lp);
        if (n->hwndFrom == tree_ && n->code == TVN_SELCHANGEDW && !restoring_)
            select_folder(
                static_cast<uint32_t>(reinterpret_cast<NMTREEVIEWW*>(lp)->itemNew.lParam));
        if (n->hwndFrom == list_) {
            if (n->code == LVN_GETDISPINFOW) {
                auto* info = reinterpret_cast<NMLVDISPINFOW*>(lp);
                auto* item = row(info->item.iItem);
                std::wstring value;
                if (!item) {
                    request_page(info->item.iItem);
                    value = strings_.get(Text::viewer_loading);
                } else if (info->item.iSubItem == 0) {
                    value = from_utf8(item->string_at("subject"));
                    if (value.empty())
                        value = strings_.get(Text::viewer_no_subject);
                    if (browse::bool_at(*item, "attachment"))
                        value = L"📎 " + value;
                    if (item->string_at("state") != "ok")
                        value = L"[" + state_text(item->string_at("state")) + L"] " + value;
                } else if (info->item.iSubItem == 1)
                    value = from_utf8(item->string_at("sender"));
                else if (info->item.iSubItem == 2)
                    value = date_text(*item->uint_at("date"));
                else if (info->item.iSubItem == 4) {
                    for (const auto& folder : folders_)
                        if (folder.uint_at("nid") == item->uint_at("folder")) {
                            value = from_utf8(folder.string_at("name"));
                            break;
                        }
                    value += L" (#" + std::to_wstring(*item->uint_at("folder")) + L")";
                } else
                    value = (browse::bool_at(*item, "attachment")
                                 ? strings_.get(Text::viewer_attachment) + L" · "
                                 : L"") +
                            (browse::bool_at(*item, "truncated")
                                 ? state_text("truncated")
                                 : state_text(item->string_at("state")));
                if ((info->item.mask & LVIF_TEXT) && info->item.pszText &&
                    info->item.cchTextMax > 0)
                    (void)lstrcpynW(info->item.pszText, value.c_str(), info->item.cchTextMax);
            } else if (n->code == LVN_ITEMCHANGED)
                select_item();
            else if (n->code == NM_DBLCLK || n->code == NM_RETURN) {
                auto* item = row(ListView_GetNextItem(list_, -1, LVNI_SELECTED));
                if (item && readings_.size() < 4) {
                    auto id = send("item", *item->uint_at("nid"));
                    if (id)
                        readings_[id] = static_cast<uint32_t>(*item->uint_at("nid"));
                }
            }
        }
        return 0;
    }
    case kBrowseChanged:
        updated();
        return 0;
    case kPreviewChanged:
        if (formatted_) {
            auto state = formatted_->state();
            ShowWindow(body_, state.phase == PreviewPhase::shown ? SW_HIDE : SW_SHOW);
            if (state.phase == PreviewPhase::unavailable)
                status(Text::preview_unavailable);
            else if (state.phase == PreviewPhase::shown && !search_view_)
                status(state.incomplete ? Text::preview_partial : Text::preview_format);
        }
        return 0;
    case WM_TIMER:
        if (wp == 3) {
            if (formatted_)
                formatted_->pump();
            for (const auto& reading : reading_windows_)
                reading->pump();
            std::erase_if(reading_windows_, [](const auto& reading) { return reading->retired(); });
            return 0;
        }
        if (wp == 2) {
            pump_search();
            return 0;
        }
        if (wp == 1) {
            if (!active_) {
                KillTimer(window_, 1);
                return 0;
            }
            if (retry_page_)
                request_page(page_offset_);
            if (retry_read_ && selected_nid_) {
                item_request_ = send("item", selected_nid_);
                if (item_request_)
                    retry_read_ = false;
            }
            if (!retry_read_ && !retry_page_)
                KillTimer(window_, 1);
        }
        return 0;
    case WM_CLOSE:
        close_mailbox();
        DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        for (const auto& reading : reading_windows_)
            reading->close();
        formatted_.reset();
        host_.stop();
        for (const auto& reading : reading_windows_)
            reading->reset();
        reading_windows_.clear();
        return 0;
    case WM_NCDESTROY: {
        auto window = window_;
        window_ = nullptr;
        return DefWindowProcW(window, m, wp, lp);
    }
    }
    return DefWindowProcW(window_, m, wp, lp);
}
} // namespace openmailstudio::gui
