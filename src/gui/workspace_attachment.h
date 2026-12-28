#pragma once
#include <algorithm>
#include <commdlg.h>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

#include "openmailstudio/util/value_spool.h"
#include "openmailstudio/util/output_directory.h"
#include "openmailstudio/util/pending_output.h"

#include "../../include/openmailstudio/util/file_suggestion.h"
#include "workspace_subject.h"

namespace openmailstudio::gui::ws {
using util::file_suggestion;
// Subject is text, not a path: remove forbidden characters without discarding path-like words.
inline std::wstring mail_file_suggestion(std::wstring_view raw, bool msgFile = false) {
    std::wstring subject(display_subject(raw));
    subject.erase(std::remove_if(subject.begin(), subject.end(),
                                 [](wchar_t c) {
                                     return c < 32 || c == 127 || wcschr(L"<>:\"/\\|?*", c) ||
                                            (c >= 0x202a && c <= 0x202e) ||
                                            (c >= 0x2066 && c <= 0x2069);
                                 }),
                  subject.end());
    subject.erase(0, subject.find_first_not_of(L' '));
    if (subject.size() > 180) {
        subject.resize(180);
        if (subject.back() >= 0xd800 && subject.back() <= 0xdbff)
            subject.pop_back();
    }
    while (!subject.empty() && (subject.back() == L'.' || subject.back() == L' '))
        subject.pop_back();
    if (subject.empty())
        subject = L"message";
    else if (file_suggestion(subject) != subject)
        subject = L"message_" + subject; // Reserved Windows device stem.
    return subject + (msgFile ? L".msg" : L".eml");
}
// Shell copies are private until tagged. Other files are visible only after publication.
inline const char* write_attachment(const wchar_t* path, const util::ByteSource& bytes,
                                    HANDLE* retained = nullptr,
                                    const util::OutputDirectory* batch = nullptr) {
    if (retained)
        *retained = INVALID_HANDLE_VALUE;
    if (!path || std::wstring_view(path).starts_with(L"\\\\.\\"))
        return "error";
    auto output = util::output_location(path);
    if (!output.ok()) return "error";
    auto& target = output.value();
    if (batch && !batch->matches(target.parent))
        return "error";
    auto status = [](DWORD err) {
        return err == ERROR_SUCCESS ? "ok" :
               err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS ? "exists" : "error";
    };
    util::PendingOutput pending;
    if (retained) {
        pending.h = CreateFileW(target.path.c_str(), GENERIC_WRITE | DELETE,
                                FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (pending.h == INVALID_HANDLE_VALUE) return status(GetLastError());
    } else {
        if (GetFileAttributesW(target.path.c_str()) != INVALID_FILE_ATTRIBUTES) return "exists";
        if (!pending.open(target.parent.path())) return "error";
    }
    HANDLE h = pending.h;
    bool ok = GetFileType(h) == FILE_TYPE_DISK;
    std::vector<uint8_t> block(32768);
    for (uint64_t offset = 0; ok && offset < bytes.size();) {
        DWORD n = DWORD(std::min<uint64_t>(bytes.size() - offset, block.size())), written = 0;
        ok = bytes.read_at(offset, block.data(), n).ok() &&
             WriteFile(h, block.data(), n, &written, nullptr) && written == n;
        offset += n;
    }
    ok = ok && FlushFileBuffers(h);
    if (!ok) return "error";
    // Temporary shell copies keep ownership until their zone and identity are
    // ready. The caller can delete through this handle on any preparation failure.
    if (retained) {
        *retained = h;
        pending.h = INVALID_HANDLE_VALUE;
        return "ok";
    }
    if (!util::same_output(path, target.path, target.parent))
        return "error";
    return status(pending.publish_to(target.path));
}

inline std::wstring attachment_extension(const std::wstring& name) {
    auto p = name.find_last_of(L'.');
    if (p == name.npos || name.size() - p > 16 || p + 1 == name.size())
        return {};
    auto ext = name.substr(p);
    for (size_t i = 1; i < ext.size(); ++i) {
        auto& c = ext[i];
        if (c >= L'A' && c <= L'Z')
            c += L'a' - L'A';
        else if (!(c >= L'a' && c <= L'z') && !(c >= L'0' && c <= L'9'))
            return {};
    }
    return ext;
}
// Never replace an existing file, even if two attachments have the same name or a
// different process creates the intended destination after the folder picker returns.
inline bool save_batch_entry(const util::OutputDirectory& directory, const std::wstring& name,
                             const util::ByteSource& bytes) {
    const std::filesystem::path folder(directory.selected());
    std::filesystem::path leaf = file_suggestion(name);
    for (unsigned i = 0; i < 1000; ++i) {
        auto unique = i ? leaf.stem().wstring() + L" (" + std::to_wstring(i + 1) + L")" +
                              leaf.extension().wstring()
                        : leaf.wstring();
        auto result = std::string_view(
            write_attachment((folder / unique).c_str(), bytes, nullptr, &directory));
        if (result != "exists")
            return result == "ok";
    }
    return false;
}
} // namespace openmailstudio::gui::ws
