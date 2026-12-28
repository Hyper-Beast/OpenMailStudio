// Capture the production workspace UI with disposable settings, never the user's presets.
// Only this opt-in test executable redirects HKCU calls made by workspace_host.cpp.
#define NOMINMAX
#include <windows.h>

namespace {
struct MediaSettings {
    HKEY actual = HKEY_CURRENT_USER;
    HKEY key{};
    wchar_t path[128]{};
    MediaSettings() {
        wsprintfW(path, L"Software\\OpenMailStudioMediaCapture\\%lu", GetCurrentProcessId());
        if (RegCreateKeyExW(actual, path, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS)
            ExitProcess(70);
    }
    ~MediaSettings() {
        RegCloseKey(key);
        RegDeleteTreeW(actual, path);
    }
};
MediaSettings& media_settings() {
    static MediaSettings settings;
    return settings;
}
}

#undef HKEY_CURRENT_USER
#define HKEY_CURRENT_USER media_settings().key
#include "../../src/gui/workspace_host.cpp"
