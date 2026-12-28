#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <windows.h>

#include "../cli/archive_worker.h"
#include "../cli/browse_worker.h"
#include "full_conversion.h"

namespace openmailstudio::gui::ws {
// Attachment bytes travel to the desktop or MCP host before the host decides
// whether they are for an internal scan, external open or save. Keep this pipe
// private to another instance of the installed executable.
inline bool private_browse_pipe() {
    ULONG input = 0, output = 0;
    if (!GetNamedPipeClientProcessId(GetStdHandle(STD_INPUT_HANDLE), &input) ||
        !GetNamedPipeServerProcessId(GetStdHandle(STD_OUTPUT_HANDLE), &output) || !input ||
        input != output || input == GetCurrentProcessId())
        return false;
    std::wstring self(32768, L'\0'), peer(self);
    const auto length = GetModuleFileNameW(nullptr, self.data(), DWORD(self.size()));
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, input);
    if (!process)
        return false;
    DWORD size = DWORD(peer.size());
    const bool read = QueryFullProcessImageNameW(process, 0, peer.data(), &size);
    CloseHandle(process);
    return read && length && length < self.size() && length == size &&
           CompareStringOrdinal(self.data(), length, peer.data(), size, TRUE) == CSTR_EQUAL;
}
// The parent supplies only the two commands emitted by BrowseHost/ProcessHost.
inline std::optional<int> internal_role(int argc, wchar_t** argv) {
    if (argc < 2 || !std::wstring_view(argv[1]).starts_with(L"--"))
        return {};
    const std::wstring_view role = argv[1];
    if (role == L"--archive-worker" && argc == 2)
        return cli::archive_worker();
    if (role == L"--browse-worker" && argc == 2)
        return cli::run_browse_worker();
    if (role != L"--events-json" || argc < 4 || argc > 6)
        return 2;
    // Accept only the flag order emitted by ProcessHost, including on resume.
    int next = 2;
    const bool compatibility = std::wstring_view(argv[next]) == L"--outlook-compatibility";
    if (compatibility)
        ++next;
    const bool resume = std::wstring_view(argv[next]) == L"--resume";
    if (resume)
        ++next;
    if (next + 2 != argc || std::wstring_view(argv[next]).starts_with(L"--") ||
        std::wstring_view(argv[next + 1]).starts_with(L"--"))
        return 2;
    return cli::run_full(argv[next], argv[next + 1], resume, {}, true, false, compatibility);
}
} // namespace openmailstudio::gui::ws
