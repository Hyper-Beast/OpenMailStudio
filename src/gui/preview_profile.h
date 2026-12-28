#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace openmailstudio::gui {
enum class PreviewCleanup { removed, busy, unsafe, failed };
// A new user-only directory for an optional renderer. Never adopts/deletes an existing
// profile. Crashes or failed cleanup retain the directory; the source mailbox is unrelated.
class PreviewProfile {
  public:
    static std::unique_ptr<PreviewProfile> create(const std::wstring& parent);
    ~PreviewProfile();
    const std::wstring& path() const { return path_; }
    bool bind_browser(DWORD process_id);
    // Optional test seams at the handle transition and after preflight; normally empty.
    PreviewCleanup cleanup(const std::function<void()>& before_repin = {},
                           const std::function<void()>& after_pin = {}, bool empty_only = false);

  private:
    PreviewProfile() = default;
    std::wstring path_;
    HANDLE directory_ = INVALID_HANDLE_VALUE, browser_ = nullptr;
    BY_HANDLE_FILE_INFORMATION identity_{};
    bool removed_ = false;
};
} // namespace openmailstudio::gui
