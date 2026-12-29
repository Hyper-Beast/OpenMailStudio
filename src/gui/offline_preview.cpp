#include "offline_preview.h"

#ifdef OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <algorithm>
#include <deque>
#include <shlwapi.h>
#include <vector>
#include <wrl.h>

#include "preview_profile.h"
#include "webview_folder.h"
#include "preview_image_budget.h"
#include "preview_navigation.h"
#include "reader_context_menu.h"
#include "workspace_reader_style.h"
#include "workspace_light.h"
#include "workspace_search.h"
#include "workspace_tables.h"
#include "workspace_images.h"
#include <map>

namespace openmailstudio::gui {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace {
std::wstring owned_string(LPWSTR raw) {
    std::wstring value = raw ? raw : L"";
    CoTaskMemFree(raw);
    return value;
}
std::wstring wide(const std::string& ascii) {
    return {ascii.begin(), ascii.end()};
}
struct ExitWatch {
    ComPtr<ICoreWebView2Environment5> environment;
    std::shared_ptr<PreviewProfile> profile;
    EventRegistrationToken event{};
    UINT32 pid = 0;
    bool observing = false;
    void detach() {
        observing = false;
        auto env = std::move(environment);
        if (env) env->remove_BrowserProcessExited(event);
    }
};
// WebView2 events and shutdown both run on the creating STA. A watch owns
// the private profile until the event, even after its last reader is closed.
// Initialize on first use so unrelated system threads never construct a
// preview container or retain its debug allocator state during shutdown.
std::vector<std::shared_ptr<ExitWatch>>& pending_exits() {
    thread_local std::vector<std::shared_ptr<ExitWatch>> watches;
    return watches;
}
struct SharedEnvironment {
    ComPtr<ICoreWebView2Environment> environment;
    std::shared_ptr<ExitWatch> watch;
    bool starting = true;
    HRESULT result = E_PENDING;
    std::vector<std::function<void(HRESULT)>> waiters;
    void complete(HRESULT hr, ICoreWebView2Environment* created = nullptr) {
        if (!starting)
            return;
        result = SUCCEEDED(hr) && !created ? E_FAIL : hr;
        environment = created;
        starting = false;
        auto callbacks = std::move(waiters);
        for (const auto& callback : callbacks)
            callback(result);
    }
};
} // namespace
struct PreviewEnvironmentGroup {
    std::weak_ptr<SharedEnvironment> current;
    std::shared_ptr<PreviewImagePool> images = std::make_shared<PreviewImagePool>();
};
struct OfflinePreview::Impl : std::enable_shared_from_this<Impl> {
    struct Transfer {
        std::string url, mime;
        uint64_t request = 0, total = 0;
        bool has_total = false;
        std::vector<uint8_t> bytes;
        ComPtr<ICoreWebView2WebResourceRequestedEventArgs> args;
        ComPtr<ICoreWebView2Deferral> deferral;
        void complete() {
            if (deferral)
                deferral->Complete();
            deferral.Reset();
            args.Reset();
        }
        ~Transfer() { complete(); }
    };
    HWND parent;
    Send send;
    CopyMenu copyMenu;
    RECT rect{};
    PreviewState status;
    browse::Request identity;
    std::deque<browse::Request> closes;
    std::vector<std::shared_ptr<Transfer>> transfers;
    uint64_t serial = 0, render_request = 0, render_serial = 0, renderer_serial = 0,
             navigation_id = 0, navigation_token = 0;
    bool wanted = false, starting = false, ready = false, permit_navigation = false, dead = false;
    const bool workspace;
    std::string document_url;
    std::vector<std::string> search_terms;
    uint64_t table_request = 0;
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    std::shared_ptr<ExitWatch> watch;
    std::shared_ptr<PreviewEnvironmentGroup> group;
    std::shared_ptr<SharedEnvironment> shared_environment;
    PreviewImageBudget image_budget;
    std::map<std::wstring, std::shared_ptr<const PreviewPicture>> pictures;
    std::vector<std::wstring> order;
    PictureSet pendingPictures;
    void clearPictures() {
        pictures.clear();
        order.clear();
        pendingPictures = {};
    }
    Impl(HWND window, Send transport, std::shared_ptr<PreviewEnvironmentGroup> environment_group,
         PreviewSurface surface)
        : parent(window), send(std::move(transport)), workspace(surface==PreviewSurface::workspace),
          group(std::move(environment_group)) {
        if (!group)
            group = std::make_shared<PreviewEnvironmentGroup>();
        image_budget.bind(group->images);
    }
    void notify(PreviewPhase phase) {
        status.phase = phase;
        if (!dead && IsWindow(parent))
            PostMessageW(parent, kPreviewChanged, 0, 0);
    }
    void queue_close(uint64_t token) {
        if (!token)
            return;
        auto request = identity;
        request.op = "render_close";
        request.token = token;
        closes.push_back(std::move(request));
    }
    void stop_renderer() {
        ++renderer_serial;
        starting = ready = permit_navigation = false;
        for (auto& transfer : transfers)
            transfer->complete();
        transfers.clear();
        if (controller)
            controller->Close();
        view.Reset();
        controller.Reset();
        environment.Reset();
        // ExitWatch survives through Environment5's event and owns its newly created profile.
        // On a failed initialization/abrupt host exit it deliberately leaves residual files.
        watch.reset();
        shared_environment.reset();
    }
    void clear(bool close_renderer = true) {
        ++serial;
        clearPictures();
        image_budget.clear();
        wanted = false;
        queue_close(status.token);
        status.token = 0;
        document_url.clear();
        ++table_request;
        status.wide_tables = false;
        status.fit_tables = true;
        search_terms.clear();
        navigation_id = navigation_token = 0;
        if (close_renderer)
            stop_renderer();
        else {
            for (auto& transfer : transfers)
                transfer->complete();
            transfers.clear();
            if (view) {
                view->Stop();
                // Replace the old document even when the next item is plain text.
                // Reusing the controller must not retain the hidden mail DOM/bitmaps.
                view->Navigate(L"about:blank");
            }
            if (controller)
                controller->put_IsVisible(FALSE);
        }
        notify(PreviewPhase::idle);
    }
    void fail() {
        wanted = false;
        queue_close(status.token);
        status.token = 0;
        stop_renderer();
        image_budget.clear();
        clearPictures();
        notify(PreviewPhase::unavailable);
    }
    bool check(HRESULT hr) {
        if (SUCCEEDED(hr))
            return true;
        status.error = hr;
        fail();
        return false;
    }
    bool observe_exit() {
        UINT32 pid = 0;
        if (!check(view->get_BrowserProcessId(&pid)))
            return false;
        if (watch->pid)
            return check(watch->observing && pid == watch->pid ? S_OK : E_FAIL);
        watch->pid = pid;
        if (!watch->profile->bind_browser(pid) || !check(environment.As(&watch->environment)))
            return false;
        auto exit = watch;
        auto result = exit->environment->add_BrowserProcessExited(
            Callback<ICoreWebView2BrowserProcessExitedEventHandler>(
                [weak = std::weak_ptr(exit)](
                    auto*, ICoreWebView2BrowserProcessExitedEventArgs* args) -> HRESULT {
                    auto ended = weak.lock();
                    if (!ended || !ended->observing)
                        return S_OK;
                    UINT32 pid = 0;
                    if (FAILED(args->get_BrowserProcessId(&pid)) || pid != ended->pid)
                        return E_FAIL;
                    // The event covers the entire browser process collection, not just its PID.
                    ended->detach();
                    std::erase(pending_exits(), ended);
                    ended->profile->cleanup();
                    return S_OK;
                })
                .Get(),
            &exit->event);
        if (SUCCEEDED(result)) {
            exit->observing = true;
            pending_exits().push_back(exit);
        }
        return check(result);
    }
    bool configure() {
        ComPtr<ICoreWebView2Settings> settings;
        if (!check(view->get_Settings(&settings)) || !check(settings->put_IsScriptEnabled(FALSE)) ||
            !check(settings->put_IsWebMessageEnabled(FALSE)) ||
            !check(settings->put_AreHostObjectsAllowed(FALSE)) ||
            !check(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
            !check(settings->put_AreDefaultContextMenusEnabled(FALSE)) ||
            !check(settings->put_AreDevToolsEnabled(FALSE)) ||
            !check(settings->put_IsStatusBarEnabled(FALSE)) ||
            !check(settings->put_IsBuiltInErrorPageEnabled(FALSE)))
            return false;
        ComPtr<ICoreWebView2Settings3> settings3;
        if (workspace && (!check(workspace_light(view.Get(),controller.Get())) ||
                          !check(enable_reader_copy_menu(view.Get(),settings.Get(),parent,copyMenu)))) return false;
        ComPtr<ICoreWebView2Settings4> settings4;
        ComPtr<ICoreWebView2_22> filtered;
        if (!check(settings.As(&settings3)) || !check(settings.As(&settings4)) ||
            !check(settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE)) ||
            !check(settings4->put_IsGeneralAutofillEnabled(FALSE)) ||
            !check(settings4->put_IsPasswordAutosaveEnabled(FALSE)) || !check(view.As(&filtered)) ||
            !check(filtered->AddWebResourceRequestedFilterWithRequestSourceKinds(
                L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
                COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)))
            return false;
        auto weak = weak_from_this();
        auto epoch = renderer_serial;
        EventRegistrationToken event{};
        if (!check(controller->add_AcceleratorKeyPressed(
                Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                    [weak, epoch](auto*,
                                  ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                        UINT key = 0;
                        COREWEBVIEW2_KEY_EVENT_KIND kind;
                        if (FAILED(args->get_VirtualKey(&key)) ||
                            FAILED(args->get_KeyEventKind(&kind)))
                            return E_FAIL;
                        if (key == VK_F6 && (kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN ||
                                             kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)) {
                            if (auto self = weak.lock();
                                self && !self->dead && epoch == self->renderer_serial)
                                PostMessageW(self->parent, WM_KEYDOWN, VK_F6, 0);
                            return args->put_Handled(TRUE);
                        }
                        return S_OK;
                    })
                    .Get(),
                &event)))
            return false;
        if (!check(view->add_WebResourceRequested(
                Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                    [weak, epoch](auto*,
                                  ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                        auto self = weak.lock();
                        if (!self || self->dead || epoch != self->renderer_serial)
                            return E_ABORT;
                        return self->resource(args);
                    })
                    .Get(),
                &event)))
            return false;
        auto navigation = Callback<ICoreWebView2NavigationStartingEventHandler>(
            [weak, epoch](auto*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                auto self = weak.lock();
                LPWSTR raw = nullptr;
                bool permit = false;
                if (SUCCEEDED(args->get_Uri(&raw))) {
                    auto uri = owned_string(raw);
                    if (self && !self->dead && epoch == self->renderer_serial)
                        permit = allow_preview_navigation(
                            uri, wide(self->document_url), !self->wanted && !self->status.token,
                            self->permit_navigation);
                    BOOL user = FALSE;
                    if (!permit && self && !self->dead && epoch == self->renderer_serial &&
                        SUCCEEDED(args->get_IsUserInitiated(&user)) && user)
                        self->pictureClick(uri);
                }
                if (permit) {
                    args->get_NavigationId(&self->navigation_id);
                    self->navigation_token = self->status.token;
                }
                return args->put_Cancel(!permit);
            });
        if (!check(view->add_NavigationStarting(navigation.Get(), &event)) ||
            !check(view->add_FrameNavigationStarting(
                Callback<ICoreWebView2NavigationStartingEventHandler>(
                    [](auto*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                        return args->put_Cancel(TRUE);
                    })
                    .Get(),
                &event)) ||
            !check(view->add_NewWindowRequested(
                Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                    [](auto*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                        return args->put_Handled(TRUE);
                    })
                    .Get(),
                &event)) ||
            !check(view->add_PermissionRequested(
                Callback<ICoreWebView2PermissionRequestedEventHandler>(
                    [](auto*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
                        return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                    })
                    .Get(),
                &event)))
            return false;
        ComPtr<ICoreWebView2_4> view4;
        if (!check(view.As(&view4)) ||
            !check(view4->add_DownloadStarting(
                Callback<ICoreWebView2DownloadStartingEventHandler>(
                    [](auto*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                        return args->put_Cancel(TRUE);
                    })
                    .Get(),
                &event)) ||
            !check(view->add_ProcessFailed(
                Callback<ICoreWebView2ProcessFailedEventHandler>([weak, epoch](auto*,
                                                                               auto*) -> HRESULT {
                    if (auto self = weak.lock(); self && epoch == self->renderer_serial)
                        self->fail();
                    return S_OK;
                }).Get(),
                &event)) ||
            !check(view->add_NavigationCompleted(
                Callback<ICoreWebView2NavigationCompletedEventHandler>(
                    [weak, epoch](auto*,
                                  ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                        if (auto self = weak.lock();
                            self && epoch == self->renderer_serial && self->wanted) {
                            UINT64 id = 0;
                            if (FAILED(args->get_NavigationId(&id)) || id != self->navigation_id ||
                                self->navigation_token != self->status.token)
                                return S_OK;
                            BOOL success = FALSE;
                            if (SUCCEEDED(args->get_IsSuccess(&success)) && success &&
                                self->check(self->controller->put_IsVisible(TRUE))) {
                                self->notify(PreviewPhase::shown);
                                self->preparePictures();
                                self->size_tables();
                                self->highlight();
                            } else {
                                COREWEBVIEW2_WEB_ERROR_STATUS error;
                                if (SUCCEEDED(args->get_WebErrorStatus(&error)))
                                    self->status.navigation_error = static_cast<int>(error);
                                self->fail();
                            }
                        }
                        return S_OK;
                    })
                    .Get(),
                &event)))
            return false;
        return check(controller->put_Bounds(rect));
    }
    void preparePictures() {
        if (!workspace || pictures.empty())
            return;
        auto base = "https://mail.invalid/" + std::to_string(status.token) + "/";
        auto script = std::string("(") + workspace_images_script + ")(" +
                      browse::encode(browse::string(document_url)) + "," +
                      browse::encode(browse::string(base)) + ")";
        view->ExecuteScript(wide(script).c_str(), Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [weak = weak_from_this(), token = status.token](HRESULT hr, LPCWSTR raw) -> HRESULT {
                auto self = weak.lock();
                if (!self || self->dead || self->status.token != token || FAILED(hr) || !raw)
                    return S_OK;
                std::wstring_view list(raw);
                if (list.size() < 3 || list.size() > 301 || list.front() != '"' || list.back() != '"')
                    return S_OK;
                list = list.substr(1, list.size() - 2);
                self->order.clear();
                while (!list.empty()) {
                    auto end = list.find(L',');
                    std::wstring id(list.substr(0, end));
                    if (self->pictures.count(id))
                        self->order.push_back(id);
                    if (end == list.npos)
                        break;
                    list.remove_prefix(end + 1);
                }
                return S_OK;
            }).Get());
    }
    void pictureClick(const std::wstring& uri) {
        if (!workspace || !wanted || status.phase != PreviewPhase::shown || order.empty())
            return;
        auto prefix = L"https://mail.invalid/" + std::to_wstring(status.token) + L"/view/";
        if (!uri.starts_with(prefix))
            return;
        auto found = std::find(order.begin(), order.end(), uri.substr(prefix.size()));
        if (found == order.end())
            return;
        pendingPictures = {};
        for (const auto& id : order)
            pendingPictures.files.push_back(pictures.at(id));
        pendingPictures.index = found - order.begin();
        notify(status.phase);
    }
    void size_tables() {
        if (!workspace || !view || status.phase != PreviewPhase::shown || !wanted)
            return;
        const auto request = ++table_request;
        const auto script = "(" + std::string(workspace_tables_script) + ")(" +
                            (status.fit_tables ? "true," : "false,") +
                            browse::encode(browse::string(document_url)) + ");";
        view->ExecuteScript(
            wide(script).c_str(),
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [weak = weak_from_this(), request](HRESULT hr, LPCWSTR value) -> HRESULT {
                    if (auto self = weak.lock(); self && self->table_request == request &&
                        self->status.phase == PreviewPhase::shown && SUCCEEDED(hr) && value) {
                        const bool found = std::wstring_view(value) == L"true";
                        if (self->status.wide_tables != found) {
                            self->status.wide_tables = found;
                            self->notify(PreviewPhase::shown);
                        }
                    }
                    return S_OK;
                }).Get());
    }
    void highlight() {
        if (!workspace || !view || status.phase != PreviewPhase::shown || !wanted)
            return;
        auto terms = browse::array();
        for (const auto& term : search_terms)
            terms.array.push_back(browse::string(term));
        // Serialize data as JSON; never interpolate a query into executable source.
        auto script = "(" + std::string(workspace_search_script) + ")(" + browse::encode(terms) +
                      "," + browse::encode(browse::string(document_url)) + ");";
        auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, script.data(),
                                        static_cast<int>(script.size()), nullptr, 0);
        if (!size)
            return;
        std::wstring source(size, L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, script.data(),
                                 static_cast<int>(script.size()), source.data(), size))
            return;
        view->ExecuteScript(source.c_str(), nullptr);
    }
    HRESULT resource(ICoreWebView2WebResourceRequestedEventArgs* args) {
        // Install denial synchronously before asking the worker for any bytes. No error path
        // can fall back to Chromium's network or local-file resolver.
        ComPtr<ICoreWebView2WebResourceResponse> response;
        if (!check(environment->CreateWebResourceResponse(nullptr, 403, L"Blocked",
                                                          L"Cache-Control: no-store", &response)) ||
            !check(args->put_Response(response.Get())))
            return E_FAIL;
        ComPtr<ICoreWebView2WebResourceRequest> request;
        LPWSTR raw = nullptr;
        COREWEBVIEW2_WEB_RESOURCE_CONTEXT context;
        if (!check(args->get_Request(&request)) || !check(request->get_Uri(&raw)))
            return E_FAIL;
        auto uri = owned_string(raw);
        if (!check(request->get_Method(&raw)))
            return E_FAIL;
        auto method = owned_string(raw);
        if (!check(args->get_ResourceContext(&context)))
            return E_FAIL;
        std::string url;
        if (std::all_of(uri.begin(), uri.end(), [](wchar_t c) { return c <= 127; }))
            for (auto c : uri)
                url += static_cast<char>(c);
        auto prefix = "https://mail.invalid/" + std::to_string(status.token) + "/image/";
        auto tail = url.size() > prefix.size() ? url.substr(prefix.size()) : std::string();
        bool image =
            context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE && url.rfind(prefix, 0) == 0 &&
            !tail.empty() && tail.size() <= 2 &&
            std::all_of(tail.begin(), tail.end(), [](char c) { return c >= '0' && c <= '9'; });
        bool document =
            context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT && url == document_url;
        if (!wanted || !status.token || method != L"GET" || (!document && !image)) {
            // A blocked cursor, favicon or unrelated URL is not a failed inline picture.
            ++status.denied;
            return S_OK;
        }
        // The HTML preparer emits at most 64 image URLs. Defer bursts rather than rejecting
        // valid images just because the first few are still arriving from the worker.
        if (transfers.size()>=65) {
            ++status.denied;
            if (image) {status.incomplete=true;notify(status.phase);}
            return S_OK;
        }
        auto transfer = std::make_shared<Transfer>();
        transfer->url = std::move(url);
        transfer->args = args;
        if (!check(args->GetDeferral(&transfer->deferral)))
            return E_FAIL;
        transfers.push_back(std::move(transfer));
        pump();
        return S_OK;
    }
    void start_renderer() {
        if (ready) {
            navigate();
            return;
        }
        if (starting || !wanted || !status.token)
            return;
        starting = true;
        auto epoch = ++renderer_serial;
        auto lease = group->current.lock();
        bool create = !lease;
        if (create) {
            std::wstring temp(32768, L'\0');
            DWORD length = GetTempPathW(static_cast<DWORD>(temp.size()), temp.data());
            auto profile =
                length && length < temp.size() ? PreviewProfile::create(temp.c_str()) : nullptr;
            if (!profile) {
                fail();
                return;
            }
            lease = std::make_shared<SharedEnvironment>();
            lease->watch = std::make_shared<ExitWatch>();
            lease->watch->profile = std::move(profile);
            group->current = lease;
        }
        shared_environment = lease;
        watch = lease->watch;
        status.profile = watch->profile->path();
        auto weak = weak_from_this();
        auto joined = [weak, epoch](HRESULT result) {
            auto self = weak.lock();
            if (!self || self->dead || epoch != self->renderer_serial)
                return;
            if (!self->check(result))
                return;
            self->environment = self->shared_environment->environment;
            ComPtr<ICoreWebView2Environment10> env10;
            ComPtr<ICoreWebView2ControllerOptions> controller_options;
            if (!self->check(self->environment.As(&env10)) ||
                !self->check(env10->CreateCoreWebView2ControllerOptions(&controller_options)) ||
                !self->check(controller_options->put_IsInPrivateModeEnabled(TRUE)))
                return;
            // Use a white surface from creation, including the first compositor frame.
            // Older runtimes still receive the controller color during configure().
            ComPtr<ICoreWebView2ControllerOptions3> colors;
            if (self->workspace && SUCCEEDED(controller_options.As(&colors)))
                colors->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{255,255,255,255});
            self->check(env10->CreateCoreWebView2ControllerWithOptions(
                self->parent, controller_options.Get(),
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [self, epoch](HRESULT result, ICoreWebView2Controller* created) -> HRESULT {
                        if (self->dead || epoch != self->renderer_serial) {
                            if (created)
                                created->Close();
                            return S_OK;
                        }
                        if (!self->check(result) || !created) {
                            self->fail();
                            return S_OK;
                        }
                        self->controller = created;
                        if (!self->check(created->put_IsVisible(FALSE)) ||
                            !self->check(created->get_CoreWebView2(&self->view)) ||
                            !self->observe_exit() || !self->configure()) {
                            self->fail();
                            return S_OK;
                        }
                        self->starting = false;
                        self->ready = true;
                        self->navigate();
                        return S_OK;
                    })
                    .Get()));
        };
        if (!lease->starting) {
            joined(lease->result);
            return;
        }
        lease->waiters.push_back(std::move(joined));
        if (!create)
            return;
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        std::wstring arguments = L"--disable-background-networking --disable-component-update "
                                 L"--disable-domain-reliability --disable-sync --no-first-run "
                                 L"--host-resolver-rules=\"MAP * ~NOTFOUND\"";
        // Grayscale glyph coverage avoids colored LCD edges on black quoted headers.
        // Keep the original fonts and ink colors, including intentionally colored text.
        if (workspace)
            arguments += L" --disable-lcd-text";
        const HRESULT configured = options ? options->put_AdditionalBrowserArguments(arguments.c_str())
                                           : E_OUTOFMEMORY;
        if (FAILED(configured)) {
            lease->complete(configured);
            return;
        }
        auto result = CreateCoreWebView2EnvironmentWithOptions(
            webview::browser_folder(), status.profile.c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [lease](HRESULT result, ICoreWebView2Environment* created) -> HRESULT {
                    lease->complete(result, created);
                    return S_OK;
                })
                .Get());
        if (FAILED(result))
            lease->complete(result);
    }
    void navigate() {
        if (!ready || !wanted || !status.token)
            return;
        permit_navigation = true;
        check(view->Navigate(wide(document_url).c_str()));
    }
    void pump() {
        if (dead)
            return;
        while (!closes.empty()) {
            if (!send(closes.front()))
                return;
            closes.pop_front();
        }
        if (wanted && !status.token && !render_request) {
            auto request = identity;
            request.op = "render";
            request.mark_links=workspace;
            request.rtf_fonts=workspace;
            request.allow_plain=workspace;
            render_request = send(std::move(request));
            render_serial = serial;
        }
        // Bound host accumulation to two resources at once; the worker's cache
        // has a shared byte ceiling rather than a per-window image count.
        for (size_t i=0;i<(std::min)(size_t{2},transfers.size());++i) {
            const auto& transfer=transfers[i];
            if (transfer->request)
                continue;
            auto request = identity;
            request.op = "render_resource";
            request.token = status.token;
            request.url = transfer->url;
            request.offset = transfer->bytes.size();
            request.count = browse::kRenderChunk;
            transfer->request = send(std::move(request));
        }
    }
    bool receive(const Json& reply) {
        auto id = reply.uint_at("id");
        if (!id || !*id)
            return false;
        const auto* data = reply.at("data");
        const bool hasData = data && data->kind == Json::Kind::kObject;
        const bool ok = hasData && reply.string_at("status") == "ok";
        auto replyFailure = [&]() {
            auto code = hasData ? data->string_at("code") : std::string{};
            return code.empty() ? std::string("browse.protocol") : code;
        };
        if (*id == render_request && render_request) {
            render_request = 0;
            if (ok && data->uint_at("token") == *id) {
                auto token = *id;
                if (!wanted || serial != render_serial || data->string_at("kind") != "html") {
                    queue_close(token);
                    if (wanted && serial == render_serial) {
                        status.failure = "renderer.unsupported_kind";
                        fail(); // RTF stays in the labeled text preview until its renderer is
                                // validated.
                    }
                } else {
                    status.token = token;
                    document_url = data->string_at("url");
                    status.external_images=browse::bool_at(*data,"external_images");
                    status.simplified=browse::bool_at(*data,"simplified");
                    status.html_encoding_fallback = browse::bool_at(*data, "html_encoding_fallback");
                    start_renderer();
                }
            } else if (wanted && serial == render_serial) {
                status.failure = replyFailure();
                fail();
            }
            pump();
            return true;
        }
        auto found = std::find_if(transfers.begin(), transfers.end(),
                                  [&](const auto& transfer) { return transfer->request == *id; });
        if (found == transfers.end())
            return false;
        auto transfer = *found;
        transfer->request = 0;
        bool valid = ok && data->uint_at("total").has_value() &&
                     data->uint_at("offset") == transfer->bytes.size() &&
                     data->string_at("url") == transfer->url;
        if (!valid)
            status.failure = replyFailure();
        if (valid) {
            auto total = *data->uint_at("total");
            auto mime = data->string_at("mime");
            const auto hex = data->string_at("hex");
            bool document = transfer->url == document_url;
            valid = total > transfer->bytes.size() &&
                    hex.size() == 2 * std::min<uint64_t>(browse::kRenderChunk,
                                                          total - transfer->bytes.size()) &&
                    std::all_of(hex.begin(), hex.end(), [](char c) {
                        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                    }) &&
                    total <= (document ? msg::viewer_limits::body_input
                                       : msg::viewer_limits::image_file) &&
                    (document ? mime == "text/html" : mime.rfind("image/", 0) == 0) &&
                    (!transfer->has_total || (total == transfer->total && mime == transfer->mime));
            if (!valid)
                status.failure = "browse.protocol";
            if (valid && !document && !image_budget.reserve(transfer->url, total)) {
                valid = false;
                status.failure = "preview.image_budget";
            }
            if (valid) {
                if (!transfer->has_total)
                    transfer->bytes.reserve(static_cast<size_t>(total));
                transfer->has_total = true;
                transfer->total = total;
                transfer->mime = mime;
                auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
                for (size_t n = 0; n < hex.size(); n += 2)
                    transfer->bytes.push_back(
                        static_cast<uint8_t>(digit(hex[n]) * 16 + digit(hex[n + 1])));
            }
        }
        if (!valid || transfer->bytes.size() == transfer->total) {
            if (valid && transfer->url != document_url) {
                const bool reader_gif = workspace && transfer->mime == "image/gif";
                auto failure = reader_gif
                                   ? image_budget.validate_reader(transfer->url, transfer->bytes)
                                   : image_budget.validate(transfer->url, transfer->bytes);
                if (reader_gif && transfer->bytes.size() < transfer->total)
                    status.incomplete = true;
                if (!failure.empty()) {
                    valid = false;
                    status.failure = std::move(failure);
                }
            }
            if (valid) {
                auto headers = L"Content-Type: " + wide(transfer->mime) +
                               (transfer->url == document_url ? L"; charset=utf-8" : L"") +
                               L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                               L"Referrer-Policy: no-referrer\r\nX-DNS-Prefetch-Control: off";
                if (transfer->url == document_url)
                    headers +=
                        L"\r\nContent-Security-Policy: default-src 'none'; script-src 'none'; "
                        L"connect-src 'none'; img-src https://mail.invalid; style-src "
                        L"'unsafe-inline'; "
                        L"font-src 'none'; frame-src 'none'; object-src 'none'; base-uri 'none'; "
                        L"form-action 'none'; sandbox allow-same-origin";
                ComPtr<IStream> stream;
                if (workspace && transfer->url == document_url)
                    style_reader_copy(transfer->bytes);
                stream.Attach(SHCreateMemStream(transfer->bytes.data(),
                                                static_cast<UINT>(transfer->bytes.size())));
                ComPtr<ICoreWebView2WebResourceResponse> response;
                HRESULT result = stream ? environment->CreateWebResourceResponse(
                                              stream.Get(), 200, L"OK", headers.c_str(), &response)
                                        : E_OUTOFMEMORY;
                if (SUCCEEDED(result))
                    result = transfer->args->put_Response(response.Get());
                valid = SUCCEEDED(result);
                if (valid && workspace && transfer->url != document_url &&
                    (transfer->mime == "image/png" || transfer->mime == "image/jpeg" ||
                     transfer->mime == "image/gif" || transfer->mime == "image/bmp")) {
                    auto key = wide(transfer->url.substr(transfer->url.rfind('/') + 1));
                    pictures.emplace(key, std::make_shared<PreviewPicture>(
                        PreviewPicture{transfer->mime, std::move(transfer->bytes)}));
                }
                if (!valid) {
                    status.error = result;
                    status.failure = "resource.response";
                }
            }
            bool document = transfer->url == document_url;
            transfers.erase(found);
            transfer->complete();
            if (valid) {
                if (document)
                    ++status.documents;
                else
                    ++status.images;
            } else {
                ++status.denied;
                if (document)
                    fail();
                else {
                    status.incomplete = true;
                    notify(status.phase);
                }
            }
        }
        pump();
        return true;
    }
};
bool OfflinePreview::supported() {
#ifdef OPENMAILSTUDIO_CLASSIC_HTML_PREVIEW
    return true;
#else
    return false; // Workspace rendering does not opt the classic viewer into HTML.
#endif
}
bool OfflinePreview::awaiting_exit() {
    return !pending_exits().empty();
}
void OfflinePreview::retire_exit_watches() {
    auto watches = std::exchange(pending_exits(), {});
    for (auto& watch : watches) {
        watch->detach();
        watch->profile->cleanup(); // The profile itself refuses cleanup while the PID lives.
    }
}
std::shared_ptr<PreviewEnvironmentGroup> OfflinePreview::environment_group() {
    return std::make_shared<PreviewEnvironmentGroup>();
}
OfflinePreview::OfflinePreview(HWND parent, Send send,
                               std::shared_ptr<PreviewEnvironmentGroup> group, PreviewSurface surface)
    : impl_(std::make_shared<Impl>(parent, std::move(send), std::move(group),surface)) {}
