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
std::wstring Viewer::date_text(uint64_t value) {
    if (!value)
        return {};
    FILETIME utc{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)}, local{};
    SYSTEMTIME time{};
    if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &time))
        return {};
    wchar_t date[128]{}, clock[128]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &time, nullptr, date, 128, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, clock, 128);
    return std::wstring(date) + L" " + clock;
}
std::wstring Viewer::state_text(const std::string& state) const {
    if (state == "html-text-partial" || state == "rtf-text-partial")
        return strings_.get(Text::viewer_simplified_partial);
    auto key = state == "plain" || state == "ok"             ? Text::viewer_readonly
               : state == "html-text" || state == "rtf-text" ? Text::viewer_simplified
               : state == "empty"                            ? Text::viewer_empty_body
               : state == "html-only"                        ? Text::viewer_html
               : state == "rtf-only"                         ? Text::viewer_rtf
               : state == "truncated"                        ? Text::viewer_truncated
               : state == "missing"                          ? Text::viewer_missing
               : state == "unsupported"                      ? Text::viewer_unsupported
               : state == "unavailable" || state == "absent" ? Text::viewer_unavailable
                                                             : Text::viewer_corrupt;
    return strings_.get(key);
}
std::wstring Viewer::message_header(const Json& item) const {
    auto subject = from_utf8(item.string_at("subject"));
    if (subject.empty())
        subject = strings_.get(Text::viewer_no_subject);
    auto header = subject + L"\r\n" + strings_.get(Text::viewer_sender) + L": " +
                  from_utf8(item.string_at("sender")) + L"\r\n" + strings_.get(Text::viewer_to) +
                  L": " + from_utf8(item.string_at("recipients")) + L"\r\n" +
                  strings_.get(Text::viewer_date) + L": " + date_text(*item.uint_at("date"));
    if (!item.string_at("cc").empty())
        header += L"\r\n" + strings_.get(Text::viewer_cc) + L": " + from_utf8(item.string_at("cc"));
    return header;
}
std::wstring Viewer::message_body(const Json& item) const {
    auto state =
        item.string_at("state") == "ok" ? item.string_at("body_state") : item.string_at("state");
    auto text = state_text(state) + L"\r\n\r\n" + from_utf8(item.string_at("body"));
    if (const auto* attachments = item.at("attachments");
        attachments && !attachments->array.empty()) {
        text += L"\r\n\r\n" + strings_.get(Text::viewer_attachment) + L":\r\n";
        for (const auto& attachment : attachments->array) {
            auto name = from_utf8(attachment.string_at("name"));
            text += (name.empty() ? L"#" + std::to_wstring(*attachment.uint_at("nid")) : name);
            if (browse::bool_at(attachment, "size_known"))
                text += L" (" + std::to_wstring(*attachment.uint_at("size")) + L" B)";
            if (attachment.string_at("state") != "ok")
                text += L" — " + (attachment.string_at("state") == "unavailable"
                                      ? strings_.get(Text::viewer_metadata_unavailable)
                                      : state_text(attachment.string_at("state")));
            text += L"\r\n";
        }
    }
    if (item.string_at("attachments_state") != "ok")
        text += L"\r\n" + strings_.get(Text::viewer_attachment) + L": " +
                (item.string_at("attachments_state") == "unavailable"
                     ? strings_.get(Text::viewer_metadata_unavailable)
                     : state_text(item.string_at("attachments_state")));
    return text;
}
void Viewer::render(const Json& item) {
    caption(header_, message_header(item));
    caption(body_, message_body(item));
    text_status(item);
}
void Viewer::text_status(const Json& item) {
    if (search_view_)
        search_status();
    else
        caption(status_, message_status(item));
}
std::wstring Viewer::message_status(const Json& item) const {
    return state_text(item.string_at("state") == "ok" ? item.string_at("body_state")
                                                      : item.string_at("state"));
}
ReadingWindow* Viewer::reading_window(HWND window) const {
    for (const auto& reading : reading_windows_)
        if (window && reading->window() == window)
            return reading.get();
    return nullptr;
}
void Viewer::reading(const Json& item) {
    std::erase_if(reading_windows_, [](const auto& reading) { return reading->retired(); });
    // Closed windows with pending results also count toward the bound until their tokens drain.
    if (reading_windows_.size() >= 4) {
        status(Text::viewer_busy);
        return;
    }
    // An immutable copy belongs to this window; later selections cannot change its mail identity.
    auto reading = std::make_unique<ReadingWindow>(
        strings_, item, generation_, snapshot_,
        [this](browse::Request request) { return host_.send(std::move(request)); },
        formatted_available_, dpi_, preview_group_);
    if (reading->create(window_, message_header(item), message_body(item), message_status(item)))
        reading_windows_.push_back(std::move(reading));
}
void Viewer::build_tree() {
    restoring_ = true;
    TreeView_DeleteAllItems(tree_);
    std::map<uint32_t, HTREEITEM> inserted;
    std::set<uint32_t> waiting;
    for (const auto& f : folders_)
        waiting.insert(static_cast<uint32_t>(*f.uint_at("nid")));
    for (size_t pass = 0; !waiting.empty() && pass <= folders_.size(); ++pass) {
        bool changed = false;
        for (const auto& f : folders_) {
            auto nid = static_cast<uint32_t>(*f.uint_at("nid")),
                 parent = static_cast<uint32_t>(*f.uint_at("parent"));
            if (!waiting.count(nid) ||
                (pass < folders_.size() && parent != nid && waiting.count(parent)))
                continue;
            auto label = from_utf8(f.string_at("name"));
            if (label.empty())
                label = L"#" + std::to_wstring(nid);
            label += L" (" + std::to_wstring(*f.uint_at("normal")) + L" / " +
                     std::to_wstring(*f.uint_at("associated")) + L")";
            if (f.string_at("state") != "ok")
                label += L" — " + state_text(f.string_at("state"));
            TVINSERTSTRUCTW insert{};
            insert.hParent = inserted.count(parent) ? inserted[parent] : TVI_ROOT;
            insert.hInsertAfter = TVI_LAST;
            insert.item.mask = TVIF_TEXT | TVIF_PARAM;
            insert.item.pszText = label.data();
            insert.item.lParam = nid;
            inserted[nid] = TreeView_InsertItem(tree_, &insert);
            waiting.erase(nid);
            changed = true;
        }
        if (!changed && pass < folders_.size())
            pass = folders_.size() - 1;
    }
    for (auto [_, node] : inserted)
        TreeView_Expand(tree_, node, TVE_EXPAND);
    restoring_ = false;
    HTREEITEM first = nullptr;
    for (const auto& f : folders_)
        if (*f.uint_at("normal")) {
            first = inserted[static_cast<uint32_t>(*f.uint_at("nid"))];
            break;
        }
    if (!first)
        first = TreeView_GetRoot(tree_);
    if (first)
        TreeView_SelectItem(tree_, first);
    else
        status(Text::viewer_empty_folder);
}
void Viewer::updated() {
    auto state = host_.snapshot();
    if (!active_)
        return;
    if (!state.failure.empty()) {
        clear_formatted(true);
        for (const auto& reading : reading_windows_)
            reading->close();
        host_.stop();
        preview_group_ = OfflinePreview::environment_group();
        if (formatted_)
            formatted_->reset(preview_group_);
        for (const auto& reading : reading_windows_)
            reading->reset();
        reading_windows_.clear();
        active_ = false;
        preview_ = {};
        caption(header_, L"");
        retry_read_ = retry_page_ = false;
        KillTimer(window_, 1);
        KillTimer(window_, 2);
        search_running_ = false;
        search_failed_ = true;
        search_request_ = 0;
        page_request_ = item_request_ = folders_request_ = 0;
        selected_nid_ = 0;
        status(Text::viewer_worker_failed);
        caption(body_, strings_.get(Text::viewer_worker_failed));
        EnableWindow(GetDlgItem(window_, kViewerConvert), FALSE);
        return;
    }
    for (const auto& reply : state.replies) {
        auto id = *reply.uint_at("id");
        auto op = reply.string_at("op");
        const auto& data = *reply.at("data");
        if (reply.string_at("status") != "ok" &&
            data.string_at("code") == "browse.source_changed") {
            close_mailbox();
            status(Text::viewer_source_changed);
            caption(body_, strings_.get(Text::viewer_source_changed));
            return;
        }
        if (formatted_ && formatted_->receive(reply))
            continue;
        bool read_reply = false;
        for (const auto& reading : reading_windows_)
            if (reading->receive(reply)) {
                read_reply = true;
                break;
            }
        if (read_reply)
            continue;
        if (reply.string_at("status") != "ok") {
            if (id == search_request_ && search_view_) {
                search_request_ = 0;
                search_running_ = false;
                search_canceled_ = reply.string_at("status") == "canceled";
                search_failed_ = !search_canceled_;
                KillTimer(window_, 2);
                search_status();
                if (!search_matches_)
                    caption(body_, strings_.get(search_canceled_ ? Text::search_canceled
                                                                 : Text::viewer_read_failed));
                continue;
            }
            if (id == item_request_ || id == page_request_ || id == folders_request_ ||
                op == "open") {
                if (id == item_request_)
                    item_request_ = 0;
                if (id == page_request_)
                    page_request_ = 0;
                if (id == folders_request_)
                    folders_request_ = 0;
                status(reply.string_at("status") == "canceled" ? Text::viewer_canceled
                                                               : Text::viewer_read_failed);
                caption(body_, strings_.get(reply.string_at("status") == "canceled"
                                                ? Text::viewer_canceled
                                                : Text::viewer_read_failed));
            }
            readings_.erase(id);
            continue;
        }
        if (op == "hello") {
            formatted_available_ = browse::bool_at(data, "formatted");
            EnableWindow(GetDlgItem(window_, kViewerFormatted), formatted_available_);
            browse::Request r;
            r.op = "open";
            int size =
                WideCharToMultiByte(CP_UTF8, 0, source_.data(), static_cast<int>(source_.size()),
                                    nullptr, 0, nullptr, nullptr);
            r.path.resize(size);
            WideCharToMultiByte(CP_UTF8, 0, source_.data(), static_cast<int>(source_.size()),
                                r.path.data(), size, nullptr, nullptr);
            if (!host_.send(r))
                status(Text::viewer_read_failed);
        } else if (op == "open") {
            generation_ = *reply.uint_at("generation");
            snapshot_ = reply.string_at("snapshot");
            EnableWindow(GetDlgItem(window_, kViewerConvert), TRUE);
            folders_request_ = send("folders");
        } else if (reply.uint_at("generation") != generation_ ||
                   reply.string_at("snapshot") != snapshot_)
            continue;
        else if (op == "folders" && id == folders_request_) {
            folders_.insert(folders_.end(), data.at("folders")->array.begin(),
                            data.at("folders")->array.end());
            if (folders_.size() > util::mailbox_limits::folders) {
                close_mailbox();
                status(Text::viewer_read_failed);
                return;
            }
            if (folders_.size() < *data.uint_at("total"))
                folders_request_ = send("folders", 0, folders_.size());
            else {
                folders_request_ = 0;
                build_tree();
            }
        } else if ((op == "search" || op == "search_step") && search_view_ &&
                   id == search_request_ && data.uint_at("token") == search_token_) {
            search_request_ = 0;
            const auto scanned = *data.uint_at("scanned"), matches = *data.uint_at("matches"),
                       incomplete = *data.uint_at("incomplete"), total = *data.uint_at("total");
            if (scanned < search_scanned_ || matches < search_matches_ ||
                incomplete < search_incomplete_ ||
                (op == "search_step" && total != search_total_)) {
                close_mailbox();
                status(Text::viewer_worker_failed);
                return;
            }
            bool first = search_matches_ == 0;
            search_scanned_ = scanned;
            search_total_ = total;
            search_matches_ = matches;
            search_incomplete_ = incomplete;
            search_running_ = !browse::bool_at(data, "finished");
            // A result page that was short can grow while scanning; completed pages are stable.
            std::erase_if(pages_, [&](const auto& page) {
                return page.second.at("items")->array.size() < 64 &&
                       page.first + page.second.at("items")->array.size() < matches;
            });
            restoring_ = true;
            ListView_SetItemCountEx(list_, static_cast<int>(matches),
                                    LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
            if (first && matches)
                ListView_SetItemState(list_, 0, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
            restoring_ = false;
            if (matches)
                request_page(static_cast<uint64_t>(std::max(0, ListView_GetTopIndex(list_))));
            else if (!search_running_)
                caption(body_, strings_.get(Text::search_no_matches));
            search_status();
            if (!search_running_)
                KillTimer(window_, 2);
        } else if (id == page_request_ &&
                   ((op == "page" && !search_view_ && data.uint_at("folder") == folder_ &&
                     browse::bool_at(data, "associated") == associated_) ||
                    (op == "search_page" && search_view_ &&
                     data.uint_at("token") == search_token_))) {
            page_request_ = 0;
            pages_[page_offset_] = data;
            if (pages_.size() > 4) {
                auto evict = pages_.begin();
                if (evict->first == page_offset_)
                    ++evict;
                pages_.erase(evict);
            }
            if (search_view_) {
                InvalidateRect(list_, nullptr, FALSE);
                select_item();
                search_status();
                continue;
            }
            const int total = static_cast<int>(*data.uint_at("total"));
            if (total > util::mailbox_limits::nodes) {
                close_mailbox();
                status(Text::viewer_read_failed);
                return;
            }
            bool initial = ListView_GetItemCount(list_) == 0;
            restoring_ = true;
            ListView_SetItemCountEx(list_, total, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
            if (initial && total) {
                auto pos = positions_[{folder_, associated_}];
                int selected = std::clamp(pos.selection, 0, total - 1);
                ListView_SetItemState(list_, selected, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(list_, selected, FALSE);
                RECT item_rect{};
                if (ListView_GetItemRect(list_, 0, &item_rect, LVIR_BOUNDS))
                    ListView_Scroll(
                        list_, 0,
                        (std::clamp(pos.top, 0, total - 1) - ListView_GetTopIndex(list_)) *
                            (item_rect.bottom - item_rect.top));
            }
            restoring_ = false;
            InvalidateRect(list_, nullptr, FALSE);
            if (!total) {
                status(Text::viewer_empty_folder);
                caption(body_, strings_.get(Text::viewer_empty_folder));
            } else {
                status(Text::viewer_readonly);
                select_item();
            }
        } else if (op == "item") {
            auto popup = readings_.find(id);
            if (popup != readings_.end()) {
                if (data.uint_at("nid") == popup->second)
                    reading(data);
                readings_.erase(popup);
            } else if (id == item_request_ && data.uint_at("nid") == selected_nid_) {
                item_request_ = 0;
                preview_ = data;
                render(preview_);
                show_formatted();
            }
        }
    }
}
void Viewer::clear_formatted(bool release_renderer) {
    if (formatted_)
        formatted_->clear(release_renderer);
    if (body_)
        ShowWindow(body_, SW_SHOW);
}
void Viewer::show_formatted() {
    if (!formatted_ || !formatted_available_ || !active_ || !generation_ || !selected_nid_ ||
        preview_.kind != Json::Kind::kObject ||
        SendMessageW(GetDlgItem(window_, kViewerFormatted), BM_GETCHECK, 0, 0) != BST_CHECKED)
        return;
    formatted_->show(generation_, snapshot_, selected_nid_);
}
} // namespace openmailstudio::gui
