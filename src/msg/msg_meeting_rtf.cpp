#define NOMINMAX
#include <algorithm>
#include <charconv>
#include <cstring>
#include <string>
#include <windows.h>

#include "msg_html_rtf.h"
#include "rtf_html.h"

namespace openmailstudio::msg {
// MS-OXRTFEX 2.2.3: the HTMLTAG destination is not rendered by an RTF
// reader, whereas the htmlrtf run is. This small renderer is for the file
// provider's meeting fallback only. Unknown controls and fields fail closed.
std::optional<std::vector<uint8_t>> msg_meeting_plain(std::span<const uint8_t> packed) {
    using S = std::string_view;
    if (packed.size() < 16 || packed.size() > 128 * 1024)
        return {};
    // MS-OXRTFCP: RawSize precedes the compression type. Bound the
    // allocation before calling the shared decompressor.
    uint32_t declared = 0;
    std::memcpy(&declared, packed.data() + 4, sizeof(declared));
    if (!declared || declared > 256 * 1024)
        return {};
    auto raw = decompress_rtf({packed.data(), packed.size()});
    if (!raw.ok() || raw.value().size() > 256 * 1024)
        return {};
    S s(reinterpret_cast<const char*>(raw.value().data()), raw.value().size());
    if (!s.starts_with("{\\rtf1\\ansi\\ansicpg936\\fromhtml1 ") ||
        s.find("{\\f3\\fmodern\\fcharset0 Courier New;}") == S::npos)
        return {};
    bool glyphs = false;
    if (!original_rtf_html(s, 936, {}, &glyphs).ok() || glyphs)
        return {};
    struct State {
        bool skip = false;
        int font = 0;
        S mail; // appended at the end of the field, after its displayed address
    };
    std::vector<State> stack;
    State state;
    std::string text;
    auto url_text = [&](S url) {
        text += " <";
        text += url;
        text += "> ";
    };
    auto letter = [](char c) { return c >= 'a' && c <= 'z'; };
    while (!s.empty()) {
        if (text.size() > 128 * 1024)
            return {};
        char c = s.front();
        s.remove_prefix(1);
        if (c == '{') {
            if (stack.size() >= 96)
                return {};
            stack.push_back(state);
        } else if (c == '}') {
            if (stack.empty())
                return {};
            if (!state.mail.empty() && state.mail != stack.back().mail)
                url_text(state.mail);
            state = stack.back();
            stack.pop_back();
            if (stack.empty() && !s.empty())
                return {};
        } else if (c == '\\') {
            if (s.empty() || stack.empty())
                return {};
            char t = s.front();
            if (!letter(t)) {
                s.remove_prefix(1);
                if (t == '\'') {
                    unsigned v = 0;
                    if (s.size() < 2)
                        return {};
                    auto r = std::from_chars(s.data(), s.data() + 2, v, 16);
                    if (r.ec != std::errc{} || r.ptr != s.data() + 2)
                        return {};
                    s.remove_prefix(2);
                    if (!state.skip) {
                        if ((state.font != 0 || v < 32) && !(state.font == 3 && v == 160))
                            return {};
                        text += static_cast<char>(state.font == 3 && v == 160 ? ' ' : v);
                    }
                } else if (t == '*') {
                    if (!state.skip && !s.starts_with("\\htmltag") && !s.starts_with("\\fldinst"))
                        return {};
                    state.skip = true;
                } else if (!state.skip) {
                    if (t != '\\' && t != '{' && t != '}' && t != '~')
                        return {};
                    text += t == '~' ? ' ' : t;
                }
                continue;
            }
            size_t n = 0;
            while (n < s.size() && letter(s[n]))
                ++n;
            auto w = s.substr(0, n);
            s.remove_prefix(n);
            size_t digits = 0;
            while (digits < s.size() && s[digits] >= '0' && s[digits] <= '9')
                ++digits;
            auto arg = s.substr(0, digits);
            s.remove_prefix(digits);
            if (s.starts_with(' '))
                s.remove_prefix(1);
            if (state.skip)
                continue;
            if (w == "fonttbl" || w == "colortbl")
                state.skip = true;
            else if (w == "line" || w == "par")
                text += "\r\n";
            else if (w == "tab")
                text += '\t';
            else if (w == "f") {
                if (arg.size() != 1)
                    return {};
                state.font = arg.front() - '0';
            } else if (w == "field") {
                constexpr S begin = "{\\*\\fldinst{HYPERLINK \"";
                if (!state.mail.empty() || !s.starts_with(begin))
                    return {};
                auto tail = s.substr(begin.size());
                auto end = tail.find('"');
                if (end == S::npos || end > 8192)
                    return {};
                auto url = tail.substr(0, end);
                tail.remove_prefix(end + 1);
                if ((!tail.starts_with("}}{\\fldrslt") &&
                     !tail.starts_with(" \\\\n}}{\\fldrslt")) ||
                    !std::all_of(url.begin(), url.end(), [](unsigned char b) {
                        return b > 32 && b < 127 && b != '\\' && b != '{' && b != '}';
                    }))
                    return {};
                if (url.starts_with("mailto:"))
                    state.mail = url;
                else if (url.starts_with("https://") || url.starts_with("http://"))
                    url_text(url);
                else
                    return {};
            } else {
                // Presentation controls observed in the bounded file-provider
                // dialect. Do not discard hidden text, objects or unknown semantics.
                constexpr S controls[] = {"rtf",  "ansi", "ansicpg", "fromhtml", "fbidis",
                                          "deff", "uc",   "pard",    "plain",    "deftab",
                                          "fs",   "b",    "ul",      "uldb",     "cf",
                                          "ql",   "qc",   "qj",      "fldrslt",  "htmlrtf"};
                if (std::find(std::begin(controls), std::end(controls), w) == std::end(controls))
                    return {};
            }
        } else if (!state.skip && c != '\r' && c != '\n') {
            if (stack.empty() || static_cast<unsigned char>(c) < 32 ||
                static_cast<unsigned char>(c) >= 127)
                return {};
            text += c;
        }
    }
    if (!stack.empty() || text.empty())
        return {};
    int n = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, text.data(),
                                static_cast<int>(text.size()), nullptr, 0);
    if (!n)
        return {};
    std::wstring wide(static_cast<size_t>(n), L'\0');
    if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                            wide.data(), n) != n)
        return {};
    auto b = reinterpret_cast<const uint8_t*>(wide.data());
    return std::vector<uint8_t>(b, b + wide.size() * sizeof(wchar_t));
}
} // namespace openmailstudio::msg
