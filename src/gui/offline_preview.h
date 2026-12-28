#pragma once
#include <functional>
#include <memory>

#include "browse_protocol.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <windows.h>

struct ICoreWebView2ContextMenuRequestedEventArgs;
namespace openmailstudio::gui {
inline constexpr UINT kPreviewChanged = WM_APP + 22;
enum class PreviewPhase { idle, loading, shown, unavailable };
struct PreviewState {
    PreviewPhase phase = PreviewPhase::idle;
    uint64_t token = 0, documents = 0, images = 0, denied = 0;
    HRESULT error = S_OK;
    int navigation_error = 0;
    std::string failure;
    bool incomplete = false,external_images=false,simplified=false;
    bool html_encoding_fallback = false;
    bool wide_tables = false, fit_tables = true;
    std::wstring profile;
};
struct PreviewEnvironmentGroup;
struct PreviewPicture {
    std::string mime;
    std::vector<uint8_t> bytes;
};
struct PictureSet {
    std::vector<std::shared_ptr<const PreviewPicture>> files;
    size_t index = 0;
};
enum class PreviewSurface { classic, workspace };
// Optional experimental UI backend. The GUI receives bytes only through the browse worker;
// no format library, source handle, network client or file resource resolver belongs here.
class OfflinePreview {
  public:
    using Send = std::function<uint64_t(browse::Request)>;
    using CopyMenu = std::function<void(HWND, ICoreWebView2ContextMenuRequestedEventArgs*)>;
    void set_copy_menu(CopyMenu menu);
    static bool supported();
    static std::shared_ptr<PreviewEnvironmentGroup> environment_group();
    static bool awaiting_exit();
    static void retire_exit_watches();
    OfflinePreview(HWND parent, Send send, std::shared_ptr<PreviewEnvironmentGroup> group = {},
                   PreviewSurface surface = PreviewSurface::classic);
    ~OfflinePreview();
    void show(uint64_t generation, std::string snapshot, uint32_t nid);
    void clear(bool release_renderer = true);
    // Called only after the old worker stops; discard its IDs and rotate the environment group.
    void reset(std::shared_ptr<PreviewEnvironmentGroup> group = {});
    void retire(); // Detach a closed window, but drain pending tokens through the live worker.
    bool settled() const;
    void bounds(RECT bounds);
    void highlight(std::vector<std::string> terms);
    void fit_tables(bool enabled);
    bool focus();
    void capture(IStream* stream, std::function<void(bool)> done);
    void pump(); // Nonblocking retries when the shared worker queue is full.
    bool receive(const Json& reply);
    PreviewState state() const;
    PictureSet takePictures();

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace openmailstudio::gui
