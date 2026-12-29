#include "workspace_window.h"

#include "reader_context_menu.h"
#include "webview_runtime.h"
#include "webview_folder.h"
#include "workspace_light.h"

namespace openmailstudio::gui::workspace_ui {
using Microsoft::WRL::Callback;
namespace {
std::wstring take(LPWSTR s) {
    std::wstring out = s ? s : L"";
    CoTaskMemFree(s);
    return out;
}
} // namespace

void Window::resize() {
    RECT r{};
    GetClientRect(hwnd, &r);
    r.top = caption.height(hwnd);
    if (controller)
        controller->put_Bounds(r);
    session.resizeBody(r.top);
}

HRESULT Window::resource(ICoreWebView2WebResourceRequestedEventArgs* a) {
    ComPtr<ICoreWebView2WebResourceRequest> req;
    ComPtr<ICoreWebView2WebResourceResponse> response;
    if (FAILED(env->CreateWebResourceResponse(nullptr, 403, L"Blocked", L"Cache-Control: no-store",
                                              &response)) ||
        FAILED(a->put_Response(response.Get()))) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return E_FAIL;
    }
    LPWSTR raw = nullptr;
    if (FAILED(a->get_Request(&req)) || FAILED(req->get_Uri(&raw)))
        return S_OK;
    const auto url = take(raw);
    if (FAILED(req->get_Method(&raw)) || take(raw) != L"GET")
        return S_OK;
    int id = 0;
    std::wstring mime;
    ComPtr<IStream> stream;
    if (url == page()) {
        id = 101;
        mime = L"text/html; charset=utf-8";
    } else if (url == std::wstring(origin) + L"workspace.js") {
        id = 102;
        mime = L"text/javascript; charset=utf-8";
    } else if (url == std::wstring(origin) + L"workspace.css") {
        id = 103;
        mime = L"text/css; charset=utf-8";
    } else if (url.starts_with(std::wstring(origin) + L"picture/")) {
        COREWEBVIEW2_WEB_RESOURCE_CONTEXT context{};
        if (FAILED(a->get_ResourceContext(&context)) ||
            context != COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE)
            return S_OK;
        auto picture = session.picture(url.substr(std::wstring_view(origin).size()));
        if (!picture)
            return S_OK;
        mime = ws::wide(picture->mime);
        stream.Attach(SHCreateMemStream(picture->bytes.data(), UINT(picture->bytes.size())));
    } else
        return S_OK;
    if (id) {
        auto h = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
        if (!h)
            return E_FAIL;
        auto loaded = LoadResource(nullptr, h);
        if (!loaded)
            return E_FAIL;
        auto bytes = static_cast<const BYTE*>(LockResource(loaded));
        if (!bytes)
            return E_FAIL;
        stream.Attach(SHCreateMemStream(bytes, SizeofResource(nullptr, h)));
    }
    if (!stream)
        return E_OUTOFMEMORY;
    auto headers =
        L"Content-Type: " + mime +
        L"\r\nCache-Control: no-store\r\nX-DNS-Prefetch-Control: off\r\nX-Content-Type-Options: "
        L"nosniff\r\nContent-Security-Policy: "
        L"default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
        L"img-src 'self' data:; "
        L"connect-src 'none'; frame-src 'none'; frame-ancestors 'none'; base-uri "
        L"'none'; form-action 'none'";
    response.Reset();
    if (FAILED(
            env->CreateWebResourceResponse(stream.Get(), 200, L"OK", headers.c_str(), &response)))
        return E_FAIL;
    return a->put_Response(response.Get());
}

HRESULT Window::privateController(HWND target,
                                  ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* done) {
    ComPtr<ICoreWebView2Environment10> env10;
    ComPtr<ICoreWebView2ControllerOptions> options;
    if (FAILED(env.As(&env10)) || FAILED(env10->CreateCoreWebView2ControllerOptions(&options)) ||
        FAILED(options->put_IsInPrivateModeEnabled(TRUE)))
        return E_FAIL;
    return env10->CreateCoreWebView2ControllerWithOptions(target, options.Get(), done);
}

