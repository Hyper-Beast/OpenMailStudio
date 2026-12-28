#include "../../src/gui/workspace_support.h"
#include <string>

using namespace openmailstudio::gui::support;

static bool contains(HMODULE module, int id, std::string_view text) {
    auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource)
        return false;
    auto bytes = static_cast<const char*>(LockResource(LoadResource(module, resource)));
    return bytes && std::string_view(bytes, SizeofResource(module, resource)).find(text) !=
                        std::string_view::npos;
}

int wmain(int argc, wchar_t** argv) {
    // Verify the shipped resources without launching the app or recording a real launch.
    if (argc != 2)
        return 3;
    auto app = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (!app)
        return 4;
    const bool bundled = contains(app, 101, "OpenMailStudio · GPL-3.0-only") &&
                         contains(app, 101, "Microsoft.Web.WebView2") &&
                         contains(app, 102, "support_repair_result") &&
                         contains(app, 102, "paypal.me/KirinH93") &&
                         contains(app, 102, "ko-fi.com/hyperbeast") &&
                         contains(app, 103, ".licensePill");
    FreeLibrary(app);
    if (!bundled)
        return 5;
    // Isolated root, never the current user's application settings.
    const auto path = L"Software\\OpenMailStudioTest-" + std::to_wstring(GetCurrentProcessId()) +
                      L"-" + std::to_wstring(GetTickCount64());
    HKEY key{};
    DWORD disposition{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                        &key, &disposition) != ERROR_SUCCESS || disposition != REG_CREATED_NEW_KEY)
        return 1;
    const bool ok =
        !record(key, "launch", 3) && !record(key, "launch", 1) && !record(key, "launch", 1) &&
        record(key, "launch", 1) && !record(key, "launch", 1) &&
        !record(key, "mail", 10) && !record(key, "attachment", 6) && !record(key, "mail", 0) &&
        record(key, "mail", 1) && !record(key, "mail", 11) && record(key, "attachment", 11) &&
        !record(key, "pst", 1) && !record(key, "ost", 1) && record(key, "pst", 1) &&
        !record(key, "pst", 1) && record(key, "ost", 1) && !record(key, "ost", 1) &&
        disable(key) &&
        !destination("https://example.org") && !destination("paypal?x") &&
        std::wstring_view(destination("paypal")) == L"https://paypal.me/KirinH93" &&
        std::wstring_view(destination("kofi")) == L"https://ko-fi.com/hyperbeast";
    RegCloseKey(key);
    bool disabled = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_ALL_ACCESS, &key) == ERROR_SUCCESS) {
        // Simulate a not-yet-reached milestone after restarting the app.
        disabled = RegDeleteKeyValueW(key, settings, L"Attachments") == ERROR_SUCCESS &&
                   !record(key, "attachment", 11);
        RegCloseKey(key);
    }
    return RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS && ok && disabled ? 0 : 2;
}
