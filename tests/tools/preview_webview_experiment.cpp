// Synthetic-only B3 laboratory. Not linked into the shipping viewer or worker.
// API contracts: Microsoft WebView2 Win32 security, Environment10, Settings and
// WebResourceRequested reference, retrieved 2026-11-26. See B evidence.
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <psapi.h>
#include <set>
#include <shlwapi.h>
#include <string>
#include <tlhelp32.h>
#include <vector>
#include <windows.h>
#include <wrl.h>

#include "openmailstudio/msg/browse.h"

#include "../../src/gui/preview_profile.h"
#include "../browse_fixture.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
struct Footprint {
    unsigned processes = 0, unreadable = 0;
    uint64_t private_bytes = 0, working_set_sum = 0;
};
Footprint footprint() {
    std::map<DWORD, DWORD> parents;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (snapshot != INVALID_HANDLE_VALUE) {
        if (Process32FirstW(snapshot, &entry))
            do {
                parents[entry.th32ProcessID] = entry.th32ParentProcessID;
            } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
    }
    std::set<DWORD> pids{GetCurrentProcessId()};
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& [pid, parent] : parents)
            if (pids.count(parent) && pids.insert(pid).second)
                changed = true;
    }
    Footprint result;
    for (auto pid : pids) {
        HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        PROCESS_MEMORY_COUNTERS_EX memory{};
        memory.cb = sizeof(memory);
        if (process &&
            GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                 sizeof(memory))) {
            ++result.processes;
            result.private_bytes += memory.PrivateUsage;
            result.working_set_sum += memory.WorkingSetSize;
        } else
            ++result.unreadable;
        if (process)
            CloseHandle(process);
    }
    return result;
}
bool wait_until(const std::function<bool()>& done, unsigned seconds = 30) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (!done() && std::chrono::steady_clock::now() < deadline) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    return done();
}
std::wstring take_string(LPWSTR value) {
    std::wstring out = value ? value : L"";
    CoTaskMemFree(value);
    return out;
}
std::vector<uint8_t> bitmap(unsigned width) {
    // Public synthetic 24-bit BMP, one row, no source-mail bytes.
    unsigned stride = (width * 3 + 3) & ~3u;
    std::vector<uint8_t> bytes(54 + stride, 0);
    auto put = [&](unsigned offset, unsigned value) {
        for (unsigned n = 0; n < 4; ++n)
            bytes[offset + n] = static_cast<uint8_t>(value >> (n * 8));
    };
    bytes[0] = 'B';
    bytes[1] = 'M';
    put(2, static_cast<unsigned>(bytes.size()));
    put(10, 54);
    put(14, 40);
    put(18, width);
    put(22, 1);
    bytes[26] = 1;
    bytes[28] = 24;
    for (unsigned n = 0; n < width; ++n)
        bytes[54 + n * 3 + 1] = 180;
    return bytes;
}
struct Lab {
    struct ExitWatch {
        ComPtr<ICoreWebView2Environment5> environment;
        EventRegistrationToken token{};
        UINT32 pid = 0;
        bool exited = false, normal = false;
    };
    std::shared_ptr<ExitWatch> exit_watch = std::make_shared<ExitWatch>();
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    HWND window = nullptr;
    bool initialized = false, failed = false, loaded = false, allow_navigation = false;
    unsigned generation = 0, documents = 0, images = 0, denied = 0, navigations = 0, popups = 0,
             downloads = 0, permissions = 0;
    std::string html;
    std::vector<uint8_t> image;
    std::map<std::string, std::string> cid_routes;
    std::function<std::optional<openmailstudio::msg::InlineImage>(const std::string&)> resolve_cid;
    std::wstring document_url, image_url, version;
    HRESULT error = S_OK;
    HRESULT check(HRESULT hr) {
        if (FAILED(hr)) {
            error = hr;
            failed = true;
        }
        return hr;
    }
    HRESULT configure() {
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(check(view->get_Settings(&settings))))
            return error;
        // Fail closed on every required setting/event registration before navigation.
        if (FAILED(check(settings->put_IsScriptEnabled(FALSE))) ||
            FAILED(check(settings->put_IsWebMessageEnabled(FALSE))) ||
            FAILED(check(settings->put_AreHostObjectsAllowed(FALSE))) ||
            FAILED(check(settings->put_AreDefaultScriptDialogsEnabled(FALSE))) ||
            FAILED(check(settings->put_AreDefaultContextMenusEnabled(FALSE))) ||
            FAILED(check(settings->put_AreDevToolsEnabled(FALSE))) ||
            FAILED(check(settings->put_IsStatusBarEnabled(FALSE))) ||
            FAILED(check(settings->put_IsBuiltInErrorPageEnabled(FALSE))))
            return error;
        ComPtr<ICoreWebView2Settings3> settings3;
        ComPtr<ICoreWebView2Settings4> settings4;
        if (FAILED(check(settings.As(&settings3))) || FAILED(check(settings.As(&settings4))) ||
            FAILED(check(settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE))) ||
            FAILED(check(settings4->put_IsGeneralAutofillEnabled(FALSE))) ||
            FAILED(check(settings4->put_IsPasswordAutosaveEnabled(FALSE))))
            return error;
        ComPtr<ICoreWebView2_22> filtered;
        if (FAILED(check(view.As(&filtered))) ||
            FAILED(check(filtered->AddWebResourceRequestedFilterWithRequestSourceKinds(
                L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
                COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL))))
            return error;
        EventRegistrationToken token{};
        if (FAILED(check(view->add_WebResourceRequested(
                Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                    [this](auto*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                        // Always install a denial response first. Any later error retains it.
                        ComPtr<ICoreWebView2WebResourceResponse> response;
                        if (FAILED(check(environment->CreateWebResourceResponse(
                                nullptr, 403, L"Blocked", L"Cache-Control: no-store",
                                &response))) ||
                            FAILED(check(args->put_Response(response.Get())))) {
                            controller->Close();
                            return error;
                        }
                        ComPtr<ICoreWebView2WebResourceRequest> request;
                        LPWSTR raw = nullptr;
                        COREWEBVIEW2_WEB_RESOURCE_CONTEXT context;
                        if (FAILED(check(args->get_Request(&request))) ||
                            FAILED(check(request->get_Uri(&raw))))
                            return error;
                        auto uri = take_string(raw);
                        raw = nullptr;
                        if (FAILED(check(request->get_Method(&raw))))
                            return error;
                        auto method = take_string(raw);
                        if (FAILED(check(args->get_ResourceContext(&context))))
                            return error;
                        const uint8_t* data = nullptr;
                        size_t size = 0;
                        const wchar_t* headers = nullptr;
                        std::wstring image_headers;
                        std::optional<openmailstudio::msg::InlineImage> selected_image;
                        if (method == L"GET" && uri == document_url &&
                            context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
                            data = reinterpret_cast<const uint8_t*>(html.data());
                            size = html.size();
                            headers =
                                L"Content-Type: text/html; charset=utf-8\r\n"
                                L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                                L"Content-Security-Policy: default-src 'none'; script-src 'none'; "
                                L"connect-src 'none'; img-src https://mail.invalid; "
                                L"style-src 'unsafe-inline'; font-src 'none'; frame-src 'none'; "
                                L"object-src 'none'; base-uri 'none'; form-action 'none'; "
                                L"sandbox allow-same-origin\r\nReferrer-Policy: no-referrer";
                            ++documents;
                        } else if (method == L"GET" && uri == image_url &&
                                   context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE) {
                            data = image.data();
                            size = image.size();
                            headers = L"Content-Type: image/bmp\r\nCache-Control: no-store\r\n"
                                      L"X-Content-Type-Options: nosniff";
                            ++images;
                        } else if (method == L"GET" && resolve_cid &&
                                   context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE) {
                            if (std::any_of(uri.begin(), uri.end(),
                                            [](wchar_t c) { return c > 127; })) {
                                ++denied;
                                return S_OK;
                            }
                            std::string route;
                            for (auto c : uri)
                                route += static_cast<char>(c);
                            auto found = cid_routes.find(route);
                            if (found != cid_routes.end())
                                selected_image = resolve_cid(found->second);
                            if (!selected_image) {
                                ++denied;
                                return S_OK;
                            }
                            data = selected_image->bytes.data();
                            size = selected_image->bytes.size();
                            image_headers =
                                L"Content-Type: " +
                                std::wstring(selected_image->mime.begin(),
                                             selected_image->mime.end()) +
                                L"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff";
                            headers = image_headers.c_str();
                            ++images;
                        } else {
                            ++denied;
                            return S_OK;
                        }
                        auto stream = SHCreateMemStream(data, static_cast<UINT>(size));
                        if (!stream)
                            return check(E_OUTOFMEMORY);
                        auto hr = environment->CreateWebResourceResponse(stream, 200, L"OK",
                                                                         headers, &response);
                        stream->Release();
                        if (FAILED(check(hr)))
                            return error;
                        return check(args->put_Response(response.Get()));
                    })
                    .Get(),
                &token))))
            return error;
        auto navigation = Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this](auto*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                LPWSTR raw = nullptr;
                if (FAILED(check(args->get_Uri(&raw))))
                    return error;
                auto uri = take_string(raw);
                bool permit = allow_navigation && uri == document_url;
                allow_navigation = false;
                if (!permit)
                    ++navigations;
                return check(args->put_Cancel(!permit));
            });
        if (FAILED(check(view->add_NavigationStarting(navigation.Get(), &token))) ||
            FAILED(check(view->add_FrameNavigationStarting(
                Callback<ICoreWebView2NavigationStartingEventHandler>(
                    [this](auto*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                        ++navigations;
                        return check(args->put_Cancel(TRUE));
                    })
                    .Get(),
                &token))) ||
            FAILED(check(view->add_NewWindowRequested(
                Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                    [this](auto*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                        ++popups;
                        return check(args->put_Handled(TRUE));
                    })
                    .Get(),
                &token))) ||
            FAILED(check(view->add_PermissionRequested(
                Callback<ICoreWebView2PermissionRequestedEventHandler>(
                    [this](auto*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
                        ++permissions;
                        return check(args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY));
                    })
                    .Get(),
                &token))))
            return error;
        ComPtr<ICoreWebView2_4> view4;
        if (FAILED(check(view.As(&view4))) ||
            FAILED(check(view4->add_DownloadStarting(
                Callback<ICoreWebView2DownloadStartingEventHandler>(
                    [this](auto*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                        ++downloads;
                        return check(args->put_Cancel(TRUE));
                    })
                    .Get(),
                &token))) ||
            FAILED(check(view->add_NavigationCompleted(
                Callback<ICoreWebView2NavigationCompletedEventHandler>(
                    [this](auto*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                        BOOL success = FALSE;
                        check(args->get_IsSuccess(&success));
                        if (success)
                            loaded = true;
                        return S_OK;
                    })
                    .Get(),
                &token))))
            return error;
        RECT bounds{};
        GetClientRect(window, &bounds);
        return check(controller->put_Bounds(bounds));
    }
    bool start(HWND parent, const fs::path& profile, const fs::path& runtime = {}) {
        window = parent;
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        options->put_AdditionalBrowserArguments(
            L"--disable-background-networking --disable-component-update "
            L"--disable-domain-reliability --disable-sync --no-first-run");
        auto hr = CreateCoreWebView2EnvironmentWithOptions(
            runtime.empty() ? nullptr : runtime.c_str(), profile.c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this](HRESULT result, ICoreWebView2Environment* created) -> HRESULT {
                    if (FAILED(check(result)) || !created)
                        return check(E_FAIL);
                    environment = created;
                    LPWSTR raw = nullptr;
                    if (SUCCEEDED(environment->get_BrowserVersionString(&raw)))
                        version = take_string(raw);
                    ComPtr<ICoreWebView2Environment10> env10;
                    ComPtr<ICoreWebView2ControllerOptions> controller_options;
                    if (FAILED(check(environment.As(&env10))) ||
                        FAILED(check(
                            env10->CreateCoreWebView2ControllerOptions(&controller_options))) ||
                        FAILED(check(controller_options->put_IsInPrivateModeEnabled(TRUE))))
                        return error;
                    return check(env10->CreateCoreWebView2ControllerWithOptions(
                        window, controller_options.Get(),
                        Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [this](HRESULT result, ICoreWebView2Controller* created) -> HRESULT {
                                if (FAILED(check(result)) || !created)
                                    return check(E_FAIL);
                                controller = created;
                                if (FAILED(check(controller->get_CoreWebView2(&view))) ||
                                    FAILED(configure()))
                                    return error;
                                initialized = true;
                                return S_OK;
                            })
                            .Get()));
                })
                .Get());
        check(hr);
        return wait_until([&] { return initialized || failed; }) && initialized && !failed;
    }
    bool show(unsigned width, const std::string& extra = {}) {
        cid_routes.clear();
        resolve_cid = {};
        ++generation;
        document_url = L"https://mail.invalid/" + std::to_wstring(generation) + L"/body";
        image_url = L"https://mail.invalid/" + std::to_wstring(generation) + L"/image/logo";
        html = "<!doctype html><meta charset=utf-8><style>body{font:18px sans-serif;padding:24px}"
               "table{border-collapse:collapse}td,th{border:1px solid #888;padding:12px}"
               ".signature{border-top:1px solid #888;margin-top:24px}</style>"
               "<h1>中文报价单 / Synthetic quotation</h1><table><tr><th>产品</th><th>数量</th>"
               "<th>单价</th></tr><tr><td>合成样本 A</td><td>12</td><td>NT$ 1,280</td></tr>"
               "<tr><td>合成样本 B</td><td>3</td><td>NT$ 2,400</td></tr></table>"
               "<div class=signature><p>合成签名 / Synthetic signature</p><img id=cid width=96 "
               "height=24 src='https://mail.invalid/" +
               std::to_string(generation) + "/image/logo'></div>" + extra;
        image = bitmap(width);
        loaded = false;
        allow_navigation = true;
        return SUCCEEDED(check(view->Navigate(document_url.c_str()))) &&
               wait_until([&] { return loaded || failed; }) && loaded && !failed;
    }
    bool observe_exit(UINT32 pid) {
        auto watch = exit_watch;
        watch->pid = pid;
        if (FAILED(check(environment.As(&watch->environment))))
            return false;
        return SUCCEEDED(check(watch->environment->add_BrowserProcessExited(
            Callback<ICoreWebView2BrowserProcessExitedEventHandler>(
                [watch](auto*, ICoreWebView2BrowserProcessExitedEventArgs* args) -> HRESULT {
                    UINT32 pid = 0;
                    COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND kind;
                    if (FAILED(args->get_BrowserProcessId(&pid)) || pid != watch->pid ||
                        FAILED(args->get_BrowserProcessExitKind(&kind)))
                        return E_FAIL;
                    watch->exited = true;
                    watch->normal = kind == COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND_NORMAL;
                    auto environment = watch->environment;
                    environment->remove_BrowserProcessExited(watch->token);
                    watch->environment.Reset();
                    return S_OK;
                })
                .Get(),
            &watch->token)));
    }
    bool show_mail(openmailstudio::msg::BrowseSession& session, uint32_t nid,
                   const std::string& extra = {}) {
        auto doc = session.document(nid);
        if (!doc.ok() || doc.value().kind != "html")
            return false;
        auto prepared = openmailstudio::msg::prepare_preview_html(
            std::string(doc.value().bytes.begin(), doc.value().bytes.end()) + extra, ++generation);
        if (!prepared.ok())
            return false;
        auto value = prepared.take();
        html = std::move(value.html);
        cid_routes = std::move(value.images);
        resolve_cid = [&session,
                       nid](const std::string& cid) -> std::optional<openmailstudio::msg::InlineImage> {
            auto image = session.inline_image(nid, cid);
            if (!image.ok())
                return {};
            return image.take();
        };
        image_url.clear();
        image.clear();
        document_url = L"https://mail.invalid/" + std::to_wstring(generation) + L"/body";
        loaded = false;
        allow_navigation = true;
        return SUCCEEDED(check(view->Navigate(document_url.c_str()))) &&
               wait_until([&] { return loaded || failed; }) && loaded && !failed;
    }
    std::wstring evaluate(const wchar_t* script) {
        // Laboratory-only host inspection. Mail scripts remain disabled; no host objects or
        // message bridge are installed. The shipping application does not link this binary.
        struct Probe {
            bool done = false;
            std::wstring result;
        };
        auto probe = std::make_shared<Probe>();
        auto hr = view->ExecuteScript(
            script,
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>([this,
                                                                  probe](HRESULT hr,
                                                                         LPCWSTR value) -> HRESULT {
                check(hr);
                probe->result = value ? value : L"";
                probe->done = true;
                return S_OK;
            }).Get());
        if (FAILED(check(hr)) || !wait_until([&] { return probe->done; }))
            return L"<inspection failed>";
        std::wcout << L"probe_result=" << probe->result << L'\n';
        return probe->result;
    }
    void close() {
        if (controller)
            controller->Close();
        view.Reset();
        controller.Reset();
        environment.Reset();
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 4)
        return 2;
    unsigned port = 9;
    if (argc == 4) {
        auto parsed = wcstoul(argv[3], nullptr, 10);
        if (!parsed || parsed > 65535)
            return 2;
        port = static_cast<unsigned>(parsed);
    }
    fs::path output = fs::absolute(argv[1]);
    // Caller supplies a NEW directory. No recursive deletion or mailbox input is supported.
    if (fs::exists(output) || !fs::create_directory(output))
        return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 2;
    HWND window = CreateWindowExW(0, L"STATIC", L"OpenMailStudio synthetic offline rendering experiment",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 1100, 740, nullptr,
                                  nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window)
        return 2;
    Lab lab;
    auto preview_profile = openmailstudio::gui::PreviewProfile::create(output.wstring());
    if (!preview_profile)
        return 2;
    auto plain_footprint = footprint();
    auto init_start = std::chrono::steady_clock::now();
    bool ready = lab.start(window, fs::path(preview_profile->path()),
                           argc >= 3 ? fs::path(argv[2]) : fs::path{});
    if (!ready) {
        std::cerr << "renderer unavailable; HRESULT " << std::hex
                  << static_cast<unsigned long>(lab.error) << '\n';
        lab.close();
        DestroyWindow(window);
        CoUninitialize();
        return argc == 3 && lab.failed ? 0 : 1;
    }
    UINT32 browser_pid = 0;
    if (FAILED(lab.view->get_BrowserProcessId(&browser_pid)) ||
        !preview_profile->bind_browser(browser_pid) || !lab.observe_exit(browser_pid)) {
        lab.close();
        DestroyWindow(window);
        CoUninitialize();
        return 2;
    }
    auto init_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - init_start)
                       .count();
    auto endpoint = "http://127.0.0.1:" + std::to_string(port);
    auto html_start = std::chrono::steady_clock::now();
    bool passed = lab.show(1, "<script>document.body.dataset.executed='yes'</script>"
                              "<img id=remote src='" +
                                  endpoint +
                                  "/forbidden'>"
                                  "<img id=file src='file:///C:/Windows/win.ini'>"
                                  "<iframe src='https://mail.invalid/1/image/logo'></iframe>"
                                  "<object data='" +
                                  endpoint +
                                  "/object'></object>"
                                  "<link rel=stylesheet href='" +
                                  endpoint +
                                  "/style'>"
                                  "<style>@import url('" +
                                  endpoint +
                                  "/import');</style>"
                                  "<form action='" +
                                  endpoint + "/form'><input name=x value=y></form>");
    auto first_html_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - html_start)
                             .count();
    auto first_footprint = footprint();
    passed &= lab.evaluate(L"document.getElementById('cid').naturalWidth") == L"1";
    passed &= lab.evaluate(L"document.body.dataset.executed || 'blocked'") == L"\"blocked\"";
    passed &= lab.evaluate(L"document.getElementById('remote').naturalWidth") == L"0";
    passed &= lab.evaluate(L"document.getElementById('file').naturalWidth") == L"0";
    passed &= lab.evaluate(L"document.querySelector('table').rows.length") == L"3";
    passed &= lab.evaluate(
                  L"(()=>{let r=document.createRange();r.selectNodeContents("
                  L"document.querySelector('table'));let s=getSelection();"
                  L"s.removeAllRanges();s.addRange(r);return s.toString().includes('产品')})()") ==
              L"true";
    auto denied_before = lab.denied;
    passed &= lab.show(2, "<img id=old src='https://mail.invalid/1/image/logo'>");
    passed &= lab.evaluate(L"document.getElementById('cid').naturalWidth") == L"2";
    passed &= lab.evaluate(L"document.getElementById('old').naturalWidth") == L"0";
    passed &= lab.denied > denied_before;
    auto nav_before = lab.navigations;
    lab.view->Navigate(L"file:///C:/Windows/win.ini");
    passed &= wait_until([&] { return lab.navigations > nav_before; }, 3);
    // Read original HTML/CID bytes through the actual OST session, not hardcoded browser data.
    passed &= browse_fixture::write(output / L"synthetic.ost", false, true);
    auto opened = openmailstudio::msg::BrowseSession::open((output / L"synthetic.ost").wstring());
    if (!opened.ok())
        passed = false;
    auto session = opened.ok() ? opened.take() : nullptr;
    if (session) {
        passed &= session->metrics().attachment_payload_reads == 0;
        passed &= lab.show_mail(*session, browse_fixture::message(26));
        passed &= lab.evaluate(L"document.getElementById('cid').naturalWidth") == L"1";
        auto old_generation = lab.generation;
        passed &= lab.show_mail(*session, browse_fixture::message(27),
                                "<img id=old src='https://mail.invalid/" +
                                    std::to_string(old_generation) + "/image/0'>");
        passed &= lab.evaluate(L"document.getElementById('cid').naturalWidth") == L"2";
        passed &= lab.evaluate(L"document.getElementById('old').naturalWidth") == L"0";
        auto reads = session->metrics().attachment_payload_reads;
        passed &= lab.show_mail(*session, browse_fixture::message(28));
        passed &= lab.evaluate(L"document.getElementById('cid').naturalWidth") == L"0";
        passed &= session->metrics().attachment_payload_reads == reads;
    }
    auto switch_start = std::chrono::steady_clock::now();
    auto peak_private = first_footprint.private_bytes;
    auto peak_processes = first_footprint.processes;
    for (unsigned n = 0; n < 50 && passed; ++n) {
        passed &= session && lab.show_mail(*session, browse_fixture::message(n % 2 + 26));
        auto sample = footprint();
        peak_private = (std::max)(peak_private, sample.private_bytes);
        peak_processes = (std::max)(peak_processes, sample.processes);
    }
    auto switch_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - switch_start)
                         .count();
    ComPtr<IStream> capture;
    bool captured = false;
    if (SUCCEEDED(SHCreateStreamOnFileEx((output / L"synthetic.png").c_str(),
                                         STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
                                         FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &capture))) {
        lab.view->CapturePreview(
            COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, capture.Get(),
            Callback<ICoreWebView2CapturePreviewCompletedHandler>([&](HRESULT hr) -> HRESULT {
                captured = SUCCEEDED(hr);
                return S_OK;
            }).Get());
        passed &= wait_until([&] { return captured; }, 5);
    } else
        passed = false;
    capture.Reset();
    std::wofstream report(output / L"result.txt");
    report << L"synthetic only; not Outlook parity or a system network trace\n"
           << L"runtime=" << lab.version << L"\npassed=" << passed << L"\ndocuments="
           << lab.documents << L"\nimages=" << lab.images << L"\ndenied=" << lab.denied
           << L"\nblocked_navigations=" << lab.navigations << L"\nswitch50_ms=" << switch_ms
           << L"\ninit_ms=" << init_ms << L"\nfirst_html_ms=" << first_html_ms
           << L"\nplain_processes=" << plain_footprint.processes << L"\nplain_private_bytes="
           << plain_footprint.private_bytes << L"\nfirst_processes=" << first_footprint.processes
           << L"\nfirst_private_bytes=" << first_footprint.private_bytes
           << L"\nfirst_working_set_sum=" << first_footprint.working_set_sum
           << L"\nsampled_peak_private_bytes=" << peak_private << L"\nsampled_peak_processes="
           << peak_processes << L"\nfirst_unreadable_processes=" << first_footprint.unreadable
           << L"\nprivate_bytes are commit; working_set_sum double-counts shared pages\n"
           << L"\nprofile_on_disk=true; InPrivate does not mean memory-only\n";
    if (session)
        report << L"source_index_builds=" << session->metrics().index_builds
               << L"\nsource_image_payload_reads=" << session->metrics().attachment_payload_reads
               << L"\nsource_stable=" << session->check_source().ok() << L'\n';
    lab.close();
    session.reset();
    // Environment5's event covers the entire browser process collection and UDF release,
    // unlike checking only a browser PID or a process-parent snapshot after it has exited.
    bool exited = wait_until([&] { return lab.exit_watch->exited; }, 10) && lab.exit_watch->normal;
    auto after = footprint();
    auto cleaned = preview_profile->cleanup();
    report << L"after_close_processes=" << after.processes << L"\nafter_close_private_bytes="
           << after.private_bytes << L"\nowned_children_exited=" << exited << L"\nprofile_removed="
           << (cleaned == openmailstudio::gui::PreviewCleanup::removed) << L'\n';
    report.close();
    passed &= exited && cleaned == openmailstudio::gui::PreviewCleanup::removed;
    DestroyWindow(window);
    CoUninitialize();
    return passed && !lab.failed ? 0 : 1;
}
