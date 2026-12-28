#pragma once
#include <functional>

#include "browse_host.h"
#include "localization.h"
#include "offline_preview.h"
#include "reading_window.h"
#include "search_input.h"

namespace openmailstudio::gui {
enum ViewerControl {
    kViewerOpen = 401,
    kViewerConvert,
    kViewerCloseMailbox,
    kViewerCancel,
    kViewerLanguage,
    kViewerTree,
    kViewerList,
    kViewerBody,
    kViewerAssociated,
    kViewerHeader,
    kViewerStatus,
    kViewerSearchLabel,
    kViewerSearchEdit,
    kViewerSearch,
    kViewerSearchClear,
    kViewerSearchScope,
    kViewerSearchBody,
    kViewerSearchHint,
    kViewerFormatted
};
class Viewer {
  public:
    explicit Viewer(std::function<void(const std::wstring&)> convert, Strings strings = Strings(),
                    std::wstring worker = {}, UINT test_dpi = 0);
    ~Viewer();
    bool create(HWND owner, const std::wstring& source = {});
    HWND window() const { return window_; }
    void open(const std::wstring& source);
    void language(Strings strings);
    bool layout_valid() const;
    PreviewState preview_state() const { return formatted_ ? formatted_->state() : PreviewState{}; }
    ReadingWindow* reading_window(HWND window) const;
    size_t reading_window_count() const { return reading_windows_.size(); }
    void capture_preview(IStream* stream, std::function<void(bool)> done) {
        if (formatted_)
            formatted_->capture(stream, std::move(done));
        else
            done(false);
    }

  private:
    static bool query_space(wchar_t c);
    static std::wstring date_text(uint64_t value);
    Strings strings_;
    BrowseHost host_;
    std::shared_ptr<PreviewEnvironmentGroup> preview_group_;
    std::unique_ptr<OfflinePreview> formatted_;
    std::function<void(const std::wstring&)> convert_;
    std::wstring worker_, source_;
    HWND window_ = nullptr, tree_ = nullptr, list_ = nullptr, body_ = nullptr, header_ = nullptr,
         status_ = nullptr, language_ = nullptr;
    HFONT font_ = nullptr;
    UINT dpi_ = 96, test_dpi_ = 0;
    int split_left_ = 220, split_right_ = 760, dragging_ = 0;
    uint64_t generation_ = 0, folders_request_ = 0, page_request_ = 0, item_request_ = 0,
             page_offset_ = 0;
    uint32_t folder_ = 0, selected_nid_ = 0;
    bool associated_ = false, restoring_ = false, active_ = false;
    bool retry_read_ = false, retry_page_ = false;
    bool formatted_available_ = false;
    std::string snapshot_;
    std::vector<Json> folders_;
    std::map<uint64_t, Json> pages_;
    struct Position {
        int selection = 0, top = 0;
    };
    std::map<std::pair<uint32_t, bool>, Position> positions_;
    std::map<uint64_t, uint32_t> readings_;
    std::vector<std::unique_ptr<ReadingWindow>> reading_windows_;
    Json preview_;
    SearchInputGate search_input_;
    bool search_view_ = false, search_running_ = false, search_canceled_ = false,
         search_failed_ = false;
    uint64_t search_token_ = 0, search_request_ = 0, search_scanned_ = 0, search_total_ = 0,
             search_matches_ = 0, search_incomplete_ = 0;
    browse::Request search_start_;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK search_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT message(UINT, WPARAM, LPARAM);
    int px(int n) const;
    void controls();
    void layout();
    void fonts();
    void updated();
    void select_folder(uint32_t nid);
    void select_item();
    void request_page(uint64_t offset);
    uint64_t send(std::string op, uint64_t nid = 0, uint64_t offset = 0);
    void cancel(uint64_t target);
    void close_mailbox();
    void build_tree();
    const Json* row(int index) const;
    std::wstring message_header(const Json& item) const;
    std::wstring message_body(const Json& item) const;
    std::wstring message_status(const Json& item) const;
    void render(const Json& item);
    void text_status(const Json& item);
    void reading(const Json& item);
    std::wstring state_text(const std::string& state) const;
    void status(Text key);
    void pick();
    void begin_search();
    void clear_search(bool restore = true);
    void pump_search();
    void search_status();
    void clear_formatted(bool release_renderer = false);
    void show_formatted();
};
} // namespace openmailstudio::gui
