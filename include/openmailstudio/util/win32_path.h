#pragma once
#include <filesystem>
#include <string>

namespace openmailstudio::util {
// Keep ordinary paths in requests and receipts. Only qualify absolute drive
// paths at the I/O boundary. CreateDirectoryW reserves 12 characters below
// MAX_PATH, so directory operations need this before the 260-character limit.
inline std::wstring win32_path(const std::wstring& path) {
    if (path.size() < 248 || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/') ||
        !((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')))
        return path;
    return L"\\\\?\\" + std::filesystem::path(path).lexically_normal().make_preferred().wstring();
}
} // namespace openmailstudio::util
