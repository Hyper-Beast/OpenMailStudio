#pragma once
#include <algorithm>
#include <filesystem>
#include <vector>
#include <windows.h>
#include <objbase.h>

namespace openmailstudio::util {
// A private sibling stays open throughout publication. Never delete by name,
// never replace a destination, and never reopen a partially written file.
class PendingOutput {
    bool automatic_ = false;
    bool published_ = false;
  public:
    HANDLE h = INVALID_HANDLE_VALUE;
    PendingOutput() = default;
    PendingOutput(const PendingOutput&) = delete;
    PendingOutput& operator=(const PendingOutput&) = delete;
    ~PendingOutput() { close(); }
    void close() noexcept {
        if (h == INVALID_HANDLE_VALUE) return;
        if (!published_) {
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
    bool create(const std::filesystem::path& path) {
        if (h != INVALID_HANDLE_VALUE) return false;
        published_ = false;
        h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        // Check the disposition operation on an empty file before writing any data.
        FILE_DISPOSITION_INFO_EX deleting{0x09}; // ON_CLOSE | DELETE
        automatic_ = SetFileInformationByHandle(h, FileDispositionInfoEx, &deleting,
                                                sizeof(deleting)) != 0;
        if (automatic_) return true;
        const DWORD error = GetLastError();
        close();
        if (error != ERROR_NOT_SUPPORTED && error != ERROR_INVALID_PARAMETER &&
            error != ERROR_INVALID_FUNCTION && error != ERROR_CALL_NOT_IMPLEMENTED) {
            SetLastError(error);
            return false;
        }
        // Older volumes keep the same handle-based rename and explicit error cleanup.
        // A hard crash here may leave a random .tmp but cannot expose partial output.
        h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE;
    }
    bool open(const std::filesystem::path& parent) {
        GUID id{};
        wchar_t name[40]{};
        return SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40) &&
               create(parent / (L".OpenMailStudio-" + std::wstring(name) + L".tmp"));
    }
    // The caller flushes once before attempting one or more unique names.
    DWORD publish_to(const std::wstring& path) {
        if (published_ || h == INVALID_HANDLE_VALUE) return ERROR_INVALID_HANDLE;
        if (path.size() > 32760) return ERROR_FILENAME_EXCED_RANGE;
        std::vector<unsigned char> buf(sizeof(FILE_RENAME_INFO) + path.size() * sizeof(wchar_t));
        auto info = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
        info->ReplaceIfExists = FALSE;
        info->FileNameLength = DWORD(path.size() * sizeof(wchar_t));
        std::copy(path.begin(), path.end(), info->FileName);
        if (!SetFileInformationByHandle(h, FileRenameInfo, info, DWORD(buf.size())))
            return GetLastError();
        FILE_DISPOSITION_INFO_EX keep{0x08}; // ON_CLOSE without DELETE
        if (automatic_ && !SetFileInformationByHandle(h, FileDispositionInfoEx, &keep, sizeof(keep))) {
            const auto error = GetLastError();
            close(); // The rename succeeded. This is never a retryable name collision.
            return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS
                       ? ERROR_WRITE_FAULT : error;
        }
        published_ = true;
        return ERROR_SUCCESS;
    }
};
} // namespace openmailstudio::util
