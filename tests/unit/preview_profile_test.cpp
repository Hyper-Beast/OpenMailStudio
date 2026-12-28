#include <aclapi.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sddl.h>
#include <winioctl.h>

#include "../../src/gui/preview_profile.h"
#include "test_support.h"

namespace gui = openmailstudio::gui;
namespace fs = std::filesystem;
namespace {
DWORD junction(const fs::path& link, const fs::path& target) {
    // Official REPARSE_DATA_BUFFER MountPointReparseBuffer and FSCTL_SET_REPARSE_POINT.
    // Byte lengths exclude terminators; offsets are relative to PathBuffer. This creates
    // only a test junction inside the newly owned profile, pointing to an owned canary dir.
    auto print = fs::canonical(target).make_preferred().wstring();
    auto substitute = L"\\??\\" + print;
    auto substitute_bytes = substitute.size() * sizeof(wchar_t),
         print_bytes = print.size() * sizeof(wchar_t);
    size_t path_bytes = substitute_bytes + print_bytes + 2 * sizeof(wchar_t);
    if (16 + path_bytes > MAXIMUM_REPARSE_DATA_BUFFER_SIZE)
        return ERROR_FILENAME_EXCED_RANGE;
    std::vector<uint8_t> data(16 + path_bytes, 0);
    auto put16 = [&](size_t at, size_t value) {
        data[at] = static_cast<uint8_t>(value);
        data[at + 1] = static_cast<uint8_t>(value >> 8);
    };
    for (unsigned n = 0; n < 4; ++n)
        data[n] = static_cast<uint8_t>(IO_REPARSE_TAG_MOUNT_POINT >> (8 * n));
    put16(4, 8 + path_bytes);
    put16(8, 0);
    put16(10, substitute_bytes);
    put16(12, substitute_bytes + sizeof(wchar_t));
    put16(14, print_bytes);
    std::memcpy(data.data() + 16, substitute.data(), substitute_bytes);
    std::memcpy(data.data() + 16 + substitute_bytes + sizeof(wchar_t), print.data(), print_bytes);
    auto directory =
        CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE)
        return GetLastError();
    DWORD returned = 0;
    auto ok = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, data.data(),
                              static_cast<DWORD>(data.size()), nullptr, 0, &returned, nullptr);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(directory);
    return error;
}
} // namespace
int wmain(int argc, wchar_t** argv) try {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc == 3 && std::wstring(argv[1]) == L"--child") {
        HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, argv[2]);
        if (!event)
            return 2;
        auto waited = WaitForSingleObject(event, 10000);
        CloseHandle(event);
        return waited == WAIT_OBJECT_0 ? 0 : 2;
    }
    auto parent = fs::path(OPENMAILSTUDIO_FIXTURE_DIR) /
                  (L"preview-profile-" + std::to_wstring(GetCurrentProcessId()));
    TEST_CHECK(fs::create_directory(parent));
    auto profile = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(profile != nullptr);
    if (!profile)
        return 1;
    auto path = fs::path(profile->path());
    TEST_CHECK(path.parent_path() == fs::canonical(parent));
    // Root and child DACLs must not inherit broader permissions from the caller's parent.
    TEST_CHECK(fs::create_directory(path / L"child"));
    std::ofstream(path / L"child" / L"private.txt") << "synthetic private preview data";
    HANDLE current_token = nullptr;
    TEST_CHECK(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current_token));
    DWORD token_size = 0;
    GetTokenInformation(current_token, TokenUser, nullptr, 0, &token_size);
    std::vector<uint8_t> token_user(token_size);
    TEST_CHECK(
        GetTokenInformation(current_token, TokenUser, token_user.data(), token_size, &token_size));
    auto user_sid = reinterpret_cast<TOKEN_USER*>(token_user.data())->User.Sid;
    CloseHandle(current_token);
    for (const auto& object : {path, path / L"child", path / L"child" / L"private.txt"}) {
        PACL dacl = nullptr;
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        auto result =
            GetNamedSecurityInfoW(object.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                  nullptr, nullptr, &dacl, nullptr, &descriptor);
        TEST_CHECK(result == ERROR_SUCCESS && dacl && dacl->AceCount == 2);
        if (result == ERROR_SUCCESS && dacl) {
            if (object == path) {
                SECURITY_DESCRIPTOR_CONTROL control{};
                DWORD revision = 0;
                TEST_CHECK(GetSecurityDescriptorControl(descriptor, &control, &revision));
                TEST_CHECK(control & SE_DACL_PROTECTED);
            }
            for (DWORD i = 0; i < dacl->AceCount; ++i) {
                void* raw = nullptr;
                TEST_CHECK(GetAce(dacl, i, &raw));
                if (!raw)
                    continue;
                auto ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
                TEST_CHECK(ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
                LPWSTR sid = nullptr;
                TEST_CHECK(ConvertSidToStringSidW(&ace->SidStart, &sid));
                if (sid) {
                    auto value = std::wstring(sid);
                    TEST_CHECK(value == L"S-1-5-18" || EqualSid(&ace->SidStart, user_sid));
                    LocalFree(sid);
                }
            }
        }
        LocalFree(descriptor);
    }
    TEST_CHECK(!MoveFileExW(path.c_str(), (parent / L"substituted").c_str(), 0));
    auto foreign = parent / L"foreign.txt";
    std::ofstream(foreign) << "foreign canary";
    TEST_CHECK(CreateHardLinkW((path / L"hardlink.txt").c_str(), foreign.c_str(), nullptr));
    std::vector<wchar_t> module(32768);
    const auto module_length =
        GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    TEST_CHECK(module_length && module_length < module.size());
    if (!module_length || module_length >= module.size())
        return 1;
    auto event_name = L"Local\\OpenMailStudioPreviewTest" + std::to_wstring(GetCurrentProcessId());
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, event_name.c_str());
    TEST_CHECK(event != nullptr);
    auto command = L"\"" + std::wstring(module.data()) + L"\" --child " + event_name;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    auto started = CreateProcessW(module.data(), command.data(), nullptr, nullptr, FALSE,
                                  CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    TEST_CHECK(started);
    if (started) {
        TEST_CHECK(profile->bind_browser(process.dwProcessId));
        TEST_CHECK(!profile->bind_browser(process.dwProcessId));
        TEST_CHECK(profile->cleanup() == gui::PreviewCleanup::busy);
        TEST_CHECK(fs::exists(path / L"child" / L"private.txt"));
        SetEvent(event);
        TEST_CHECK(WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(event);
    TEST_CHECK(profile->cleanup() == gui::PreviewCleanup::removed);
    TEST_CHECK(profile->cleanup() == gui::PreviewCleanup::removed);
    TEST_CHECK(!fs::exists(path) && fs::exists(foreign));
    std::ifstream input(foreign);
    std::string canary;
    std::getline(input, canary);
    TEST_CHECK(canary == "foreign canary");
    input.close();
    profile.reset();
    // A busy file is retained, and an explicit retry can remove the same owned directory.
    auto locked = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(locked != nullptr);
    if (locked) {
        auto file = fs::path(locked->path()) / L"locked.txt";
        std::ofstream(file) << "synthetic locked cache";
        auto handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        TEST_CHECK(handle != INVALID_HANDLE_VALUE);
        TEST_CHECK(locked->cleanup() == gui::PreviewCleanup::failed);
        TEST_CHECK(fs::exists(file) && fs::exists(foreign));
        CloseHandle(handle);
        TEST_CHECK(locked->cleanup() == gui::PreviewCleanup::removed);
    }
    auto links = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(links != nullptr);
    if (links) {
        auto link = fs::path(links->path()) / L"foreign-link";
        if (CreateSymbolicLinkW(link.c_str(), parent.c_str(),
                                SYMBOLIC_LINK_FLAG_DIRECTORY | 0x2 /* allow unprivileged */)) {
            TEST_CHECK(links->cleanup() == gui::PreviewCleanup::unsafe);
            TEST_CHECK(fs::exists(foreign));
            TEST_CHECK(RemoveDirectoryW(link.c_str())); // Remove the link, not its target.
        } else
            std::printf("NOT VERIFIED: directory symlink probe unavailable (%lu)\n",
                        GetLastError());
        TEST_CHECK(links->cleanup() == gui::PreviewCleanup::removed);
    }
    auto junction_profile = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(junction_profile != nullptr);
    if (junction_profile) {
        auto outside = parent / L"outside-junction-target";
        TEST_CHECK(fs::create_directory(outside));
        auto canary_path = outside / L"canary.txt";
        std::ofstream(canary_path) << "synthetic junction canary";
        auto link = fs::path(junction_profile->path()) / L"junction";
        TEST_CHECK(fs::create_directory(link));
        auto error = junction(link, outside);
        std::printf("junction_create_error=%lu\n", error);
        TEST_CHECK(error == ERROR_SUCCESS);
        if (error == ERROR_SUCCESS) {
            auto attributes = GetFileAttributesW(link.c_str());
            TEST_CHECK(attributes != INVALID_FILE_ATTRIBUTES &&
                       (attributes & FILE_ATTRIBUTE_REPARSE_POINT));
            TEST_CHECK(junction_profile->cleanup() == gui::PreviewCleanup::unsafe);
            TEST_CHECK(fs::exists(canary_path));
            TEST_CHECK(
                RemoveDirectoryW(link.c_str())); // Deletes the junction itself, not the target.
            TEST_CHECK(junction_profile->cleanup() == gui::PreviewCleanup::removed);
            std::ifstream canary_input(canary_path);
            std::string value;
            std::getline(canary_input, value);
            TEST_CHECK(value == "synthetic junction canary");
        } else {
            TEST_CHECK(RemoveDirectoryW(link.c_str())); // Still an empty ordinary directory.
            TEST_CHECK(junction_profile->cleanup() == gui::PreviewCleanup::removed);
        }
        TEST_CHECK(fs::remove(canary_path));
        TEST_CHECK(fs::remove(outside));
    }
    auto substituted = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(substituted != nullptr);
    if (substituted) {
        auto original_root = fs::path(substituted->path());
        std::ofstream(original_root / L"owned.txt") << "owned cache";
        auto moved_root = parent / L"saved-owned-profile";
        auto replacement = parent / L"foreign-replacement";
        TEST_CHECK(fs::create_directory(replacement));
        std::ofstream(replacement / L"foreign-canary.txt") << "foreign replacement canary";
        bool swapped = false;
        auto result = substituted->cleanup([&] {
            swapped = MoveFileExW(original_root.c_str(), moved_root.c_str(), 0) &&
                      MoveFileExW(replacement.c_str(), original_root.c_str(), 0);
        });
        TEST_CHECK(swapped);
        TEST_CHECK(result == gui::PreviewCleanup::unsafe);
        TEST_CHECK(fs::exists(original_root / L"foreign-canary.txt"));
        if (result != gui::PreviewCleanup::unsafe ||
            !fs::exists(original_root / L"foreign-canary.txt"))
            return openmailstudio::test::finish(
                "preview_profile_test"); // Retain the failed synthetic case.
        TEST_CHECK(MoveFileExW(original_root.c_str(), replacement.c_str(), 0));
        TEST_CHECK(MoveFileExW(moved_root.c_str(), original_root.c_str(), 0));
        TEST_CHECK(substituted->cleanup() == gui::PreviewCleanup::removed);
        std::ifstream canary_input(replacement / L"foreign-canary.txt");
        std::string value;
        std::getline(canary_input, value);
        TEST_CHECK(value == "foreign replacement canary");
        canary_input.close();
        TEST_CHECK(fs::remove(replacement / L"foreign-canary.txt"));
        TEST_CHECK(fs::remove(replacement));
    }
    auto pinned = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(pinned != nullptr);
    if (pinned) {
        auto root = fs::path(pinned->path()), child = root / L"nested";
        TEST_CHECK(fs::create_directory(child));
        std::ofstream(child / L"owned.txt") << "pinned cache";
        bool observed = false;
        TEST_CHECK(pinned->cleanup({}, [&] {
            observed = true;
            TEST_CHECK(!MoveFileExW(root.c_str(), (parent / L"moved-root").c_str(), 0));
            TEST_CHECK(!MoveFileExW(child.c_str(), (parent / L"moved-child").c_str(), 0));
            auto moved_parent = parent.wstring() + L"-moved";
            bool ancestor_moved = MoveFileExW(parent.c_str(), moved_parent.c_str(), 0) != FALSE;
            if (ancestor_moved)
                TEST_CHECK(MoveFileExW(moved_parent.c_str(), parent.c_str(), 0));
            TEST_CHECK(!ancestor_moved);
            // Neither a directory nor an already checked file can be opened for mutation.
            TEST_CHECK(junction(child, parent) == ERROR_SHARING_VIOLATION);
            auto writer = CreateFileW((child / L"owned.txt").c_str(), GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            TEST_CHECK(writer == INVALID_HANDLE_VALUE);
            if (writer != INVALID_HANDLE_VALUE)
                CloseHandle(writer);
        }) == gui::PreviewCleanup::removed);
        TEST_CHECK(observed && !fs::exists(root) && fs::exists(foreign));
    }
    auto readonly = gui::PreviewProfile::create(parent.wstring());
    TEST_CHECK(readonly != nullptr);
    if (readonly) {
        auto root = fs::path(readonly->path());
        auto link = root / L"readonly-hardlink.txt";
        auto ordinary = root / L"ordinary.txt";
        std::ofstream(ordinary) << "retained until whole preflight succeeds";
        TEST_CHECK(CreateHardLinkW(link.c_str(), foreign.c_str(), nullptr));
        TEST_CHECK(SetFileAttributesW(foreign.c_str(), FILE_ATTRIBUTE_READONLY));
        TEST_CHECK(readonly->cleanup() == gui::PreviewCleanup::failed);
        TEST_CHECK(fs::exists(ordinary) && fs::exists(link));
        TEST_CHECK(GetFileAttributesW(foreign.c_str()) & FILE_ATTRIBUTE_READONLY);
        TEST_CHECK(SetFileAttributesW(foreign.c_str(), FILE_ATTRIBUTE_NORMAL));
        TEST_CHECK(readonly->cleanup() == gui::PreviewCleanup::removed);
        TEST_CHECK(fs::exists(foreign));
    }
    TEST_CHECK(fs::remove(foreign));
    TEST_CHECK(fs::remove(parent));
    return openmailstudio::test::finish("preview_profile_test");
} catch (const std::exception& error) {
    std::fprintf(stderr, "profile test exception: %s\n", error.what());
    return 1;
}
