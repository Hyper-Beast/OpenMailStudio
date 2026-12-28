#pragma once
#include <algorithm>
#include <cstddef>
#include <string_view>

namespace openmailstudio::msg::mail_syntax {
// RFC 5322 3.2.3 and 3.4.1. Use the same conservative ASCII dot-atom
// subset when exporting a mailbox to a MIME header or an MSG recipient.
inline bool atom(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               std::string_view("!#$%&'*+-/=?^_`{|}~").find(c) != std::string_view::npos;
    });
}
inline bool dots(std::string_view s) {
    while (!s.empty()) {
        auto end = s.find('.');
        if (!atom(s.substr(0, end)))
            return false;
        if (end == s.npos)
            return true;
        s.remove_prefix(end + 1);
    }
    return false;
}
inline constexpr std::size_t max_address_bytes = 254;
inline bool address(std::string_view s) {
    auto at = s.find('@');
    return s.size() <= max_address_bytes && at != s.npos && dots(s.substr(0, at)) &&
           dots(s.substr(at + 1));
}
} // namespace openmailstudio::msg::mail_syntax
