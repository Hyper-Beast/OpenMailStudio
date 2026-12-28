#pragma once
#include <string>
#include <string_view>

namespace openmailstudio::util {
// Mail metadata can look like a spreadsheet formula even after CSV quoting.
inline std::string csv_field(std::string_view value) {
    auto pos = value.find_first_not_of(" \t\r\n");
    std::string out = "\"";
    if (value.starts_with('\t') || value.starts_with('\r') || value.starts_with('\n') ||
        (pos != value.npos && std::string_view("=+-@").find(value[pos]) != value.npos))
        out += '\'';
    for (char c : value) {
        if (c == '"')
            out += '"';
        out += c;
    }
    return out + '"';
}
} // namespace openmailstudio::util
