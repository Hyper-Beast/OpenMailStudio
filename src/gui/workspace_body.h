#pragma once
#include "offline_preview.h"
#include <algorithm>
#include <shlwapi.h>
#include <wrl/client.h>

namespace openmailstudio::gui::ws {
// A sibling HWND keeps the untrusted email renderer out of the application WebView
// (separate environment/profile, no JS, web messages or host objects).
class WorkspaceBody {
  public:
    void initialize(HWND owner, OfflinePreview::Send send, std::shared_ptr<PreviewEnvironmentGroup> group,
                    OfflinePreview::CopyMenu menu) {
        owner_ = owner;
        WNDCLASSW wc{};
        wc.lpszClassName = L"OpenMailStudioWorkspaceBody";
        wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            if (m==WM_NCCREATE)
                SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(
                    reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
            auto self=reinterpret_cast<WorkspaceBody*>(GetWindowLongPtrW(h,GWLP_USERDATA));
            if (self && (m==frame_ready || m==WM_TIMER)) {
                self->finishFrame(w,m==frame_ready && l!=0);
                return 0;
            }
            if (m == kPreviewChanged) {
                PostMessageW(GetParent(h), m, 0, 0);
                return 0;
            }
            return DefWindowProcW(h,m,w,l);
        };
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        panel_ = CreateWindowExW(0,wc.lpszClassName,nullptr,WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
                                 0,0,0,0,owner,nullptr,wc.hInstance,this);
        if (panel_) reader_ = std::make_unique<OfflinePreview>(panel_,std::move(send),std::move(group),PreviewSurface::workspace);
        if (reader_) reader_->set_copy_menu(std::move(menu));
    }
    void select(uint32_t nid) {
        cancelFrame();
        hide();
        if (reader_ && started_)
            reader_->clear(false);
        selected_ = nid;
        started_ = false;
        lastPhase_.clear();
        rect_ = {};
        terms_.clear();
    }
    void retire() {
        cancelFrame(); hide(); selected_=0; started_=false;
        if (reader_) reader_->retire();
    }
    bool settled() const {return !reader_ || reader_->settled();}
    void reset(std::shared_ptr<PreviewEnvironmentGroup> group={}) {
        cancelFrame();
        warm_ = false;
        hide();
        selected_ = 0;
        started_ = false;
        rect_ = {};
        lastPhase_.clear();
        terms_.clear();
        if (reader_)
            reader_->reset(std::move(group)); // previous worker is stopped
    }
    bool receive(const Json& j) { return reader_ && reader_->receive(j); }
    void pump() {
        if (reader_)
            reader_->pump();
    }
    uint32_t selected() const { return selected_; }
    void highlight(std::vector<std::string> terms) {
        terms_ = std::move(terms);
        if (reader_ && started_)
            reader_->highlight(terms_);
    }
    bool externalImages() const { return reader_ && reader_->state().external_images; }
    void fitTables(bool enabled) {
        if (reader_ && started_)
            reader_->fit_tables(enabled);
    }
    std::string tableMode() const {
        if (!reader_ || !started_) return {};
        auto state = reader_->state();
        if (!state.wide_tables) return {};
        return state.fit_tables ? "fit" : "original";
    }
    bool htmlEncodingFallback() const { return reader_ && reader_->state().html_encoding_fallback; }
    void layout(RECT rect, uint64_t generation, const std::string& snapshot, RECT menu = {}) {
        rect_ = rect;
        menu_ = menu;
        if (!started_ && selected_ && !IsRectEmpty(&rect_)) {
            started_ = true;
            if (reader_) {
                reader_->show(generation, snapshot, selected_);
                reader_->highlight(terms_);
            }
        }
        position();
    }
    void setViewportTop(LONG top) {
        viewportTop_ = top;
        position();
    }
    LONG viewportTop() const { return viewportTop_; }
    void position() {
        if (!panel_) return;
        RECT client{},box{};
        GetClientRect(owner_,&client);
        // Body and menu coordinates are relative to the shell WebView.
        client.bottom -= viewportTop_;
        if (IsIconic(owner_) || !IntersectRect(&box,&client,&rect_)) {
            if (pendingFrame_) cancelFrame(); // A hidden tab need not produce a compositor frame.
            hide();return;
        }
        const auto w=box.right-box.left, h=box.bottom-box.top;
        const auto phase=reader_->state().phase;
        if (!started_ || frameFailed_ || phase==PreviewPhase::unavailable) {hide();return;}
        const bool present=phase==PreviewPhase::shown && warm_;
        if (!applyMenuClip(box)) { hide();return; }
        reader_->bounds({0,0,w,h});
        // Keep the native surface at its final size *and visible* under the opaque shell.
        // Raising it after composition avoids the cold first-show allocation on screen.
        SetWindowPos(panel_,present?HWND_TOP:HWND_BOTTOM,box.left,box.top+viewportTop_,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        if (phase==PreviewPhase::shown && !warm_ && !pendingFrame_) awaitFrame();
    }
    PictureSet takePictures() {
        return reader_ && started_ ? reader_->takePictures() : PictureSet{};
    }
    std::string changedPhase(bool force = false) {
        if (!started_ || !selected_) return {};
        std::string phase="unavailable";
        position();
        if (reader_ && !frameFailed_) {
            auto s=reader_->state();
            switch (s.phase) {
            case PreviewPhase::shown: phase=warm_?(s.incomplete?"partial":s.simplified?"simplified":"shown"):"loading"; break;
            case PreviewPhase::unavailable: warm_=false;break;
            default: phase="loading"; break;
            }
        }
        auto mode = tableMode();
        if (!force && phase==lastPhase_ && mode==lastTableMode_) return {};
        lastTableMode_ = std::move(mode);
        lastPhase_=phase;
        return phase;
    }
  private:
    LONG viewportTop_ = 0;
    std::string lastTableMode_;
    RECT menu_{}, clippedBox_{}, clippedMenu_{};
    bool applyMenuClip(const RECT& box) {
        RECT overlap{};
        if (!IntersectRect(&overlap,&box,&menu_)) {
            if (IsRectEmpty(&clippedMenu_)) return true;
            if (!SetWindowRgn(panel_,nullptr,TRUE)) return false;
            clippedMenu_={};
            return true;
        }
        if (EqualRect(&box,&clippedBox_) && EqualRect(&overlap,&clippedMenu_)) return true;
        HRGN visible=CreateRectRgn(0,0,box.right-box.left,box.bottom-box.top);
        HRGN cut=CreateRectRgn(overlap.left-box.left,overlap.top-box.top,
                               overlap.right-box.left,overlap.bottom-box.top);
        const bool applied=visible && cut && CombineRgn(visible,visible,cut,RGN_DIFF)!=ERROR &&
                           SetWindowRgn(panel_,visible,TRUE);
        if (cut) DeleteObject(cut);
        if (!applied) { if (visible) DeleteObject(visible);return false; }
        // Windows now owns visible. The body keeps its full layout and scroll position.
        clippedBox_=box;clippedMenu_=overlap;
        return true;
    }
    static constexpr UINT frame_ready=WM_APP+59;
    UINT_PTR frameSerial_=0, pendingFrame_=0;
    bool warm_=false, frameFailed_=false;
    void cancelFrame() {
        if (pendingFrame_) KillTimer(panel_,pendingFrame_);
        pendingFrame_=0;frameFailed_=false;
    }
    void finishFrame(UINT_PTR ticket,bool ok) {
        if (!ticket || ticket!=pendingFrame_) return;
        cancelFrame();warm_=ok;frameFailed_=!ok;
        PostMessageW(owner_,kPreviewChanged,0,0);
    }
    void awaitFrame() {
        const auto ticket=pendingFrame_=++frameSerial_;
        Microsoft::WRL::ComPtr<IStream> scratch;
        scratch.Attach(SHCreateMemStream(nullptr,0));
        if (!scratch || !SetTimer(panel_,ticket,5000,nullptr)) {finishFrame(ticket,false);return;}
        // NavigationCompleted precedes paint. CapturePreview requests an actual compositor
        // frame. Its in-memory stream is discarded on completion, never displayed or saved.
        reader_->capture(scratch.Get(),[panel=panel_,ticket](bool ok){
            PostMessageW(panel,frame_ready,ticket,ok);
        });
    }
    void hide() {if (panel_ && IsWindow(panel_)) ShowWindow(panel_,SW_HIDE);}
    HWND owner_{},panel_{};
    RECT rect_{};
    uint32_t selected_=0;
    bool started_=false;
    std::string lastPhase_;
    std::vector<std::string> terms_;
    std::unique_ptr<OfflinePreview> reader_;
};
}