// Keep the command IDs and the selected content in their owning WebView.
// The trusted shell receives only the copy labels and a one-use menu ticket.
OfflinePreview::CopyMenu Window::copyHandler() {
    return [weak = weak_from_this()](HWND owner, ICoreWebView2ContextMenuRequestedEventArgs* args) {
        auto self = weak.lock();
        if (!self || self->shutting || self->failedView || !self->web) return;
        self->finishCopy();
        POINT point{};
        ComPtr<ICoreWebView2ContextMenuItemCollection> items;
        UINT32 count = 0;
        if (FAILED(args->get_Location(&point)) || FAILED(args->get_MenuItems(&items)) ||
            FAILED(items->get_Count(&count))) return;
        auto labels = browse::array();
        for (UINT32 i = 0; i < count; ++i) {
            ComPtr<ICoreWebView2ContextMenuItem> item;
            LPWSTR raw = nullptr;
            if (FAILED(items->GetValueAtIndex(i, &item)) || FAILED(item->get_Name(&raw))) continue;
            const auto name = take(raw);
            if (name != L"copy" && name != L"copyLinkLocation" && name != L"copyLinkAddress" &&
                name != L"copyLink") continue;
            INT32 command = 0;
            BOOL enabled = FALSE;
            if (FAILED(item->get_IsEnabled(&enabled)) || !enabled ||
                FAILED(item->get_CommandId(&command)) || FAILED(item->get_Label(&raw))) continue;
            auto label = take(raw);
            if (auto key = label.rfind(L"(&"); key != std::wstring::npos &&
                key + 4 == label.size() && label.back() == L')')
                label.resize(key);
            std::erase(label, L'&');
            labels.array.push_back(browse::string(ws::utf8(label)));
            self->copyCommands.push_back(command);
        }
        if (self->copyCommands.empty() || FAILED(args->GetDeferral(&self->copyDeferral))) return;
        self->copyArgs = args;
        if (owner != self->hwnd) {
            MapWindowPoints(owner, self->hwnd, &point, 1);
            point.y -= self->session.viewportTop();
        }
        auto data = browse::object();
        data.object = {{"x", browse::number(std::max(0L, point.x))},
                       {"y", browse::number(std::max(0L, point.y))},
                       {"ticket", browse::number(++self->copyTicket)},
                       {"labels", std::move(labels)}};
        self->session.reply(0, "copy_menu", std::move(data));
    };
}

void Window::finishCopy(uint64_t choice) {
    auto args = std::move(copyArgs);
    auto deferral = std::move(copyDeferral);
    if (args && choice && choice <= copyCommands.size())
        args->put_SelectedCommandId(copyCommands[choice - 1]);
    copyCommands.clear();
    if (deferral) deferral->Complete();
}

HRESULT Window::configure() {
    const auto weak = weak_from_this();
    EventRegistrationToken t{};
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2Settings4> privacy;
    ComPtr<ICoreWebView2_22> filtered;
    UINT32 pid = 0;
    if (FAILED(web->get_Settings(&settings)) || FAILED(settings.As(&privacy)) ||
        FAILED(privacy->put_AreBrowserAcceleratorKeysEnabled(FALSE)) ||
        FAILED(privacy->put_IsGeneralAutofillEnabled(FALSE)) ||
        FAILED(privacy->put_IsPasswordAutosaveEnabled(FALSE)) ||
        FAILED(settings->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(settings->put_IsWebMessageEnabled(TRUE)) ||
        FAILED(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
        FAILED(settings->put_AreDevToolsEnabled(FALSE)) ||
        FAILED(settings->put_AreDefaultContextMenusEnabled(FALSE)) ||
        FAILED(settings->put_IsStatusBarEnabled(FALSE)) || FAILED(web.As(&filtered)))
        return E_FAIL;
    if (root == this) {
        if (FAILED(web->get_BrowserProcessId(&pid)) || !profile->bind_browser(pid) ||
            FAILED(env.As(&env5)))
            return E_FAIL;
        if (FAILED(env5->add_BrowserProcessExited(
                Callback<ICoreWebView2BrowserProcessExitedEventHandler>([weak, pid](
                                                                            auto*,
                                                                            auto* args) -> HRESULT {
                    UINT32 ended = 0;
                    if (auto self = weak.lock();
                        self && SUCCEEDED(args->get_BrowserProcessId(&ended)) && ended == pid)
                        self->exited = true;
                    return S_OK;
                }).Get(),
                &exitToken)))
            return E_FAIL;
        watching = true;
    }
    if (FAILED(workspace_light(web.Get(), controller.Get())) ||
        FAILED(enable_reader_copy_menu(web.Get(), settings.Get(),hwnd,copyHandler())))
        return E_FAIL;
    if (FAILED(filtered->AddWebResourceRequestedFilterWithRequestSourceKinds(
            L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
            COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)) ||
        FAILED(web->add_WebResourceRequested(
            Callback<ICoreWebView2WebResourceRequestedEventHandler>([weak](auto*, auto* args) {
                auto self = weak.lock();
                return self && !self->shutting ? self->resource(args) : E_ABORT;
            }).Get(),
            &t)) ||
        FAILED(web->add_NavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>(
                [allowedPage = page(), started = false](auto*, auto* args) mutable -> HRESULT {
                    LPWSTR raw = nullptr;
                    auto hr = args->get_Uri(&raw);
                    const bool allowed = SUCCEEDED(hr) && take(raw) == allowedPage && !started;
                    if (allowed)
                        started = true;
                    return args->put_Cancel(!allowed);
                })
                .Get(),
            &t)) ||
        FAILED(web->add_FrameNavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>([](auto*, auto* args) {
                return args->put_Cancel(TRUE);
            }).Get(),
            &t)) ||
        FAILED(web->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>([](auto*, auto* args) {
                return args->put_Handled(TRUE);
            }).Get(),
            &t)) ||
        FAILED(web->add_PermissionRequested(
            Callback<ICoreWebView2PermissionRequestedEventHandler>([](auto*, auto* args) {
                return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            }).Get(),
            &t)) ||
        FAILED(filtered->add_DownloadStarting(
            Callback<ICoreWebView2DownloadStartingEventHandler>([](auto*, auto* args) {
                return args->put_Cancel(TRUE);
            }).Get(),
            &t)) ||
        FAILED(web->add_WebMessageReceived(
            Callback<ICoreWebView2WebMessageReceivedEventHandler>([weak](auto*,
                                                                         auto* args) -> HRESULT {
                LPWSTR raw = nullptr;
                auto self = weak.lock();
                if (!self || self->shutting || FAILED(args->get_Source(&raw)) ||
                    take(raw) != self->page())
                    return S_OK;
                if (FAILED(args->get_WebMessageAsJson(&raw)))
                    return E_FAIL;
                // Query plus seven bounded field values can expand sixfold when JSON-escaped.
                if (wcsnlen_s(raw, 24577) > 24576) {
                    CoTaskMemFree(raw);
                    return S_OK;
                }
                const auto j = parse_json(ws::utf8(take(raw)));
                if (j && j->kind == Json::Kind::kObject)
                    self->dispatch(*j);
                return S_OK;
            }).Get(),
            &t)) ||
        FAILED(web->add_ProcessFailed(
            Callback<ICoreWebView2ProcessFailedEventHandler>([weak](auto*, auto*) -> HRESULT {
                if (auto self = weak.lock(); self && !self->shutting)
                    PostMessageW(self->hwnd, workspaceFailed, 0, 0);
                return S_OK;
            }).Get(),
            &t)))
        return E_FAIL;
    resize();
    return web->Navigate(page().c_str());
}

