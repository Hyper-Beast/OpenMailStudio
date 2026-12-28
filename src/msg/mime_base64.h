#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace openmailstudio::msg {
// RFC 2045 section 6.8. Accept folded input, never guess missing padding.
inline std::optional<std::vector<uint8_t>> mime_base64(std::string_view s) {
    std::vector<uint8_t> out;
    static constexpr auto lookup = [] {
        std::array<int, 256> table{};
        table.fill(-1);
        constexpr std::string_view chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i)
            table[static_cast<unsigned char>(chars[i])] = i;
        return table;
    }();
    out.reserve(std::min<size_t>((s.size() / 4) * 3, 48 * 1024));
    int v[4]{}, n = 0;
    bool end = false;
    for (char c : s) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        auto p = lookup[static_cast<unsigned char>(c)];
        if (end || (p < 0 && c != '='))
            return {};
        v[n++] = c == '=' ? -1 : int(p);
        if (n < 4)
            continue;
        n = 0;
        if (v[0] < 0 || v[1] < 0 || (v[2] < 0 && v[3] >= 0))
            return {};
        out.push_back(uint8_t(v[0] << 2 | v[1] >> 4));
        if (v[2] >= 0)
            out.push_back(uint8_t(v[1] << 4 | v[2] >> 2));
        if (v[3] >= 0)
            out.push_back(uint8_t(v[2] << 6 | v[3]));
        else
            end = true;
    }
    if (n)
        return {};
    return out;
}
} // namespace openmailstudio::msg
