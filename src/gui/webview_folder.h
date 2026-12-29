#pragma once

#include <windows.h>
#include <string>

namespace openmailstudio::gui::webview {
// Resolve once, relative to our executable. A mailbox's directory or the
// process working directory must never select the browser runtime.
inline const wchar_t* browser_folder() {
    static const std::wstring folder = []() -> std::wstring {
        std::wstring path(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (!length || length >= path.size())
            return {};
        path.resize(length);
        const auto slash = path.find_last_of(L"\\/");
        if (slash == path.npos)
            return {};
        path.resize(slash + 1);
        path += L"WebView2";
        const DWORD attrs = GetFileAttributesW((path + L"\\msedgewebview2.exe").c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
            return {};
        return path;
    }();
    return folder.empty() ? nullptr : folder.c_str();
}
} // namespace openmailstudio::gui::webview