void Window::start() {
    std::vector<wchar_t> pathStorage(32768);
    auto* path = pathStorage.data();
    DWORD n = GetModuleFileNameW(nullptr, path, 32768);
    if (!n || n >= 32768) {
        failed();
        return;
    }
    session.worker = path;
    const auto runtime = webview::ensure_runtime(hwnd, Strings{});
    if (runtime != webview::RuntimeChoice::ready) {
        fallback = runtime == webview::RuntimeChoice::fallback;
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return;
    }
    session.openFileWindow = [this](const std::wstring& file, const std::string& lang) {
        return openReader(1, lang, file);
    };
    session.openConverter = [this](const std::string& lang, const std::wstring& source) {
        return showConverter(lang, source);
    };
    session.openRecovery = [this](const std::string& lang, const std::wstring& source, bool scan) {
        return showRecovery(lang, source, scan);
    };
    connect();
    session.primeWorker();
    n = GetTempPathW(32768, path);
    if (!n || n >= 32768 || !(profile = PreviewProfile::create(path))) {
        failed();
        return;
    }
    auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (!options || FAILED(options->put_AdditionalBrowserArguments(
                        L"--disable-background-networking --disable-component-update "
                        L"--disable-domain-reliability --disable-sync --no-first-run "
                        L"--host-resolver-rules=\"MAP * ~NOTFOUND\""))) {
        failed();
        return;
    }
    auto hr = CreateCoreWebView2EnvironmentWithOptions(
        webview::browser_folder(), profile->path().c_str(), options.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, weak = weak_from_this()](HRESULT result,
                                            ICoreWebView2Environment* e) -> HRESULT {
                auto hold = weak.lock();
                if (!hold || shutting)
                    return S_OK;
                if (FAILED(result) || !e)
                    return failed();
                env = e;
                auto hr = privateController(
                    hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                              [this, weak](HRESULT r, ICoreWebView2Controller* c) -> HRESULT {
                                  auto owner = weak.lock();
                                  if (!owner || shutting) {
                                      if (c)
                                          c->Close();
                                      return S_OK;
                                  }
                                  if (FAILED(r) || !c)
                                      return failed();
                                  controller = c;
                                  if (FAILED(c->get_CoreWebView2(&web)) || FAILED(configure()))
                                      return failed();
                                  return S_OK;
                              })
                              .Get());
                return FAILED(hr) ? failed() : S_OK;
            })
            .Get());
    if (FAILED(hr))
        failed();
}

void Window::closeWebView() {
    finishCopy();
    if (controller)
        controller->Close();
    web.Reset();
    controller.Reset();
    env.Reset();
}

void Window::finish() {
    shutting = true;
    for (auto child : {converter, recovery}) {
        if (child && !child->shutting && IsWindow(child->hwnd))
            DestroyWindow(child->hwnd);
    }
    converter.reset();
    recovery.reset();
    closeReaders();
    session.stop();
    closeWebView();
    if (watching || OfflinePreview::awaiting_exit()) {
        const auto until = GetTickCount64() + 5000;
        MSG msg{};
        while (((watching && !exited) || OfflinePreview::awaiting_exit()) &&
               GetTickCount64() < until) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        }
        if (watching)
            env5->remove_BrowserProcessExited(exitToken);
    }
    OfflinePreview::retire_exit_watches();
    env5.Reset();
    if (exited && profile)
        profile->cleanup();
}

} // namespace openmailstudio::gui::workspace_ui
