#pragma once
#include <cstdint>
#include <cstddef>
#include <string_view>
#include <vector>

namespace openmailstudio::gui {
// GIF89a sections 15–23 and 27, https://www.w3.org/Graphics/GIF/spec-gif89a.txt
// Walk complete blocks only. A separator byte inside compressed data or a
// comment is not a frame boundary. Never decode pixels on the UI thread.
inline bool retain_first_gif_frame(std::vector<uint8_t>& data) {
    if (data.size() < 13)
        return false;
    const std::string_view signature(reinterpret_cast<const char*>(data.data()), 6);
    if (signature != "GIF89a" && signature != "GIF87a")
        return false;
    size_t pos = 13; // Header and logical screen descriptor.
    auto skip = [&](size_t count) {
        if (count > data.size() - pos)
            return false;
        pos += count;
        return true;
    };
    auto palette = [&](uint8_t flags) {
        return !(flags & 0x80) || skip(3u << ((flags & 7) + 1));
    };
    auto blocks = [&] {
        while (pos < data.size()) {
            const auto count = data[pos++];
            if (!count)
                return true;
            if (!skip(count))
                return false;
        }
        return false;
    };
    if (!palette(data[10]))
        return false;
    while (pos < data.size() && data[pos] == 0x21) {
        if (!skip(2) || !blocks())
            return false;
    }
    if (pos == data.size() || data[pos] != 0x2c || !skip(10) || !palette(data[pos - 1]) ||
        !skip(1) || pos == data.size() || !data[pos] || !blocks() || pos == data.size())
        return false;
    if (data[pos] != 0x21 && data[pos] != 0x2c)
        return false;
    data.resize(pos + 1);
    data.back() = 0x3b;
    return true;
}
} // namespace openmailstudio::gui
