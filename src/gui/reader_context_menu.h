#pragma once
#include <WebView2.h>
#include <string_view>
#include <wrl.h>

namespace ost2pst::gui {
// Keep WebView2's localized copy commands only. Never expose navigation, "save page",
// downloads, printing, developer tools, or other commands for mail content.
inline HRESULT enable_reader_copy_menu(ICoreWebView2* view, ICoreWebView2Settings* settings) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ICoreWebView2_11> v11;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&v11)))) return E_NOINTERFACE;
    EventRegistrationToken token{};
    HRESULT hr=v11->add_ContextMenuRequested(
        Microsoft::WRL::Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
            [](auto*,ICoreWebView2ContextMenuRequestedEventArgs* args)->HRESULT {
                args->put_Handled(TRUE);
                ComPtr<ICoreWebView2ContextMenuItemCollection> items;
                UINT32 n=0; bool any=false;
                if (FAILED(args->get_MenuItems(&items)) || FAILED(items->get_Count(&n))) return S_OK;
                while (n) {
                    ComPtr<ICoreWebView2ContextMenuItem> item;
                    LPWSTR name=nullptr;
                    if (FAILED(items->GetValueAtIndex(--n,&item)) || FAILED(item->get_Name(&name))) return S_OK;
                    std::wstring_view id=name?name:L"";
                    bool keep=id==L"copy" || id==L"copyLinkLocation" || id==L"copyLinkAddress" || id==L"copyLink";
                    CoTaskMemFree(name);
                    if (keep) any=true;
                    else if (FAILED(items->RemoveValueAtIndex(n))) return S_OK;
                }
                return args->put_Handled(!any);
            }).Get(),&token);
    return FAILED(hr)?hr:settings->put_AreDefaultContextMenusEnabled(TRUE);
}
}
