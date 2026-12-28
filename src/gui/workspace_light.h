#pragma once
#include <WebView2.h>
#include <wrl/client.h>

namespace openmailstudio::gui {
// The shell and mail body have separate WebViews. Pin both profiles before navigation
// so an OS dark preference cannot select a mail's dark-mode stylesheet.
inline HRESULT workspace_light(ICoreWebView2* view, ICoreWebView2Controller* controller) {
    Microsoft::WRL::ComPtr<ICoreWebView2_13> v13;
    Microsoft::WRL::ComPtr<ICoreWebView2Profile> profile;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller2> c2;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&v13))) || FAILED(v13->get_Profile(&profile)) ||
        FAILED(controller->QueryInterface(IID_PPV_ARGS(&c2))) ||
        FAILED(profile->put_PreferredColorScheme(COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT))) return E_FAIL;
    return c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{255,255,255,255});
}
}
