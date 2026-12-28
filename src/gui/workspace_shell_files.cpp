#include "workspace_shell_files.h"

#include <algorithm>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>

#include "workspace_attachment.h"

namespace openmailstudio::gui::ws {
using Microsoft::WRL::ComPtr;
namespace {
std::string shell_icon(const std::wstring& ext) {
    SHFILEINFOW info{};
    if (!SHGetFileInfoW((L"file" + ext).c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                        SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) ||
        !info.hIcon)
        return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    auto hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = factory->CreateBitmapFromHICON(info.hIcon, &bitmap);
    DestroyIcon(info.hIcon);
    if (FAILED(hr))
        return {};
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
        FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(enc->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->WriteSource(bitmap.Get(), nullptr)) || FAILED(frame->Commit()) ||
        FAILED(enc->Commit()))
        return {};
    STATSTG stat{};
    HGLOBAL mem{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || !stat.cbSize.QuadPart ||
        stat.cbSize.QuadPart > 16384 || FAILED(GetHGlobalFromStream(stream.Get(), &mem)))
        return {};
    auto data = static_cast<const BYTE*>(GlobalLock(mem));
    if (!data)
        return {};
    DWORD size = 1 + 4 * ((stat.cbSize.LowPart + 2) / 3);
    std::string b64(size, '\0');
    bool ok = CryptBinaryToStringA(data, stat.cbSize.LowPart,
                                   CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &size);
    GlobalUnlock(mem);
    if (!ok)
        return {};
    b64.resize(size);
    return "data:image/png;base64," + b64;
}
bool tag_download(const std::wstring& path) {
    HANDLE h = CreateFileW((path + L":Zone.Identifier").c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           CREATE_NEW, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    constexpr char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD n = 0;
    bool ok = WriteFile(h, zone, sizeof(zone) - 1, &n, nullptr) && n == sizeof(zone) - 1;
    return CloseHandle(h) && ok;
}
enum class AttachmentTarget { saveOnly, reader, shell };
AttachmentTarget attachment_target(const std::wstring& name) {
    if (name.empty() || file_suggestion(name) != name)
        return AttachmentTarget::saveOnly;
    const auto dot = name.rfind(L'.');
    if (dot == name.npos)
        return AttachmentTarget::saveOnly;
    const auto ext = name.c_str() + dot;
    // Windows may associate these files with this executable and start a second workspace.
    if (!_wcsicmp(ext, L".msg") || !_wcsicmp(ext, L".eml"))
        return AttachmentTarget::reader;
    // AssocIsDangerous expects the association (".ext"), not the filename.
    return AssocIsDangerous(ext) ? AttachmentTarget::saveOnly : AttachmentTarget::shell;
}
} // namespace
bool can_open_attachment(const std::wstring& name) {
    return attachment_target(name) != AttachmentTarget::saveOnly;
}
const std::string& ShellFiles::icon(const std::wstring& name) {
    auto ext = attachment_extension(name);
    if (auto it = icons.find(ext); it != icons.end())
        return it->second;
    if (icons.size() >= 128)
        icons.clear();
    return icons.emplace(ext, shell_icon(ext)).first->second;
}
ShellFiles::Copy::~Copy() {
    if (!directory)
        return;
    HANDLE h = pending;
    if (h != INVALID_HANDLE_VALUE) {
        // Still preparing: this is our CREATE_NEW handle, so no pathname or
        // identity lookup is needed to remove it on failure.
        FILE_DISPOSITION_INFO remove{TRUE};
        SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof(remove));
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    } else
        h = CreateFileW(diskPath.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
                        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION now{};
        if (GetFileInformationByHandle(h, &now) &&
            !(now.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            now.dwVolumeSerialNumber == identity.dwVolumeSerialNumber &&
            now.nFileIndexHigh == identity.nFileIndexHigh &&
            now.nFileIndexLow == identity.nFileIndexLow &&
            now.nFileSizeHigh == identity.nFileSizeHigh &&
            now.nFileSizeLow == identity.nFileSizeLow &&
            CompareFileTime(&now.ftLastWriteTime, &identity.ftLastWriteTime) == 0) {
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(h);
    }
    // Never delete a file created/changed by the external application.
    directory->cleanup({}, {}, true);
}
ShellFiles::~ShellFiles() = default;
void ShellFiles::reap_missing_copies() {
    // A receiving app may move or remove its input. Bound the work per
    // handoff even when many other apps still need their temporary files.
    auto checks = std::min<size_t>(copies.size(), 8);
    for (size_t i = 0; i < checks; ++i) {
        if (nextCopy == copies.size())
            nextCopy = 0;
        auto& copy = copies[nextCopy];
        if (GetFileAttributesW(copy->diskPath.c_str()) != INVALID_FILE_ATTRIBUTES ||
            GetLastError() != ERROR_FILE_NOT_FOUND) {
            ++nextCopy;
            continue;
        }
        // Never reopen a missing name for deletion. Only retire the pinned
        // directory if it is still ours and empty.
        copy->directory->cleanup({}, {}, true);
        copy->directory.reset();
        std::swap(copy, copies.back());
        copies.pop_back();
    }
}
const char* ShellFiles::system_open(HWND owner, const std::wstring& path) {
    SHELLEXECUTEINFOW s{sizeof(s)};
    s.hwnd = owner;
    s.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    s.lpFile = path.c_str();
    s.nShow = SW_SHOWNORMAL; // Null verb: same default action as Explorer.
    if (ShellExecuteExW(&s))
        return "ok";
    auto err = GetLastError();
    if (err == ERROR_CANCELLED)
        return "dismissed";
    return err == ERROR_NO_ASSOCIATION ? "no_association" : "open_failed";
}
const char* ShellFiles::open(HWND owner, const std::wstring& name, const util::ByteSource& bytes,
                             Launch launch, const Reader& reader) {
    const auto destination = attachment_target(name);
    if (destination == AttachmentTarget::saveOnly ||
        (destination == AttachmentTarget::reader ? !reader : !launch))
        return "save_only";
    // Prefer the user-profile NTFS temp directory so the file can keep its Internet zone
    // even when the machine's general scratch directory is on a different volume.
    PWSTR local = nullptr;
    std::wstring temp;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        temp = (std::filesystem::path(local) / L"Temp").wstring();
        CoTaskMemFree(local);
    }
    auto copy = std::make_unique<Copy>();
    if (!temp.empty())
        copy->directory = PreviewProfile::create(temp);
    if (!copy->directory) {
        std::vector<wchar_t> pathStorage(32768);
        auto* fallback = pathStorage.data();
        auto n = GetTempPathW(32768, fallback);
        if (n && n < 32768)
            copy->directory = PreviewProfile::create(fallback);
    }
    if (!copy->directory)
        return "open_failed";
    copy->path = (std::filesystem::path(copy->directory->path()) / name).wstring();
    auto target = util::output_location(copy->path);
    if (!target.ok()) return "open_failed";
    copy->diskPath = target.value().path;
    if (std::string_view(write_attachment(copy->diskPath.c_str(), bytes, &copy->pending)) != "ok")
        return "open_failed";
    // Capture identity after writing the zone (which can change LastWriteTime). Do not
    // give an unmarked file to the shell if the volume cannot store the stream.
    if (!tag_download(copy->diskPath))
        return "open_failed";
    // Reopen the same object, keeping a DELETE handle even if metadata reads fail.
    // Close the writer before reading LastWriteTime so its final update is visible.
    HANDLE h = ReOpenFile(copy->pending, DELETE | FILE_READ_ATTRIBUTES,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          FILE_FLAG_OPEN_REPARSE_POINT);
    if (h == INVALID_HANDLE_VALUE)
        return "open_failed";
    CloseHandle(copy->pending);
    copy->pending = h;
    if (!GetFileInformationByHandle(h, &copy->identity) ||
        (copy->identity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return "open_failed";
    CloseHandle(std::exchange(copy->pending, INVALID_HANDLE_VALUE));
    if (destination == AttachmentTarget::reader) {
        std::shared_ptr<Copy> held = std::move(copy);
        return reader(held->path, held) ? "ok" : "open_failed";
    }
    reap_missing_copies();
    auto result = launch(owner, copy->path);
    if (std::string_view(result) == "ok")
        copies.push_back(std::move(copy));
    return result;
}
const char* choose_attachment_folder(HWND owner, std::wstring& path) {
    ComPtr<IFileOpenDialog> dialog;
    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))) ||
        FAILED(dialog->GetOptions(&flags)) ||
        FAILED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                                  FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT | FOS_NOCHANGEDIR)))
        return "error";
    auto hr = dialog->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return "dismissed";
    ComPtr<IShellItem> item;
    PWSTR raw = nullptr;
    if (FAILED(hr) || FAILED(dialog->GetResult(&item)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)))
        return "error";
    path = raw;
    CoTaskMemFree(raw);
    return "ok";
}
} // namespace openmailstudio::gui::ws
