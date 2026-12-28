#pragma once
#include "native_control_text.h"

namespace openmailstudio::gui::wizard_detail {
inline constexpr COLORREF kBackground = RGB(245, 247, 251), kInk = RGB(27, 40, 60),
                          kMuted = RGB(76, 92, 115), kAccent = RGB(39, 83, 194),
                          kLine = RGB(214, 222, 234), kTint = RGB(240, 245, 255);
inline constexpr COLORREF kMetricFill = RGB(247, 249, 253);
inline bool exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
inline std::wstring absolute(const std::wstring& s) {
    if (s.empty())
        return {};
    DWORD n = GetFullPathNameW(s.c_str(), 0, nullptr, nullptr);
    if (!n)
        return {};
    std::wstring out(n, L'\0');
    n = GetFullPathNameW(s.c_str(), n, out.data(), nullptr);
    if (!n || n >= out.size())
        return {};
    out.resize(n);
    return out;
}
} // namespace openmailstudio::gui::wizard_detail
