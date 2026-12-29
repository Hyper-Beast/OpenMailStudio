#include "webview_runtime.h"
#include "webview_folder.h"

#include <WebView2.h>
#include <commctrl.h>
#include <iterator>
#include <shellapi.h>

#include "workspace_brand.h"

namespace openmailstudio::gui::webview {
bool runtime_available() {
    LPWSTR version = nullptr;
    const auto hr = GetAvailableCoreWebView2BrowserVersionString(browser_folder(), &version);
    const bool found = SUCCEEDED(hr) && version && *version;
    CoTaskMemFree(version);
    return found;
}
bool open_installer_download(HWND owner, const wchar_t* url) {
    return reinterpret_cast<INT_PTR>(
               ShellExecuteW(owner, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}
namespace {
struct Dialog {
    RuntimeActions actions;
    std::wstring downloaded, missing, failed;
};
HRESULT CALLBACK event(HWND hwnd, UINT notification, WPARAM button, LPARAM, LONG_PTR data) {
    if (notification != TDN_BUTTON_CLICKED)
        return S_OK;
    auto& state = *reinterpret_cast<Dialog*>(data);
    const wchar_t* text = nullptr;
    if (button == installButton) {
        text = state.actions.download(hwnd, installerUrl) ? state.downloaded.c_str()
                                                          : state.failed.c_str();
    } else if (button == retryButton && !state.actions.available()) {
        text = state.missing.c_str();
    }
    if (text) {
        SendMessageW(hwnd, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(text));
        return S_FALSE; // Keep the dialog available for another check, fallback or cancel.
    }
    return S_OK;
}
} // namespace
RuntimeChoice ensure_runtime(HWND owner, const Strings& strings, RuntimeActions actions) {
    if (actions.available())
        return RuntimeChoice::ready;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&controls))
        return RuntimeChoice::canceled;
    const auto title = strings.get(Text::runtime_required);
    const auto content = strings.get(Text::runtime_intro);
    const auto install = strings.get(Text::runtime_install);
    const auto retry = strings.get(Text::runtime_retry);
    const auto fallback = strings.get(Text::runtime_fallback);
    const auto close = strings.get(Text::close);
    const TASKDIALOG_BUTTON buttons[] = {{installButton, install.c_str()},
                                         {retryButton, retry.c_str()},
                                         {fallbackButton, fallback.c_str()},
                                         {IDCANCEL, close.c_str()}};
    Dialog state{actions, strings.get(Text::runtime_downloaded), strings.get(Text::runtime_missing),
                 strings.get(Text::runtime_download_failed)};
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.dwFlags =
        TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_USE_COMMAND_LINKS;
    config.pszWindowTitle = ws::productName;
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = title.c_str();
    config.pszContent = content.c_str();
    config.cButtons = static_cast<UINT>(std::size(buttons));
    config.pButtons = buttons;
    config.nDefaultButton = retryButton;
    config.pfCallback = event;
    config.lpCallbackData = reinterpret_cast<LONG_PTR>(&state);
    config.cxWidth = 320;
    int result = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&config, &result, nullptr, nullptr)))
        return RuntimeChoice::canceled;
    return result == retryButton      ? RuntimeChoice::ready
           : result == fallbackButton ? RuntimeChoice::fallback
                                      : RuntimeChoice::canceled;
}
} // namespace openmailstudio::gui::webview
