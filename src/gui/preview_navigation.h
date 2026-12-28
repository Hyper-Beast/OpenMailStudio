#pragma once
#include <string_view>

namespace openmailstudio::gui {
inline bool allow_preview_navigation(std::wstring_view uri, std::wstring_view document,
                                     bool idle, bool& pending) {
    // Clear() queues about:blank. Its NavigationStarting can arrive after the
    // next document has been requested. Only that document consumes its grant.
    if (uri == L"about:blank")
        return idle;
    if (!pending || document.empty() || uri != document)
        return false;
    pending = false;
    return true;
}
} // namespace openmailstudio::gui
