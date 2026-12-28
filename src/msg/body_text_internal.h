#pragma once
#include "openmailstudio/msg/body_text.h"
#include <algorithm>
#include "text_encoding.h"

namespace openmailstudio::msg::body_detail {
using util::ByteView;
using util::Result;
inline util::DataError bad(const char* field, uint64_t offset = 0) {
    return util::make_error(util::ErrorKind::kBadField, field, offset);
}
inline bool stopped(const BodyCancel& cancel) {
    return cancel && cancel();
}
inline std::string lower(std::string_view value) {
    std::string out(value);
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return out;
}
inline bool alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
inline bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}
inline int hex(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
inline bool ascii_equals(std::string_view s, std::string_view lower_name) {
    if (s.size() != lower_name.size())
        return false;
    for (size_t j = 0; j < s.size(); ++j) {
        char c = s[j];
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c != lower_name[j])
            return false;
    }
    return true;
}
struct Output {
    BodyText body;
    bool pending_space = false;
    bool full = false;
    void append(std::string_view text, bool preserve = false) {
        if (full)
            return;
        for (char c : text) {
            if (body.text.size() >= kBodyTextBytes - 1) {
                body.partial(BodyGap::output_limit);
                full = true;
                size_t start = body.text.size() - 1;
                while (start && (static_cast<unsigned char>(body.text[start]) & 0xc0) == 0x80)
                    --start;
                auto lead = static_cast<unsigned char>(body.text[start]);
                size_t width = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
                if (body.text.size() - start < width)
                    body.text.resize(start);
                return;
            }
            if (!preserve && space(c)) {
                pending_space = !body.text.empty();
                continue;
            }
            if (pending_space) {
                body.text += ' ';
                pending_space = false;
            }
            body.text += c;
        }
    }
    void line() {
        pending_space = false;
        if (!body.text.empty() && body.text.back() != '\n')
            append("\n", true);
    }
};
Result<BodyText> html_text(std::string_view input, BodyCancel cancel, bool search);
} // namespace openmailstudio::msg::body_detail