OfflinePreview::~OfflinePreview() {
    impl_->clear();
    impl_->pump();
    impl_->dead = true;
    impl_->send = {};
}
void OfflinePreview::set_copy_menu(CopyMenu menu) {
    impl_->copyMenu = std::move(menu);
}
void OfflinePreview::show(uint64_t generation, std::string snapshot, uint32_t nid) {
    impl_->clear(false);
    impl_->identity = {};
    impl_->identity.generation = generation;
    impl_->identity.snapshot = std::move(snapshot);
    impl_->identity.nid = nid;
    impl_->status.denied = 0;
    impl_->status.incomplete = false;
    impl_->status.external_images = false;
    impl_->status.simplified = false;
    impl_->status.html_encoding_fallback = false;
    impl_->status.error = S_OK;
    impl_->status.navigation_error = 0;
    impl_->status.failure.clear();
    impl_->wanted = true;
    impl_->notify(PreviewPhase::loading);
    impl_->pump();
}
void OfflinePreview::clear(bool release_renderer) {
    impl_->clear(release_renderer);
    impl_->pump();
}
void OfflinePreview::reset(std::shared_ptr<PreviewEnvironmentGroup> group) {
    impl_->clear();
    impl_->render_request = 0;
    impl_->closes.clear();
    impl_->identity = {};
    impl_->group = group ? std::move(group) : environment_group();
    impl_->image_budget.bind(impl_->group->images);
}
void OfflinePreview::retire() {
    impl_->parent = nullptr;
    impl_->clear();
    impl_->pump();
}
bool OfflinePreview::settled() const {
    return !impl_->wanted && !impl_->render_request && !impl_->status.token &&
           impl_->closes.empty() && impl_->transfers.empty();
}
void OfflinePreview::bounds(RECT bounds) {
    const bool resized = !EqualRect(&impl_->rect, &bounds);
    impl_->rect = bounds;
    if (impl_->controller)
        impl_->check(impl_->controller->put_Bounds(bounds));
    if (resized)
        impl_->size_tables();
}
void OfflinePreview::fit_tables(bool enabled) {
    if (impl_->status.fit_tables != enabled && impl_->status.wide_tables) {
        impl_->status.fit_tables = enabled;
        impl_->size_tables();
    }
}
void OfflinePreview::highlight(std::vector<std::string> terms) {
    impl_->search_terms = std::move(terms);
    impl_->highlight();
}
void OfflinePreview::pump() {
    impl_->pump();
}
bool OfflinePreview::focus() {
    return impl_->status.phase == PreviewPhase::shown && impl_->controller &&
           impl_->check(impl_->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC));
}
bool OfflinePreview::receive(const Json& reply) {
    auto result = impl_->receive(reply);
    if (impl_->status.phase == PreviewPhase::shown && impl_->controller)
        impl_->check(impl_->controller->put_IsVisible(TRUE));
    return result;
}
void OfflinePreview::capture(IStream* stream, std::function<void(bool)> done) {
    if (!stream || !impl_->view || impl_->status.phase != PreviewPhase::shown) {
        done(false);
        return;
    }
    auto completion = std::make_shared<std::function<void(bool)>>(std::move(done));
    ComPtr<IStream> output = stream;
    auto hr = impl_->view->CapturePreview(
        COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream,
        Callback<ICoreWebView2CapturePreviewCompletedHandler>([completion,
                                                               output](HRESULT result) -> HRESULT {
            (*completion)(SUCCEEDED(result));
            return S_OK;
        }).Get());
    if (FAILED(hr))
        (*completion)(false);
}
PictureSet OfflinePreview::takePictures() {
    return std::exchange(impl_->pendingPictures, PictureSet{});
}
PreviewState OfflinePreview::state() const {
    return impl_->status;
}
} // namespace openmailstudio::gui
#else
namespace openmailstudio::gui {
struct OfflinePreview::Impl {};
bool OfflinePreview::supported() {
    return false;
}
bool OfflinePreview::awaiting_exit() { return false; }
void OfflinePreview::retire_exit_watches() {}
std::shared_ptr<PreviewEnvironmentGroup> OfflinePreview::environment_group() {
    return {};
}
OfflinePreview::OfflinePreview(HWND, Send, std::shared_ptr<PreviewEnvironmentGroup>, PreviewSurface) {}
OfflinePreview::~OfflinePreview() = default;
void OfflinePreview::show(uint64_t, std::string, uint32_t) {}
void OfflinePreview::clear(bool) {}
void OfflinePreview::reset(std::shared_ptr<PreviewEnvironmentGroup>) {}
void OfflinePreview::retire() {}
void OfflinePreview::set_copy_menu(CopyMenu) {}
bool OfflinePreview::settled() const {
    return true;
}
void OfflinePreview::bounds(RECT) {}
void OfflinePreview::fit_tables(bool) {}
void OfflinePreview::highlight(std::vector<std::string>) {}
void OfflinePreview::capture(IStream*, std::function<void(bool)> done) {
    done(false);
}
bool OfflinePreview::focus() {
    return false;
}
void OfflinePreview::pump() {}
PictureSet OfflinePreview::takePictures() { return {}; }
bool OfflinePreview::receive(const Json&) {
    return false;
}
PreviewState OfflinePreview::state() const {
    return {};
}
} // namespace openmailstudio::gui
#endif
