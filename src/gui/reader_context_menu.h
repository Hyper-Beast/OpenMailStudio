#pragma once
#include <WebView2.h>
#include <functional>
#include <wrl.h>

namespace openmailstudio::gui {
// Keep WebView2's localized copy commands only. Never expose navigation, "save page",
// downloads, printing, developer tools, or other commands for mail content.
inline HRESULT enable_reader_copy_menu(ICoreWebView2* view, ICoreWebView2Settings* settings, HWND owner,
    std::function<void(HWND, ICoreWebView2ContextMenuRequestedEventArgs*)> show) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ICoreWebView2_11> v11;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&v11)))) return E_NOINTERFACE;
    EventRegistrationToken token{};
    HRESULT hr=v11->add_ContextMenuRequested(
        Microsoft::WRL::Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
            [owner,show](auto*,ICoreWebView2ContextMenuRequestedEventArgs* args)->HRESULT {
                args->put_Handled(TRUE);
                if (show) show(owner,args);
                return S_OK;
            }).Get(),&token);
    return FAILED(hr)?hr:settings->put_AreDefaultContextMenusEnabled(TRUE);
}
}
