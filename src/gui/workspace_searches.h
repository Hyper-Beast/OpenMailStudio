#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <set>
#include <windows.h>

#include "browse_protocol.h"

namespace openmailstudio::gui::ws {
// The WebView profile is disposable. Store one explicit preset per registry value.
// No source/session identifiers or result records are accepted by this schema.
inline bool valid_preset(const Json& v) {
    if (v.object.size() != 4 || !v.at("query") || v.at("query")->kind != Json::Kind::kString ||
        v.string_at("query").size() > 1024 || !browse::is_bool(v, "include") ||
        !(v.string_at("scope") == "all" || v.string_at("scope") == "folder" ||
          v.string_at("scope") == "subfolders"))
        return false;
    auto draft = v.at("draft");
    if (!draft || draft->kind != Json::Kind::kObject)
        return false;
    static const std::set<std::string> allowed = {
        "from",        "to",          "cc",         "bcc",       "subject",     "body",
        "attachment",  "filename",    "read",       "flagged",   "sensitivity", "importance",
        "dateMin",     "dateEnd",     "sizeMin",    "sizeEnd",   "sentMin",     "sentEnd",
        "modifiedMin", "modifiedEnd", "expiresMin", "expiresEnd"};
    for (auto& [k, p] : draft->object)
        if (!allowed.contains(k) || p.kind != Json::Kind::kString || p.text.size() > 256)
            return false;
    return !v.string_at("query").empty() || !draft->object.empty();
}
inline bool valid_center_preset(const Json& v) {
    static const std::set<std::string> fields = {
        "name",  "sender", "start",     "end",        "low",        "high",
        "types", "inline", "sensitive", "subfolders", "extensions", "subject"};
    if (v.kind != Json::Kind::kObject || v.object.empty())
        return false;
    for (auto& [k, p] : v.object)
        if (!fields.contains(k) || p.kind != Json::Kind::kString || p.text.size() > 1024)
            return false;
    return true;
}
inline bool named_searches(HKEY settings, std::string_view op, const std::wstring& name,
                           const Json* data, Json& list, bool center = false) {
    auto path = center ? L"Software\\OpenMailStudio\\AttachmentSearches"
                       : L"Software\\OpenMailStudio\\SavedSearches";
    auto valid = center ? valid_center_preset : valid_preset;
    struct Key {
        HKEY key{};
        ~Key() {
            if (key)
                RegCloseKey(key);
        }
    } k;
    const bool read = op == "preset_list", erase = op == "preset_delete";
    if (!read && (name.empty() || name.size() > 80 || name.find(L'\0') != name.npos))
        return false;
    if (!read && !erase && (op != "preset_save" || !data || !valid(*data)))
        return false;
    auto err = read ? RegOpenKeyExW(settings, path, 0, KEY_QUERY_VALUE, &k.key)
                    : RegCreateKeyExW(settings, path, 0, nullptr, 0,
                                      KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &k.key, nullptr);
    if (read && err == ERROR_FILE_NOT_FOUND)
        return true;
    if (err != ERROR_SUCCESS)
        return false;
    if (erase) {
        err = RegDeleteValueW(k.key, name.c_str());
        if (err != ERROR_SUCCESS && err != ERROR_FILE_NOT_FOUND)
            return false;
    } else if (!read) {
        DWORD count = 0;
        if (RegQueryInfoKeyW(k.key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &count,
                             nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS ||
            (count >= 32 && RegQueryValueExW(k.key, name.c_str(), nullptr, nullptr, nullptr,
                                             nullptr) != ERROR_SUCCESS))
            return false;
        const auto bytes = browse::encode(*data);
        if (bytes.size() > 16384 ||
            RegSetValueExW(k.key, name.c_str(), 0, REG_BINARY,
                           reinterpret_cast<const BYTE*>(bytes.data()),
                           static_cast<DWORD>(bytes.size())) != ERROR_SUCCESS)
            return false;
    }
    for (DWORD i = 0; i < 32; ++i) {
        wchar_t label[81];
        DWORD chars = 81, type = 0;
        std::string bytes(16384, '\0');
        DWORD length = static_cast<DWORD>(bytes.size());
        err = RegEnumValueW(k.key, i, label, &chars, nullptr, &type,
                            reinterpret_cast<BYTE*>(bytes.data()), &length);
        if (err == ERROR_NO_MORE_ITEMS)
            break;
        if (err == ERROR_MORE_DATA || type != REG_BINARY)
            continue;
        if (err != ERROR_SUCCESS)
            return false;
        auto value = parse_json(std::string_view(bytes.data(), length));
        if (!value || !valid(*value))
            continue;
        char text[321];
        int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, label, chars, text, 320, nullptr,
                                    nullptr);
        if (n > 0) {
            value->object[center ? "label" : "name"] = browse::string(std::string(text, n));
            list.array.push_back(std::move(*value));
        }
    }
    return true;
}
} // namespace openmailstudio::gui::ws
