#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <filesystem>
#include <string>
#include <windows.h>

namespace openmailstudio::util {
// Archive and workspace writes reserve the same destination volume. The thread
// which acquires a Windows mutex must also release it.
class OutputVolumeLease {
  public:
    OutputVolumeLease() = default;
    OutputVolumeLease(const OutputVolumeLease&) = delete;
    OutputVolumeLease& operator=(const OutputVolumeLease&) = delete;
    ~OutputVolumeLease() { reset(); }

    bool acquire(const std::filesystem::path& path) {
        if (mutex)
            return false;
        std::wstring mount(32768, L'\0');
        DWORD serial = 0;
        if (!GetVolumePathNameW(path.c_str(), mount.data(), DWORD(mount.size())) ||
            !GetVolumeInformationW(mount.c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr,
                                   0))
            return false;
        auto name = L"Local\\OpenMailStudio-archive-" + std::to_wstring(serial);
        auto handle = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!handle)
            return false;
        auto wait = WaitForSingleObject(handle, 0);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            CloseHandle(handle);
            return false;
        }
        mutex = handle;
        return true;
    }
    void reset() {
        if (mutex) {
            ReleaseMutex(mutex);
            CloseHandle(mutex);
            mutex = nullptr;
        }
    }

  private:
    HANDLE mutex = nullptr;
};
} // namespace openmailstudio::util
