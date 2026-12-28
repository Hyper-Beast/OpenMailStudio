#pragma once
#include <filesystem>
#include <fstream>
#include <windows.h>

#include "browse_protocol.h"

namespace openmailstudio::gui::ws {
// The WebView profile is disposable. Accept only known columns and integer CSS widths.
inline bool column_layout(const Json& input, Json& widths) try {
    auto view = input.string_at("view");
    auto values = input.at("widths");
    if ((view != "mail" && view != "attachments" && view != "center") ||
        input.object.size() != (values ? 4u : 3u))
        return false;
    auto valid = [&](const Json& data) {
        auto check = [&](std::initializer_list<const char*> keys) {
            if (data.kind != Json::Kind::kObject || data.object.size() != keys.size())
                return false;
            for (auto key : keys) {
                auto value = data.uint_at(key);
                if (!value || *value < 32 || *value > 8192)
                    return false;
            }
            return true;
        };
        return view == "center"
                   ? check({"name", "type", "size", "subject", "sender", "date", "folder"})
                   : check({"title", "folder", "date", "source"});
    };
    if (values && !valid(*values))
        return false;
    std::wstring base(32768, L'\0');
    auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", base.data(), static_cast<DWORD>(base.size()));
    if (!n || n >= base.size())
        return false;
    base.resize(n);
    auto dir = std::filesystem::path(base) / L"OpenMailStudio";
    if (!dir.is_absolute())
        return false;
    const auto file = dir / ("columns-" + view + ".json");
    if (!values) {
        widths = browse::object();
        std::ifstream in(file, std::ios::binary);
        char bytes[256];
        if (!in || in.read(bytes, sizeof(bytes)) || !in.eof())
            return true;
        auto saved = parse_json(std::string_view(bytes, static_cast<size_t>(in.gcount())));
        if (saved && valid(*saved))
            widths = std::move(*saved);
        return true;
    }
    std::filesystem::create_directories(dir);
    auto tmp = file;
    tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    const auto bytes = browse::encode(*values);
    HANDLE out = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    bool ok = WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size();
    CloseHandle(out);
    if (!ok || !MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    widths = *values;
    return true;
} catch (const std::exception&) {
    return false;
}
} // namespace openmailstudio::gui::ws
