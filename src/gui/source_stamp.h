#pragma once
#include <array>
#include <optional>
#include <string>
#include <windows.h>

#include "openmailstudio/util/win32_path.h"

namespace openmailstudio::gui {
// For validating cached metadata only. Content reads still use the reader's
// snapshot. A restored backup can have the same file ID, length and write time.
struct SourceStamp {
    std::array<DWORD, 7> file;
    LONGLONG change = 0;
    bool operator==(const SourceStamp&) const = default;

    static std::optional<SourceStamp> read(const std::wstring& path, bool resolveLink = false) {
        return inspect(path, resolveLink, GENERIC_READ, FILE_SHARE_READ);
    }
    static std::optional<SourceStamp> metadata(const std::wstring& path, bool resolveLink = false) {
        return inspect(path, resolveLink, FILE_READ_ATTRIBUTES,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    }

  private:
    static std::optional<SourceStamp> inspect(const std::wstring& path, bool resolveLink,
                                              DWORD access, DWORD sharing) {
        HANDLE h = CreateFileW(util::win32_path(path).c_str(), access, sharing, nullptr, OPEN_EXISTING,
                               resolveLink ? 0 : FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return {};
        BY_HANDLE_FILE_INFORMATION info{};
        FILE_BASIC_INFO basic{};
        wchar_t fs[32]{};
        const bool ok =
            GetFileInformationByHandle(h, &info) &&
            !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
        // Avoid treating a second copy of the last-write time as an independent
        // change indicator on volumes without a reliable change timestamp.
        const bool tracked =
            ok && GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)) &&
            GetVolumeInformationByHandleW(h, nullptr, 0, nullptr, nullptr, nullptr, fs, 32) &&
            (!_wcsicmp(fs, L"NTFS") || !_wcsicmp(fs, L"ReFS"));
        CloseHandle(h);
        if (!ok)
            return {};
        return SourceStamp{{info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow,
                            info.nFileSizeHigh, info.nFileSizeLow,
                            info.ftLastWriteTime.dwHighDateTime,
                            info.ftLastWriteTime.dwLowDateTime},
                           tracked ? basic.ChangeTime.QuadPart : 0};
    }
};
} // namespace openmailstudio::gui
