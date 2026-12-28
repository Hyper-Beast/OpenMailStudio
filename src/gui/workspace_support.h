#pragma once
#include <windows.h>
#include <string_view>

namespace openmailstudio::gui::support {
inline constexpr wchar_t settings[] = L"Software\\OpenMailStudio\\Support";

inline const wchar_t* destination(std::string_view channel) {
    if (channel == "paypal")
        return L"https://paypal.me/KirinH93";
    if (channel == "kofi")
        return L"https://ko-fi.com/hyperbeast";
    return nullptr;
}

// WebView profiles are temporary. Store only capped counters and the user's opt-out.
// A milestone is eligible once, even if several windows finish at the same time.
inline bool record(HKEY user, std::string_view event, unsigned count) {
    const wchar_t* name;
    DWORD limit;
    if (event == "launch") {
        name = L"Launches";
        limit = 3;
    } else if (event == "mail" || event == "attachment") {
        name = event == "mail" ? L"Messages" : L"Attachments";
        limit = 11;
    } else if (event == "pst" || event == "ost") {
        name = event == "pst" ? L"Repairs" : L"Conversions";
        limit = 2;
    } else {
        return false;
    }
    if (!count || count > limit || (limit != 11 && count != 1))
        return false;
    struct Lock {
        HANDLE handle = CreateMutexW(nullptr, FALSE, L"Local\\OpenMailStudio.Support");
        bool held = false;
        ~Lock() {
            if (held)
                ReleaseMutex(handle);
            if (handle)
                CloseHandle(handle);
        }
    } lock;
    if (!lock.handle)
        return false;
    const auto wait = WaitForSingleObject(lock.handle, 50);
    lock.held = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    if (!lock.held)
        return false;
    auto read = [user](const wchar_t* key, DWORD& value) {
        DWORD size = sizeof(value);
        const auto rc = RegGetValueW(user, settings, key, RRF_RT_REG_DWORD, nullptr, &value, &size);
        return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND;
    };
    DWORD disabled = 0, value = 0;
    if (!read(L"Disabled", disabled) || disabled || !read(name, value) || value >= limit)
        return false;
    value = count >= limit - value ? limit : value + count;
    return RegSetKeyValueW(user, settings, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS &&
           value == limit;
}

inline bool disable(HKEY user) {
    constexpr DWORD yes = 1;
    return RegSetKeyValueW(user, settings, L"Disabled", REG_DWORD, &yes, sizeof(yes)) == ERROR_SUCCESS;
}
} // namespace openmailstudio::gui::support
