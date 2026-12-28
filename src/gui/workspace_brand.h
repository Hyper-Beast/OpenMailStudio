#pragma once
#include <string>
#include <string_view>

namespace openmailstudio::gui::ws {
inline constexpr wchar_t productName[] = L"OpenMailStudio";

// Keep the real source extension. A mailbox item has no separate filesystem name.
inline std::wstring readerTitle(std::wstring_view filename) {
    std::wstring out(filename);
    for (auto& ch : out)
        if (ch < 32 || (ch >= 0x7f && ch <= 0x9f) || (ch >= 0x2028 && ch <= 0x202e) ||
            (ch >= 0x2066 && ch <= 0x2069))
            ch = L' ';
    return out.empty() ? std::wstring(productName) : out;
}
} // namespace openmailstudio::gui::ws
