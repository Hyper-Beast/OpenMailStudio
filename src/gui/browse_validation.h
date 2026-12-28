#pragma once
#include <algorithm>
#include "browse_protocol.h"

namespace openmailstudio::gui::browse::validation {
inline bool text(const Json& j, std::string_view key, size_t cap) {
    const auto* p = j.at(key);
    return p && p->kind == Json::Kind::kString && p->text.size() <= cap &&
           p->text.find('\0') == std::string::npos;
}
inline bool nid(const Json& j, std::string_view key) {
    auto n = j.uint_at(key);
    return n && *n <= UINT32_MAX;
}
inline bool digest(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
} // namespace openmailstudio::gui::browse::validation
