#include "rtf_html.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg {
namespace {
bool letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
bool digit(char c) {
    return c >= '0' && c <= '9';
}
int hex(char c) {
    if (digit(c))
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
util::DataError bad(const char* field, size_t at) {
    return util::make_error(util::ErrorKind::kBadField, field, at);
}
struct Word {
    std::string_view name;
    int value = 0;
    bool numbered = false;
};
bool word_at(std::string_view s, size_t& i, Word& w) {
    size_t start = i;
    while (i < s.size() && letter(s[i])) {
        if (i - start == 32)
            return false;
        ++i;
    }
    if (i == start)
        return false;
    w.name = s.substr(start, i - start);
    start = i;
    if (i < s.size() && s[i] == '-' && i + 1 < s.size() && digit(s[i + 1]))
        ++i;
    while (i < s.size() && digit(s[i])) {
        if (i - start == 11)
            return false;
        ++i;
    }
    w.numbered = i != start;
    if (w.numbered && std::from_chars(s.data() + start, s.data() + i, w.value).ec != std::errc{})
        return false;
    if (i < s.size() && s[i] == ' ')
        ++i;
    return true;
}
struct State {
    bool skip = false, rtf_only = false, htmltag = false, fonts = false;
    unsigned uc = 1;
    int font = -1;
};
struct Font {
    uint32_t cp = 0;
    bool charset_seen = false, finished = false, symbol = false, wingdings = false;
    std::string name;
    void name_byte(char c) {
        if (finished)
            return;
        if (c == ';') {
            symbol = name == "symbol";
            wingdings = name == "wingdings";
            finished = true;
        } else if (name.size() == 64)
            finished = true;
        else
            name += c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    }
};
// [MS-OXRTFEX] 2.2.3.1: one opening brace and at most nine header controls.
// Return the end of the actual marker so a later control cannot masquerade as it.
size_t encapsulation_marker_end(std::string_view s, bool html) {
    if (!s.starts_with("{\\rtf1"))
        return 0;
    size_t i = 1;
    for (int n = 1; n < 10 && i < s.size(); ++n) {
        while (i < s.size() && (s[i] == '\r' || s[i] == '\n'))
            ++i;
        if (i == s.size() || s[i++] != '\\')
            return 0;
        const size_t start = i;
        Word w;
        if (!word_at(s, i, w) || (n == 1 && s.substr(start, 4) != "rtf1"))
            return 0;
        if (n == 1 && (w.name != "rtf" || w.value != 1))
            return 0;
        if (w.name == "fromhtml")
            return html && s.substr(start, 9) == "fromhtml1" && w.value == 1 ? i : 0;
        if (w.name == "fromtext")
            return !html && !w.numbered ? i : 0;
        if (w.name == "fonttbl")
            return 0;
    }
    return 0;
}
} // namespace
bool is_html_rtf(std::string_view s) {
    return encapsulation_marker_end(s, true) != 0;
}
size_t fromtext_marker_end(std::string_view s) {
    return encapsulation_marker_end(s, false);
}

// [MS-OXRTFEX] 2.2.3.2: HTMLTAG is verbatim source in the document code page.
// Shared visible runs use the selected font; HTMLRTF and destinations are group scoped.
util::Result<std::string> original_rtf_html(std::string_view s, uint32_t cp,
                                            const BodyCancel& cancel, bool* private_glyphs,
                                            bool preserve_symbol_markup) {
    if (s.size() > kBodyInputBytes)
        return bad("body.input_limit", 0);
    State st;
    std::vector<State> stack;
    bool group_start = false, star = false;
    int default_font = -1;
    std::map<int, Font> fonts;
    uint32_t doc_cp = cp ? cp : 1252;
    unsigned fallback = 0;
    std::string out, run;
    std::vector<uint8_t> units;
    auto emit = [&](std::string_view str) -> util::Status {
        if (str.size() > kBodyInputBytes - out.size())
            return bad("body.html_source_limit", out.size());
        out.append(str);
        return {};
    };
    auto flush_units = [&]() -> util::Status {
        if (units.empty())
            return {};
        auto decoded = decode_utf16_text({units.data(), units.size()});
        units.clear();
        return decoded.ok() ? emit(decoded.value()) : util::Status(decoded.error());
    };
    auto flush_run = [&]() -> util::Status {
        if (run.empty())
            return {};
        auto selected = doc_cp;
        auto f = fonts.find(st.font < 0 ? default_font : st.font);
        if (!st.htmltag && f != fonts.end() && f->second.cp)
            selected = f->second.cp;
        if (selected == CP_SYMBOL) {
            // Symbol 0xB7 is U+2022 in the Adobe Symbol encoding. Other symbol fonts
            // (Wingdings, etc.) have different glyphs at the same byte. Preserve those
            // using Windows' U+F0xx symbol mapping for display, and flag text coverage.
            for (unsigned char c : run) {
                util::Status done;
                if (c <= ' ') {
                    const char literal = static_cast<char>(c);
                    done = emit(std::string_view(&literal, 1));
                } else if (c == 0xb7 && f != fonts.end() && f->second.symbol) {
                    // HTML retains its Symbol font declaration. Its source U+00B7
                    // selects the bullet glyph there; replacing it by U+2022 is
                    // useful for text preview but changes the exported markup.
                    done = emit(preserve_symbol_markup ? "·" : "•");
                } else if (preserve_symbol_markup && f != fonts.end() && f->second.wingdings &&
                           (letter(static_cast<char>(c)) || digit(static_cast<char>(c)) ||
                            c >= 0xc0)) {
                    // HTML-in-RTF keeps the original font declaration. The file-provider
                    // controls for Wingdings return these slots as U+00xx, not the glyph
                    // drawn by the font. Only the verified alphanumeric and C0-FF ranges
                    // enter export here; other slots/fonts retain the private-glyph guard.
                    if (c < 128) {
                        const char literal = static_cast<char>(c);
                        done = emit(std::string_view(&literal, 1));
                    } else {
                        const char utf8[] = {char(0xc0 | (c >> 6)), char(0x80 | (c & 0x3f))};
                        done = emit(std::string_view(utf8, sizeof(utf8)));
                    }
                } else {
                    if (private_glyphs)
                        *private_glyphs = true;
                    const uint8_t encoded[] = {0xef, uint8_t(0x80 | (c >> 6)),
                                               uint8_t(0x80 | (c & 63))};
                    done = emit(std::string_view(reinterpret_cast<const char*>(encoded), 3));
                }
                if (!done.ok())
                    return done;
            }
            run.clear();
            return {};
        }
        auto decoded =
            decode_mail_text({reinterpret_cast<const uint8_t*>(run.data()), run.size()}, selected);
        run.clear();
        return decoded.ok() ? emit(decoded.value()) : util::Status(decoded.error());
    };
    auto visible = [&] { return !st.skip && !st.fonts && (st.htmltag || !st.rtf_only); };
    auto byte = [&](char c) -> util::Status {
        if (fallback) {
            --fallback;
            return {};
        }
        if (st.fonts && !st.skip && st.font >= 0) {
            auto it = fonts.find(st.font);
            if (it != fonts.end())
                it->second.name_byte(c);
        }
        if (!visible())
            return {};
        auto done = flush_units();
        if (!done.ok())
            return done;
        run += c;
        return {};
    };
    // Invisible standard destinations (ignorable/unknown starred ones are skipped independently).
    static const std::set<std::string_view> hidden = {
        "colortbl",  "stylesheet",        "info",      "filetbl",  "pict",      "object",
        "objdata",   "fldinst",           "header",    "headerl",  "headerr",   "headerf",
        "footer",    "footerl",           "footerr",   "footerf",  "footnote",  "annotation",
        "listtable", "listoverridetable", "listtext",  "pntext",   "pn",        "shp",
        "shppict",   "nonshppict",        "datastore", "xmlnstbl", "generator", "mhtmltag"};
    static const std::map<std::string_view, std::string_view> characters = {
        {"par", "\r\n"},    {"line", "\r\n"},   {"tab", "\t"},    {"lquote", "‘"}, {"rquote", "’"},
        {"ldblquote", "“"}, {"rdblquote", "”"}, {"bullet", "•"},  {"endash", "–"}, {"emdash", "—"},
        {"emspace", " "},   {"enspace", " "},   {"qmspace", " "}, {"zwj", "‍"},  {"zwnj", "‌"},
        {"ltrmark", "‎"}, {"rtlmark", "‏"}};
    size_t next_cancel = 0;
    for (size_t i = 0; i < s.size();) {
        if (i >= next_cancel) {
            if (cancel && cancel())
                return bad("body.canceled", i);
            next_cancel = i + 4096;
        }
        const char c = s[i++];
        if (c == '\r' || c == '\n')
            continue;
        if (stack.empty() && i > 1) {
            if (c == ' ' || c == '\t')
                continue;
            return bad("body.rtf_trailing", i - 1);
        }
        if (c == '{' || c == '}') {
            auto done = flush_run();
            if (!done.ok())
                return done.error();
            done = flush_units();
            if (!done.ok())
                return done.error();
            fallback = 0;
            star = false;
            group_start = c == '{';
            if (group_start) {
                if (stack.size() >= 128)
                    return bad("body.rtf_depth", i);
                stack.push_back(st);
            } else {
                if (stack.empty())
                    return bad("body.rtf_group", i);
                st = stack.back();
                stack.pop_back();
            }
            continue;
        }
        if (c != '\\') {
            group_start = false;
            auto done = byte(c);
            if (!done.ok())
                return done.error();
            continue;
        }
        if (i == s.size())
            return bad("body.rtf_escape", i);
        char ch = s[i];
        if (!letter(ch)) {
            ++i;
            if (ch == '*' && group_start) {
                star = true;
                continue;
            }
            group_start = false;
            if (ch == '\'' || ch == '{' || ch == '}' || ch == '\\') {
                if (ch == '\'') {
                    if (i + 2 > s.size() || hex(s[i]) < 0 || hex(s[i + 1]) < 0)
                        return bad("body.rtf_hex", i);
                    ch = static_cast<char>(16 * hex(s[i]) + hex(s[i + 1]));
                    i += 2;
                }
                auto done = byte(ch);
                if (!done.ok())
                    return done.error();
            } else if (fallback)
                --fallback;
            else if (visible() && (ch == '~' || ch == '_' || ch == '-')) {
                auto done = flush_run();
                if (!done.ok())
                    return done.error();
                done = flush_units();
                if (!done.ok())
                    return done.error();
                done = emit(ch == '~' ? "\u00a0" : "\u00ad");
                if (!done.ok())
                    return done.error();
            }
            continue;
        }
        Word w;
        if (!word_at(s, i, w))
            return bad("body.rtf_parameter", i);
        bool first = group_start;
        group_start = false;
        if (w.name == "bin") {
            if (!w.numbered || w.value < 0 || size_t(w.value) > s.size() - i)
                return bad("body.rtf_binary", i);
            i += w.value;
            if (fallback)
                --fallback;
            continue;
        }
        if (fallback) {
            --fallback;
            continue;
        }
        auto done = flush_run();
        if (!done.ok())
            return done.error();
        if (w.name != "u") {
            done = flush_units();
            if (!done.ok())
                return done.error();
        }
        if (first) {
            if (star && w.name == "htmltag" && !st.skip && !st.fonts)
                st.htmltag = true;
            else if (star || hidden.count(w.name))
                st.skip = true;
            else if (w.name == "fonttbl") {
                st.fonts = true;
                st.font = -1;
            }
            star = false;
        }
        if (st.skip)
            continue;
        if (st.fonts) {
            if (w.name == "f" && w.numbered && w.value >= 0) {
                st.font = w.value;
                if (!fonts.contains(st.font) && fonts.size() >= 512)
                    return bad("body.rtf_font_limit", i);
                fonts.try_emplace(st.font);
            }
            if ((w.name == "cpg" || w.name == "fcharset") && st.font >= 0 && w.numbered) {
                auto& font = fonts.at(st.font);
                if (w.name == "cpg") {
                    if (w.value > 0) {
                        font.cp = w.value;
                        font.charset_seen = true;
                    }
                } else if (!font.charset_seen) {
                    CHARSETINFO info{};
                    // MSFT-RTF 1.9.1 p.19: charset 0 is Windows-1252;
                    // charset 1 alone inherits the document's default page.
                    font.cp =
                        w.value == 0   ? 1252
                        : w.value == 1 ? 0
                        : w.value == SYMBOL_CHARSET
                            ? CP_SYMBOL
                            : (w.value >= 0 && w.value <= 255 &&
                                       TranslateCharsetInfo(reinterpret_cast<DWORD*>(
                                                                static_cast<ULONG_PTR>(w.value)),
                                                            &info, TCI_SRCCHARSET)
                                   ? info.ciACP
                                   : UINT32_MAX);
                    font.charset_seen = true;
                }
            }
            continue;
        }
        if (!st.htmltag) {
            if (w.name == "f" && w.numbered)
                st.font = w.value;
            if (w.name == "htmlrtf")
                st.rtf_only = !w.numbered || w.value != 0;
            if (st.rtf_only)
                continue;
            if (w.name == "plain")
                st.font = default_font;
            if (stack.size() == 1 && w.name == "deff" && w.numbered)
                default_font = w.value;
            if (stack.size() == 1 && w.name == "ansicpg" && w.numbered && w.value > 0)
                doc_cp = w.value;
            if (stack.size() == 1 && w.name == "mac")
                doc_cp = 10000;
            if (stack.size() == 1 && w.name == "pc")
                doc_cp = 437;
            if (stack.size() == 1 && w.name == "pca")
                doc_cp = 850;
            if (w.name == "upr")
                return util::make_error(util::ErrorKind::kUnsupported, "body.rtf_alternate", i);
        }
        if (w.name == "uc") {
            if (!w.numbered || w.value < 0 || w.value > 255)
                return bad("body.rtf_uc", i);
            st.uc = static_cast<unsigned>(w.value);
        } else if (w.name == "u") {
            if (!w.numbered || w.value < -32768 || w.value > 65535)
                return bad("body.rtf_unicode", i);
            uint16_t u = static_cast<uint16_t>(w.value);
            units.push_back(static_cast<uint8_t>(u));
            units.push_back(static_cast<uint8_t>(u >> 8));
            fallback = st.uc;
        } else if (auto v = characters.find(w.name); v != characters.end()) {
            done = emit(v->second);
            if (!done.ok())
                return done.error();
        }
    }
    if (!stack.empty())
        return bad("body.rtf_group", s.size());
    return out;
}
} // namespace openmailstudio::msg
