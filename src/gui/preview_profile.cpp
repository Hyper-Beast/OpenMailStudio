#include "preview_profile.h"

#include <filesystem>
#include <sddl.h>
#include <vector>

namespace openmailstudio::gui {
namespace {
std::wstring extended(const std::wstring& path) {
    if (path.rfind(L"\\\\?\\", 0) == 0)
        return path;
    if (path.rfind(L"\\\\", 0) == 0)
        return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}
bool same_identity(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
}
// Retain every preflight handle until deletion. No path is reopened for deletion, and no
// already-checked directory can be renamed or changed into a reparse point during traversal.
struct CleanupHandles {
    std::vector<HANDLE> values;
    ~CleanupHandles() {
        for (auto handle : values)
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
    }
};
HANDLE open_cleanup(const std::wstring& path) {
    return CreateFileW(extended(path).c_str(), DELETE | FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                       FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}
PreviewCleanup pin_tree(const std::wstring& path, HANDLE handle, CleanupHandles& handles,
                        unsigned depth = 0) {
    if (depth > 64 || handles.values.size() > 100000)
        return PreviewCleanup::unsafe;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info))
        return PreviewCleanup::failed;
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        return PreviewCleanup::unsafe;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        // Do not change shared hard-link metadata just to force deletion.
        return (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? PreviewCleanup::failed
                                                                 : PreviewCleanup::removed;
    WIN32_FIND_DATAW data{};
    auto find = FindFirstFileW(extended(path + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? PreviewCleanup::removed
                                                      : PreviewCleanup::failed;
    }
    auto result = PreviewCleanup::removed;
    do {
        if (std::wstring(data.cFileName) == L"." || std::wstring(data.cFileName) == L"..")
            continue;
        auto child_path = path + L"\\" + data.cFileName;
        auto child = open_cleanup(child_path);
        if (child == INVALID_HANDLE_VALUE) {
            result = PreviewCleanup::failed;
            break;
        }
        handles.values.push_back(child);
        result = pin_tree(child_path, child, handles, depth + 1);
        if (result != PreviewCleanup::removed)
            break;
    } while (FindNextFileW(find, &data));
    if (result == PreviewCleanup::removed && GetLastError() != ERROR_NO_MORE_FILES)
        result = PreviewCleanup::failed;
    FindClose(find);
    return result;
}
} // namespace
std::unique_ptr<PreviewProfile> PreviewProfile::create(const std::wstring& parent) {
    std::error_code error;
    auto root = std::filesystem::canonical(parent, error);
    if (error || !root.is_absolute() || !std::filesystem::is_directory(root, error) || error)
        return {};
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<uint8_t> user(size);
    bool obtained = size && GetTokenInformation(token, TokenUser, user.data(), size, &size);
    CloseHandle(token);
    if (!obtained)
        return {};
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid))
        return {};
    auto sddl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + std::wstring(sid) + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                              &descriptor, nullptr))
        return {};
    GUID id{};
    wchar_t guid[40]{};
    auto valid = SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, guid, 40);
    auto profile = std::unique_ptr<PreviewProfile>(new PreviewProfile());
    profile->path_ = (root / guid).wstring();
    // The generated GUID is exactly one child of the resolved, explicitly supplied root.
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    bool created = valid && CreateDirectoryW(extended(profile->path_).c_str(), &security);
    LocalFree(descriptor);
    if (!created)
        return {};
    // CreateFileW exempts attribute-only access from sharing restrictions. Directory-list
    // access is needed for omission of FILE_SHARE_DELETE to prevent path substitution.
    profile->directory_ =
        CreateFileW(extended(profile->path_).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (profile->directory_ == INVALID_HANDLE_VALUE ||
        !GetFileInformationByHandle(profile->directory_, &profile->identity_) ||
        (profile->identity_.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return {}; // Retain rather than remove a path whose identity could not be pinned.
    return profile;
}
PreviewProfile::~PreviewProfile() {
    if (browser_)
        CloseHandle(browser_);
    if (directory_ != INVALID_HANDLE_VALUE)
        CloseHandle(directory_);
}
bool PreviewProfile::bind_browser(DWORD process_id) {
    if (browser_ || removed_ || !process_id)
        return false;
    browser_ = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id);
    return browser_ != nullptr;
}
PreviewCleanup PreviewProfile::cleanup(const std::function<void()>& before_repin,
                                       const std::function<void()>& after_pin, bool empty_only) {
    if (removed_)
        return PreviewCleanup::removed;
    if (browser_ && WaitForSingleObject(browser_, 0) != WAIT_OBJECT_0)
        return PreviewCleanup::busy;
    if (directory_ == INVALID_HANDLE_VALUE)
        directory_ =
            CreateFileW(extended(path_).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (directory_ == INVALID_HANDLE_VALUE)
        return PreviewCleanup::unsafe;
    BY_HANDLE_FILE_INFORMATION actual{};
    BY_HANDLE_FILE_INFORMATION named{};
    auto named_handle =
        CreateFileW(extended(path_).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    bool same_path = named_handle != INVALID_HANDLE_VALUE &&
                     GetFileInformationByHandle(named_handle, &named) &&
                     named.dwVolumeSerialNumber == identity_.dwVolumeSerialNumber &&
                     named.nFileIndexHigh == identity_.nFileIndexHigh &&
                     named.nFileIndexLow == identity_.nFileIndexLow;
    if (named_handle != INVALID_HANDLE_VALUE)
        CloseHandle(named_handle);
    if (!same_path || !GetFileInformationByHandle(directory_, &actual) ||
        !same_identity(actual, identity_) ||
        (actual.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return PreviewCleanup::unsafe;
    // Upgrade the lifetime pin to DELETE access only after the browser collection exits.
    // The old pin cannot share DELETE, so recheck the created identity after this transition.
    CloseHandle(directory_);
    directory_ = INVALID_HANDLE_VALUE;
    if (before_repin)
        before_repin();
    CleanupHandles handles;
    auto root = open_cleanup(path_);
    if (root == INVALID_HANDLE_VALUE)
        return PreviewCleanup::failed;
    handles.values.push_back(root);
    if (!GetFileInformationByHandle(root, &actual) || !same_identity(actual, identity_) ||
        (actual.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return PreviewCleanup::unsafe;
    auto checked = empty_only ? PreviewCleanup::removed : pin_tree(path_, root, handles);
    if (checked != PreviewCleanup::removed)
        return checked;
    if (after_pin)
        after_pin();
    // SetFileInformationByHandle/FileDispositionInfo requires DELETE access. Mark each
    // pinned object, then close it in postorder; never release a pin and delete by pathname.
    FILE_DISPOSITION_INFO disposition{TRUE};
    for (auto it = handles.values.rbegin(); it != handles.values.rend(); ++it) {
        if (!SetFileInformationByHandle(*it, FileDispositionInfo, &disposition,
                                        sizeof(disposition)))
            return PreviewCleanup::failed;
        CloseHandle(*it);
        *it = INVALID_HANDLE_VALUE;
    }
    removed_ = true;
    return PreviewCleanup::removed;
}
} // namespace openmailstudio::gui
