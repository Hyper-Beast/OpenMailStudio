#pragma once
#include <string>
#include <windows.h>

namespace openmailstudio::gui::native_controls {
inline std::wstring text(HWND w) {
    const int size = GetWindowTextLengthW(w);
    std::wstring s(static_cast<size_t>(size) + 1, L'\0');
    s.resize(GetWindowTextW(w, s.data(), size + 1));
    return s;
}
inline void caption(HWND w, const std::wstring& s) {
    SetWindowTextW(w, s.c_str());
}
} // namespace openmailstudio::gui::native_controls
