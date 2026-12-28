#include "viewer.h"
#include "native_control_text.h"
#include "openmailstudio/util/mailbox_limits.h"

// clang-format off
#include <commctrl.h>
// clang-format on
#include <algorithm>
#include <filesystem>
#include <set>

#include "process_host.h"

namespace openmailstudio::gui {
using native_controls::caption;
bool Viewer::query_space(wchar_t c) {
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f ||
           c == 0x205f || c == 0x3000;
}
void Viewer::status(Text key) {
    caption(status_, strings_.get(key));
}
void Viewer::search_status() {
    if (!search_view_)
        return;
    auto key = search_failed_     ? Text::viewer_read_failed
               : search_running_  ? Text::search_scanning
               : search_canceled_ ? Text::search_canceled
               : !search_matches_ ? Text::search_no_matches
                                  : Text::search_finished;
    auto text =
        strings_.get(key) + L" · " +
        strings_.format(Text::search_counts,
                        std::to_wstring(search_scanned_) + L" / " + std::to_wstring(search_total_),
                        std::to_wstring(search_matches_));
    caption(status_, text);
}
void Viewer::clear_search(bool restore) {
    if (!search_view_)
        return;
    clear_formatted();
    cancel(search_request_);
    cancel(page_request_);
    cancel(item_request_);
    KillTimer(window_, 2);
    search_view_ = search_running_ = search_canceled_ = search_failed_ = false;
    search_request_ = search_token_ = search_scanned_ = search_total_ = search_matches_ =
        search_incomplete_ = 0;
    page_request_ = item_request_ = selected_nid_ = 0;
    retry_page_ = retry_read_ = false;
    pages_.clear();
    preview_ = {};
    restoring_ = true;
    ListView_SetItemCount(list_, 0);
    restoring_ = false;
    caption(header_, L"");
    caption(body_, L"");
    caption(GetDlgItem(window_, kViewerCancel), strings_.get(Text::viewer_cancel));
    EnableWindow(GetDlgItem(window_, kViewerAssociated), TRUE);
    layout();
    if (restore && folder_) {
        auto current = folder_;
        folder_ = 0;
        select_folder(current);
    }
}
void Viewer::begin_search() {
    if (!active_ || !generation_ || !folder_ || search_input_.composing)
        return;
    clear_formatted();
    auto edit = GetDlgItem(window_, kViewerSearchEdit);
    std::wstring query(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
    auto length = GetWindowTextW(edit, query.data(), static_cast<int>(query.size()));
    query.resize(length);
    if (std::all_of(query.begin(), query.end(), query_space)) {
        clear_search();
        return;
    }
    browse::Request start;
    start.op = "search";
    start.generation = generation_;
    start.snapshot = snapshot_;
    start.nid = SendMessageW(GetDlgItem(window_, kViewerSearchScope), CB_GETCURSEL, 0, 0) == 1
                    ? 0
                    : folder_;
    start.include_body =
        SendMessageW(GetDlgItem(window_, kViewerSearchBody), BM_GETCHECK, 0, 0) == BST_CHECKED;
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, query.data(), length, nullptr, 0,
                                    nullptr, nullptr);
    if (!bytes || bytes > 1024) {
        status(Text::viewer_read_failed);
        return;
    }
    start.query.resize(bytes);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, query.data(), length, start.query.data(),
                        bytes, nullptr, nullptr);
    if (!search_view_)
        positions_[{folder_, associated_}] = {ListView_GetNextItem(list_, -1, LVNI_SELECTED),
                                              ListView_GetTopIndex(list_)};
    else
        clear_search(false);
    cancel(page_request_);
    cancel(item_request_);
    page_request_ = item_request_ = selected_nid_ = 0;
    retry_page_ = retry_read_ = false;
    pages_.clear();
    preview_ = {};
    search_start_ = std::move(start);
    search_view_ = search_running_ = true;
    search_canceled_ = search_failed_ = false;
    search_token_ = search_request_ = search_scanned_ = search_total_ = search_matches_ =
        search_incomplete_ = 0;
    restoring_ = true;
    ListView_SetItemCount(list_, 0);
    restoring_ = false;
    caption(header_, L"");
    caption(body_, strings_.get(Text::search_scanning));
    EnableWindow(GetDlgItem(window_, kViewerAssociated), FALSE);
    caption(GetDlgItem(window_, kViewerCancel), strings_.get(Text::search_cancel));
    layout();
    search_status();
    pump_search();
    SetTimer(window_, 2, 10, nullptr);
}
void Viewer::pump_search() {
    if (!active_ || !search_view_ || !search_running_ || search_request_)
        return;
    browse::Request request = search_start_;
    if (search_token_) {
        request = {};
        request.op = "search_step";
        request.generation = generation_;
        request.snapshot = snapshot_;
        request.token = search_token_;
    }
    auto id = host_.send(std::move(request));
    if (id) {
        search_request_ = id;
        if (!search_token_)
            search_token_ = id;
    }
}
void Viewer::close_mailbox() {
    clear_formatted(true);
    formatted_available_ = false;
    EnableWindow(GetDlgItem(window_, kViewerFormatted), FALSE);
    active_ = false;
    retry_read_ = retry_page_ = false;
    KillTimer(window_, 1);
    KillTimer(window_, 2);
    search_view_ = search_running_ = search_canceled_ = search_failed_ = false;
    search_request_ = search_token_ = 0;
    search_start_ = {};
    search_input_ = {};
    caption(GetDlgItem(window_, kViewerSearchEdit), L"");
    SendMessageW(GetDlgItem(window_, kViewerSearchBody), BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(window_, kViewerSearchScope), CB_SETCURSEL, 0, 0);
    caption(GetDlgItem(window_, kViewerSearchHint), L"");
    caption(GetDlgItem(window_, kViewerCancel), strings_.get(Text::viewer_cancel));
    EnableWindow(GetDlgItem(window_, kViewerAssociated), TRUE);
    for (const auto& reading : reading_windows_)
        reading->close();
    host_.stop();
    for (const auto& reading : reading_windows_)
        reading->reset();
    reading_windows_.clear();
    preview_group_ = OfflinePreview::environment_group();
    if (formatted_)
        formatted_->reset(preview_group_);
    generation_ = 0;
    snapshot_.clear();
    folder_ = selected_nid_ = 0;
    folders_request_ = page_request_ = item_request_ = 0;
    folders_.clear();
    pages_.clear();
    positions_.clear();
    readings_.clear();
    preview_ = {};
    restoring_ = true;
    TreeView_DeleteAllItems(tree_);
    ListView_SetItemCount(list_, 0);
    restoring_ = false;
    caption(header_, L"");
    caption(body_, L"");
    status(Text::viewer_choose);
    EnableWindow(GetDlgItem(window_, kViewerConvert), FALSE);
    layout();
}
void Viewer::open(const std::wstring& source) {
    close_mailbox();
    std::error_code error;
    auto absolute = std::filesystem::absolute(source, error);
    if (error) {
        status(Text::viewer_read_failed);
        return;
    }
    source_ = absolute.wstring();
    active_ = true;
    status(Text::viewer_loading);
    host_.start(window_, worker_.empty() ? worker_path() : worker_);
}
uint64_t Viewer::send(std::string op, uint64_t nid, uint64_t offset) {
    browse::Request r;
    r.op = std::move(op);
    r.generation = generation_;
    r.snapshot = snapshot_;
    r.nid = nid;
    r.offset = offset;
    r.associated = associated_;
    if (r.op == "search_page")
        r.token = search_token_;
    return host_.send(std::move(r));
}
void Viewer::cancel(uint64_t target) {
    if (target) {
        browse::Request r;
        r.op = "cancel";
        r.target = target;
        host_.send(r);
    }
}
void Viewer::request_page(uint64_t offset) {
    offset = offset / 64 * 64;
    if (!active_ || !folder_ || page_request_ || pages_.count(offset) ||
        (search_view_ && offset >= search_matches_))
        return;
    page_offset_ = offset;
    page_request_ = send(search_view_ ? "search_page" : "page", folder_, offset);
    retry_page_ = page_request_ == 0;
    if (retry_page_)
        SetTimer(window_, 1, 50, nullptr);
}
const Json* Viewer::row(int index) const {
    if (index < 0)
        return nullptr;
    auto offset = static_cast<uint64_t>(index) / 64 * 64;
    auto found = pages_.find(offset);
    if (found == pages_.end())
        return nullptr;
    const auto& items = found->second.at("items")->array;
    auto within = static_cast<size_t>(index) % 64;
    return within < items.size() ? &items[within] : nullptr;
}
void Viewer::select_folder(uint32_t nid) {
    clear_formatted();
    if (search_view_) {
        clear_search(false);
        folder_ = 0;
        caption(GetDlgItem(window_, kViewerSearchEdit), L"");
    }
    if (folder_)
        positions_[{folder_, associated_}] = {ListView_GetNextItem(list_, -1, LVNI_SELECTED),
                                              ListView_GetTopIndex(list_)};
    cancel(page_request_);
    cancel(item_request_);
    folder_ = nid;
    selected_nid_ = 0;
    item_request_ = page_request_ = 0;
    retry_read_ = retry_page_ = false;
    pages_.clear();
    preview_ = {};
    restoring_ = true;
    ListView_SetItemCount(list_, 0);
    restoring_ = false;
    caption(header_, L"");
    caption(body_, strings_.get(Text::viewer_loading));
    auto pos = positions_[{folder_, associated_}];
    request_page(static_cast<uint64_t>(std::max(0, pos.top)));
}
void Viewer::select_item() {
    if (!active_ || restoring_)
        return;
    int selected = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    const auto* item = row(selected);
    if (!item) {
        if (selected >= 0)
            request_page(selected);
        return;
    }
    auto nid = static_cast<uint32_t>(*item->uint_at("nid"));
    if (nid == selected_nid_)
        return;
    clear_formatted();
    cancel(item_request_);
    selected_nid_ = nid;
    preview_ = {};
    caption(header_, L"");
    caption(body_, strings_.get(Text::viewer_loading));
    // Coalesce keyboard/mouse bursts before sending. A bounded host queue never drops the final
    // selection: a timer retries it after older replies/cancel acknowledgements drain.
    item_request_ = 0;
    retry_read_ = true;
    SetTimer(window_, 1, 50, nullptr);
}
} // namespace openmailstudio::gui
