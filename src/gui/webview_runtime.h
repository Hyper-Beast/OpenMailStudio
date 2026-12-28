#pragma once
#include <windows.h>

#include "localization.h"

namespace openmailstudio::gui::webview {
// Microsoft's Evergreen Bootstrapper link; no mailbox paths or other data are appended.
inline constexpr wchar_t installerUrl[] = L"https://go.microsoft.com/fwlink/p/?LinkId=2124703";
inline constexpr int installButton = 1001, retryButton = 1002, fallbackButton = 1003;
enum class RuntimeChoice { ready, fallback, canceled };
bool runtime_available();
bool open_installer_download(HWND owner, const wchar_t* url);
struct RuntimeActions {
    bool (*available)() = runtime_available;
    bool (*download)(HWND, const wchar_t*) = open_installer_download;
};
// Native UI: this must work before WebView2 can be created. Install opens the official
// download in the user's browser. It neither launches nor silently installs an executable.
RuntimeChoice ensure_runtime(HWND owner, const Strings& strings, RuntimeActions actions = {});
} // namespace openmailstudio::gui::webview
