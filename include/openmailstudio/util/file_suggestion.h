#pragma once
#include <cwchar>
#include <string>
#include "openmailstudio/util/windows_filename.h"
namespace openmailstudio::util {
// Only suggest a leaf name. Never interpret a mail property's paths (including UNC,
// alternate streams and DOS device names) as a destination.
inline std::wstring file_suggestion(std::wstring s) {
    s.erase(0, s.find_last_of(L"\\/") + 1);
    for (auto& c : s)
        if (c < 32 || c == 127 || wcschr(L"<>:\"/\\|?*", c) || (c >= 0x202a && c <= 0x202e) ||
            (c >= 0x2066 && c <= 0x2069))
            c = L'_';
    while (!s.empty() && (s.back() == L'.' || s.back() == L' '))
        s.pop_back();
    if (s.size() > 180) {
        const auto dot = s.rfind(L'.');
        const auto ext = dot != s.npos && s.size() - dot <= 24 ? s.substr(dot) : L"";
        s.resize(180 - ext.size());
        if (s.back() >= 0xd800 && s.back() <= 0xdbff)
            s.pop_back();
        s += ext;
        while (!s.empty() && (s.back() == L'.' || s.back() == L' '))
            s.pop_back();
    }
    if (s.empty() || s.find_first_not_of(L' ') == s.find(L'.') || windows_device_name(s))
        s = L"attachment_" + s;
    return s;
}
} // namespace openmailstudio::util
