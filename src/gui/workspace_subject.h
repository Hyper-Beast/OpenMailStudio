#pragma once
#include <string_view>

namespace openmailstudio::gui::ws {
// MS-PST 2.5.3.1.1.1: a subject can start with U+0001 and a prefix-length code unit.
inline std::wstring_view display_subject(std::wstring_view raw) {
    return raw.size() >= 2 && raw.front() == 1 ? raw.substr(2) : raw;
}
} // namespace openmailstudio::gui::ws
