#pragma once
#include <filesystem>
#include <string>
#include "openmailstudio/util/windows_filename.h"

namespace openmailstudio::gui {
inline std::wstring recovery_pst_filename(const std::filesystem::path& source, int copy = 1) {
    std::wstring suffix = L"_recovery";
    if (copy > 1)
        suffix += L" (" + std::to_wstring(copy) + L")";
    suffix += L".pst";
    auto stem = source.stem().wstring();
    if (util::windows_device_name(stem + suffix))
        stem = L"pst_" + stem;
    if (stem.size() + suffix.size() > 255) {
        stem.resize(255 - suffix.size());
        if (stem.back() >= 0xd800 && stem.back() <= 0xdbff)
            stem.pop_back();
    }
    return stem + suffix;
}
} // namespace openmailstudio::gui
