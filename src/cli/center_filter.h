#pragma once
#include <algorithm>
#include <string_view>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "openmailstudio/msg/browse.h"

#include "../gui/browse_protocol.h"
#include "center_pattern.h"

namespace openmailstudio::cli {
struct CenterFilter {
    using Groups = std::map<std::string, std::set<std::string>>;
    Groups custom;
    std::set<std::string> types;
    CenterPattern pattern;
    std::string sender, subject;
    uint64_t folder = 0, from = 0, to = 0, low = 0, high = 0;
    bool sensitive = false, subfolders = false, has_low = false, has_high = false;
    static std::string lower(std::string s) {
        for (auto& c : s)
            if ('A' <= c && c <= 'Z')
                c += 32;
        return s;
    }
    static std::string fold(const std::string& s) {
        if (std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 128; }))
            return lower(s);
        std::wstring input(s.size(), 0);
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()),
                                    input.data(), int(input.size()));
        if (!n)
            return lower(s);
        std::wstring mapped(n * 2, 0);
        n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, input.data(), n, mapped.data(),
                          int(mapped.size()), nullptr, nullptr, 0);
        if (!n)
            return lower(s);
        std::string result(n * 3, 0);
        n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, mapped.data(), n, result.data(),
                                int(result.size()), nullptr, nullptr);
        if (!n)
            return lower(s);
        result.resize(n);
        return result;
    }
    static std::string extension(const std::string& name) {
        auto dot = name.rfind('.');
        return dot == name.npos || dot == 0 ? "" : lower(name.substr(dot + 1));
    }
    static std::string group(const std::string& ext) {
        static const Groups groups = {
            {"pdf", {"pdf"}},
            {"word", {"doc", "docx", "docm", "dot", "dotx", "dotm", "rtf"}},
            {"excel", {"xls", "xlsx", "xlsm", "xlsb", "xlt", "xltx", "xltm", "csv"}},
            {"ppt", {"ppt", "pptx", "pptm", "pps", "ppsx", "ppsm", "pot", "potx", "potm"}},
            {"images", {"jpg", "jpeg", "png", "gif", "webp", "bmp", "heic", "tif", "tiff", "svg"}},
            {"videos", {"mp4", "avi", "mkv", "mov", "wmv", "webm"}},
            {"audio", {"mp3", "wav", "flac", "m4a", "aac", "ogg"}},
            {"archives", {"zip", "rar", "7z", "tar", "gz", "bz2", "xz"}},
            {"text", {"txt", "log", "md"}},
            {"emails", {"eml", "msg"}}};
        for (auto& [id, extensions] : groups)
            if (extensions.contains(ext))
                return id;
        return "other";
    }
    bool configure(const gui::Json& q) {
        sensitive = gui::browse::bool_at(q, "sensitive");
        subfolders = gui::browse::bool_at(q, "subfolders");
        folder = q.uint_at("folder").value_or(0);
        from = q.uint_at("from").value_or(0);
        to = q.uint_at("to").value_or(0);
        low = q.uint_at("low").value_or(0);
        high = q.uint_at("high").value_or(0);
        has_low = q.uint_at("low").has_value();
        has_high = q.uint_at("high").has_value();
        sender = lower(q.string_at("sender"));
        subject = q.string_at("subject");
        auto name = q.string_at("name");
        if (name.size() > 1024 || sender.size() > 512 || subject.size() > 512 ||
            (has_high && low > high) || (to && from >= to))
            return false;
        subject = fold(subject);
        if (!pattern.compile(sensitive ? name : fold(name)))
            return false;
        if (auto t = q.at("types")) {
            if (t->array.size() > 32)
                return false;
            for (auto& x : t->array)
                types.insert(x.text);
        }
        if (auto t = q.at("custom")) {
            if (t->object.size() > 20)
                return false;
            for (auto& [label, values] : t->object) {
                if (label.empty() || label.size() > 128 || values.array.empty() ||
                    values.array.size() > 32)
                    return false;
                for (auto& v : values.array) {
                    auto ext = lower(v.text);
                    if (ext.empty() || ext.size() > 32 ||
                        ext.find_first_of(".\\/ *?<>|\":;\t\r\n") != ext.npos)
                        return false;
                    custom[label].insert(ext);
                }
            }
        }
        return true;
    }
    bool matches(const std::string& name) const {
        return pattern.empty() || (sensitive ? pattern.matches(name) : pattern.matches(fold(name)));
    }
    bool accepts(const msg::CenterEntry& e, const std::map<uint32_t, uint32_t>& parents,
                 std::map<std::string, size_t>& counts) const {
        auto& a = e.file;
        if (a.hidden || a.possible_inline)
            return false;
        if ((has_low || has_high) && (!a.size_known || a.size < low || (has_high && a.size > high)))
            return false;
        if (from || to) {
            if (!e.date)
                return false;
            auto time = e.date / 10000;
            if (time < from || (to && time >= to))
                return false;
        }
        if (folder) {
            auto f = e.folder;
            for (size_t i = 0; f != folder && subfolders && f && i < parents.size(); ++i) {
                auto p = parents.find(f);
                if (p == parents.end() || p->second == f)
                    break;
                f = p->second;
            }
            if (f != folder)
                return false;
        }
        if (!sender.empty() && lower(e.sender).find(sender) == sender.npos &&
            lower(e.address).find(sender) == sender.npos)
            return false;
        if (!matches(a.name) || (!subject.empty() && fold(e.subject).find(subject) == subject.npos))
            return false;
        auto ext = extension(a.name), type = group(ext);
        ++counts["all"];
        ++counts[type];
        bool match = types.empty() || types.contains(type);
        for (auto& [label, extensions] : custom)
            if (extensions.contains(ext)) {
                ++counts[label];
                match |= types.contains(label);
            }
        return match;
    }
};
} // namespace openmailstudio::cli
