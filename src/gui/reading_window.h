#pragma once

#include "localization.h"
#include "offline_preview.h"

namespace openmailstudio::gui {
// One immutable message identity per window. Retired windows stay owned by Viewer until
// their pending render result/token has drained, independently of their destroyed HWND.
class ReadingWindow {
  public:
    ReadingWindow(Strings strings, Json item, uint64_t generation, std::string snapshot,
                  OfflinePreview::Send send, bool formatted_available, UINT dpi,
                  std::shared_ptr<PreviewEnvironmentGroup> group);
    ~ReadingWindow();
    bool create(HWND owner, const std::wstring& header, const std::wstring& body,
                const std::wstring& text_status);
    HWND window() const { return window_; }
    const Json& item() const { return item_; }
    void language(Strings strings, const std::wstring& header, const std::wstring& body,
                  const std::wstring& text_status);
    void close();
    void reset();
    bool receive(const Json& reply);
    void pump();
    bool retired() const;
    bool layout_valid() const;
    PreviewState preview_state() const;
    void capture(IStream* stream, std::function<void(bool)> done);

  private:
    Strings strings_;
    Json item_;
    uint64_t generation_;
    std::string snapshot_;
    std::wstring text_status_;
    OfflinePreview::Send send_;
    bool formatted_available_;
    UINT dpi_;
    HWND window_ = nullptr, header_ = nullptr, body_ = nullptr, status_ = nullptr;
    HFONT font_ = nullptr;
    std::unique_ptr<OfflinePreview> formatted_;
    std::shared_ptr<PreviewEnvironmentGroup> group_;
    int px(int value) const;
    void fonts();
    void layout();
    void changed();
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK pane_proc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT message(UINT, WPARAM, LPARAM);
};
} // namespace openmailstudio::gui
