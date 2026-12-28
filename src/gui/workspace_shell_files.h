#pragma once
#include <functional>
#include <map>
#include <vector>

#include "openmailstudio/util/value_spool.h"

#include "preview_profile.h"

namespace openmailstudio::gui::ws {
bool can_open_attachment(const std::wstring& name);
class ShellFiles {
  public:
    // The suffix is the only input to the Windows icon lookup.
    const std::string& icon(const std::wstring& name);
    using Launch = const char* (*)(HWND, const std::wstring&);
    using Reader = std::function<bool(const std::wstring&, std::shared_ptr<void>)>;
    static const char* system_open(HWND, const std::wstring&);
    const char* open(HWND owner, const std::wstring& name, const util::ByteSource& bytes,
                     Launch launch = system_open, const Reader& reader = {});
    ~ShellFiles();

  private:
    struct Copy {
        std::unique_ptr<PreviewProfile> directory;
        std::wstring path, diskPath;
        BY_HANDLE_FILE_INFORMATION identity{};
        HANDLE pending = INVALID_HANDLE_VALUE;
        ~Copy();
    };
    std::map<std::wstring, std::string> icons;
    std::vector<std::unique_ptr<Copy>> copies;
    size_t nextCopy = 0;
    void reap_missing_copies();
};
// Returns "ok", "dismissed" or "error", independently of the caller's selection epoch.
const char* choose_attachment_folder(HWND, std::wstring&);
} // namespace openmailstudio::gui::ws
