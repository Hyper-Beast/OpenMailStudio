#include "msg_html_rtf.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <string>
#include <utility>
#define NOMINMAX
#include <windows.h>

#include "rtf_html.h"

namespace openmailstudio::msg {
namespace {
using S = std::string_view;
constexpr S on = "\\htmlrtf ", off = "\\htmlrtf0 ", nl = "\r\n";
bool editor_styles(S css) {
    auto strip = [](S v) {
        auto a = v.find_first_not_of(" \r\n\t");
        return a == S::npos ? S{} : v.substr(a, v.find_last_not_of(" \r\n\t") + 1 - a);
    };
    css = strip(css);
    if (css.starts_with("<!--") && css.ends_with("-->"))
        css = css.substr(4, css.size() - 7);
    while (!(css = strip(css)).empty()) {
        if (css.starts_with("/*")) {
            auto end = css.find("*/", 2);
            if (end == S::npos)
                return false;
            css.remove_prefix(end + 2);
            continue;
        }
        auto left = css.find('{'), right = css.find('}');
        if (left == S::npos || right == S::npos || right <= left ||
            css.substr(0, left).find_first_of(":;<>[]\\()") != S::npos)
            return false;
        auto decl = css.substr(left + 1, right - left - 1);
        while (!(decl = strip(decl)).empty()) {
            auto semi = decl.find(';');
            auto entry = decl.substr(0, semi);
            auto sep = entry.find(':');
            if (sep == S::npos || entry.substr(sep + 1).find_first_of("!{}()<>") != S::npos)
                return false;
            constexpr S allowed[] = {"font-family", "font-size",      "panose-1",     "margin",
                                     "margin-top",  "margin-bottom",  "color",        "size",
                                     "page",        "mso-style-type", "mso-ligatures"};
            if (std::find(std::begin(allowed), std::end(allowed), strip(entry.substr(0, sep))) ==
                std::end(allowed))
                return false;
            if (semi == S::npos)
                break;
            decl.remove_prefix(semi + 1);
        }
        css.remove_prefix(right + 1);
    }
    return true;
}
struct Encoder {
    std::string out;
    S paragraph;
    std::vector<std::pair<bool, unsigned>> lists;
    unsigned quotes = 0, section = 3;
    bool content = false, blank = true, word = false, rule = false;
    bool editor = false;
    std::array<unsigned, 3> link{0, 0, 255};
    void group(S format = {}) {
        out += on;
        out += '{';
        out += format;
        out += off;
    }
    void new_blank() {
        out += on;
        out += "\\par\r\n";
        out += off;
    }
    bool escaped(S s) {
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < s.size();) {
            auto c = static_cast<uint8_t>(s[i++]);
            if (c < 128) {
                if (c < 32 || c == 127)
                    return false;
                if (c == '{' || c == '}' || c == '\\')
                    out += '\\';
                out += static_cast<char>(c);
            } else {
                if (c == 0x80 || c == 0xff || i == s.size())
                    return false;
                auto trail = static_cast<uint8_t>(s[i++]);
                if (trail < 0x40 || trail == 0x7f || trail == 0xff)
                    return false;
                for (auto b : {c, trail}) {
                    out += "\\'";
                    out += hex[b >> 4];
                    out += hex[b & 15];
                }
            }
        }
        return true;
    }
    bool tag(unsigned n, S s, bool multiline = false) {
        out += "\r\n{\\*\\htmltag";
        out += std::to_string(n);
        out += ' ';
        for (;;) {
            auto at = multiline ? s.find_first_of("\t\r\n") : S::npos;
            if (!escaped(s.substr(0, at)))
                return false;
            if (at == S::npos)
                break;
            s.remove_prefix(at);
            if (s.starts_with(nl)) {
                out += "\\par ";
                s.remove_prefix(2);
            } else if (s.front() == '\t') {
                out += "\\tab ";
                s.remove_prefix(1);
            } else
                return false;
        }
        out += '}';
        return true;
    }
    void start(S kind) {
        paragraph = kind;
        content = word = false;
        if (kind == "implicit")
            out += "{\\*\\htmltag64}";
        group();
        if (quotes)
            out += "\\li" + std::to_string(quotes * 360) + " ";
    }
    void finish() {
        if (paragraph.empty())
            return;
        if (paragraph == "implicit")
            out += "{\\*\\htmltag72}";
        out += (content || paragraph == "li") ? "\\htmlrtf\\par}\\htmlrtf0\r\n"
                                              : "\\htmlrtf}\\htmlrtf0\r\n";
        blank = !content;
        if (paragraph == "p" && content) {
            new_blank();
            blank = true;
        }
        paragraph = {};
        word = false;
    }
    bool markup(S raw) {
        bool end = raw.starts_with("</");
        auto n = raw.substr(end ? 2 : 1);
        S t = n.substr(0, n.find_first_of(" />"));
        if (t == "!doctype")
            return tag(243, raw);
        if (editor && section == 1 && t == "meta")
            return tag(161, raw);
        if (editor && t == "o:p")
            return tag(end ? 252 : 244, raw);
        if (t == "html" || t == "head" || t == "body") {
            unsigned code = t == "html"   ? (end ? 27 : 19)
                            : t == "head" ? (end ? 41 : 34)
                                          : (end ? 58 : 50);
            section = t == "html" ? (end ? 3 : 2) : t == "head" ? (end ? 2 : 1) : (end ? 2 : 0);
            if (!tag(code, raw))
                return false;
            if (editor && raw == "<body dir=\"ltr\">")
                out += "\\htmlrtf \\ltrdoc\\ltrpar\\ql\\ltrch \\htmlrtf0 ";
            return true;
        }
        if (t == "p" || t == "tr" || t == "li") {
            if (end) {
                finish();
                return tag(72, raw);
            }
            if (!tag(64, raw))
                return false;
            if (t == "p") {
                if (!blank && !rule)
                    new_blank();
                rule = false;
                start("p");
                return true;
            }
            paragraph = t;
            content = word = false;
            if (t == "tr") {
                group();
                return true;
            }
            if (lists.empty())
                return false;
            auto& [ol, idx] = lists.back();
            ++idx;
            auto v = std::to_string(idx);
            group(ol ? "{\\*\\pn\\pnlvlbody\\pndec\\pnstart" + v + "\\pnindent360{\\pntxta .}}"
                     : "{\\*\\pn\\pnlvlblt\\pnf2\\pnindent360{\\pntxtb\\'b7}}");
            out += "\\li" + std::to_string(360 * lists.size()) + " \\fi-360 {\\pntext " +
                   (ol ? v + "." : "*") + "\\tab}";
            return true;
        }
        if (t == "th" || t == "td") {
            if (!tag(end ? 156 : 148, raw))
                return false;
            if (end) {
                out += "\\htmlrtf }\\tab \\htmlrtf0 ";
                content = true;
            } else
                group(t == "th" ? "\\b " : "");
            word = false;
            return true;
        }
        if (t == "hr") {
            if (!tag(96, raw))
                return false;
            out += "\\htmlrtf {\\f1\\qc\\qj\\uldb \\~ _____ \\~\\line\\par}\r\n\\htmlrtf0 ";
            blank = false;
            rule = true;
            return true;
        }
        if (t == "ol" || t == "ul" || t == "blockquote" || t == "div" || t == "table") {
            rule = false;
            finish();
            if (!tag(end ? 104 : 96, raw))
                return false;
            bool list = t == "ul" || t == "ol", indent = t == "blockquote";
            if (end) {
                if (list) {
                    if (lists.empty())
                        return false;
                    lists.pop_back();
                }
                if (indent) {
                    if (!quotes)
                        return false;
                    --quotes;
                }
                if (!blank && (list || indent)) {
                    out += "\\htmlrtf }\\par\r\n\\htmlrtf0 ";
                    blank = true;
                } else
                    out += "\\htmlrtf }\\htmlrtf0 ";
            } else {
                if (list)
                    lists.emplace_back(t == "ol", 0);
                if (indent)
                    ++quotes;
                if (!blank && (indent || list)) {
                    out += "\\htmlrtf \\par\r\n{\\htmlrtf0 ";
                    blank = true;
                } else
                    group(t == "table" ? "\\pard\\plain \\f0\\fs24 " : "");
            }
            return true;
        }
        S fmt;
        if (t == "b")
            fmt = "\\b ";
        else if (t == "i")
            fmt = "\\i ";
        else if (t == "u")
            fmt = "\\ul ";
        else if (t == "s")
            fmt = "\\strike ";
        else if (t == "sub")
            fmt = "\\sub ";
        else if (t == "sup")
            fmt = "\\super ";
        else if (t != "span" && t != "img" && t != "br")
            return false;
        if (paragraph.empty())
            start("implicit");
        if (!tag((t == "span" ? 148 : t == "br" ? 116 : 84) + (end ? 8 : 0), raw))
            return false;
        if (t == "br") {
            out += "\\htmlrtf \\line\r\n\\htmlrtf0 ";
            word = false;
            content = true;
        } else if (t == "img")
            content = true;
        else if (end)
            out += "\\htmlrtf }\\htmlrtf0 ";
        else
            group(fmt);
        return true;
    }
    bool body(S html) {
        // [MS-OXRTFEX] 2.2.3: HTMLTAG carries original markup, HTMLRTF
        // toggles the independently rendered RTF. The optional numeric tags
        // and rendering controls here are from synthetic Unicode MSG saves.
        bool dbcs = false;
        for (size_t p = 0; p < html.size();) {
            if (html[p] == '<') {
                p = html.find('>', p);
                if (p == S::npos)
                    return false;
                ++p;
                continue;
            }
            dbcs |= static_cast<uint8_t>(html[p++]) >= 128;
        }
        out = "{\\rtf1\\ansi\\ansicpg936\\fromhtml1 \\fbidis \\deff0{\\fonttbl\r\n{\\f0\\fswiss";
        if (dbcs)
            out += "\\fcharset134";
        out += " Simsun;}\r\n{\\f1\\fmodern Simsun;}\r\n{\\f2\\fnil\\fcharset2 Symbol;}\r\n"
               "{\\f3\\fmodern\\fcharset0 Courier "
               "New;}}\r\n{\\colortbl\\red0\\green0\\blue0;\\red";
        out += std::to_string(link[0]) + "\\green" + std::to_string(link[1]) + "\\blue" +
               std::to_string(link[2]) + ";}\r\n\\uc1\\pard\\plain\\deftab360 \\f0\\fs24 ";
        while (!html.empty()) {
            if (out.size() > 1024 * 1024)
                return false;
            if (html.starts_with(nl)) {
                out += "\r\n{\\*\\htmltag" + std::to_string(paragraph.empty() ? section : 4) +
                       " \\par }";
                if (!paragraph.empty() && word) {
                    out += "\\htmlrtf  \\htmlrtf0 ";
                    word = false;
                }
                html.remove_prefix(2);
            } else if (editor && section == 1 && html.starts_with("<style")) {
                auto n = html.find('>'), end = html.find("</style>");
                if (n == S::npos || end == S::npos || n >= end ||
                    !editor_styles(html.substr(n + 1, end - n - 1)) ||
                    !tag(241, html.substr(0, n + 1)) ||
                    !tag(241, html.substr(n + 1, end - n - 1), true) || !tag(249, "</style>"))
                    return false;
                html.remove_prefix(end + 8);
            } else if (editor && section == 1 && html.starts_with("<!--[if gte mso 9]><xml>")) {
                constexpr S closing = "</xml><![endif]-->";
                auto end = html.find(closing);
                if (end == S::npos || !tag(241, html.substr(0, end + closing.size()), true))
                    return false;
                html.remove_prefix(end + closing.size());
            } else if (html.front() == '<') {
                auto n = html.find('>');
                if (n == S::npos || !markup(html.substr(0, n + 1)))
                    return false;
                html.remove_prefix(n + 1);
            } else {
                auto n = html.find_first_of("<\r\n\t&");
                if (n == 0)
                    return false;
                auto s = html.substr(0, n);
                if (s.find("  ") != S::npos)
                    return false;
                if (paragraph.empty())
                    start("implicit");
                if (!escaped(s))
                    return false;
                content = true;
                word = !s.ends_with(' ');
                html.remove_prefix(s.size());
            }
        }
        out += '}';
        return true;
    }
};
} // namespace
// A narrowly supported Office-editor body: one ASCII text run in a div, or
// in div/p/span with an optional empty o:p. The caller must corroborate the
// entire visible run with both source previews before using this projection.
std::optional<MsgEditorBody> msg_editor_html936(S input, uint32_t cp) {
    if (input.empty() || input.size() > 64 * 1024 ||
        !std::all_of(input.begin(), input.end(), [](unsigned char c) { return c && c < 127; }))
        return {};
    constexpr S ascii_meta =
        "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=us-ascii\">";
    constexpr S gb_meta =
        "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=gb2312\">";
    S meta = cp == 20127 ? ascii_meta : gb_meta;
    auto head = input.find("<head>"), body = input.find("<body"), marker = input.find(meta);
    if ((cp != 20127 && cp != 936) || head == S::npos || marker == S::npos || body == S::npos ||
        marker < head + 6 || marker >= body || input.find(meta, marker + 1) != S::npos)
        return {};
    // Only the canonical Content-Type declaration at the start of head:
    // Outlook omits it in HTML-in-RTF. Retain all other markup byte for byte.
    auto gap = input.substr(head + 6, marker - head - 6);
    if (!gap.empty() && gap != nl)
        return {};
    auto end_tag = input.find('>', body);
    if (end_tag == S::npos)
        return {};
    auto body_tag = input.substr(body, end_tag + 1 - body);
    auto ascii_token = [](S s) {
        return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '-';
        });
    };
    if (body_tag != "<body>" && body_tag != "<body dir=\"ltr\">" &&
        !(body_tag.starts_with("<body lang=") &&
          body_tag.ends_with("style='word-wrap:break-word;text-justify-trim:punctuation'>") &&
          body_tag.find_first_of("&\\\r\n\t") == S::npos))
        return {};
    S tail = input.substr(end_tag + 1);
    auto eat = [&](S prefix) {
        if (!tail.starts_with(prefix))
            return false;
        tail.remove_prefix(prefix.size());
        return true;
    };
    auto open = [&](S tag) {
        if (!tail.starts_with(tag) || tail.size() <= tag.size() ||
            (tail[tag.size()] != ' ' && tail[tag.size()] != '>'))
            return false;
        auto n = tail.find('>');
        if (n == S::npos)
            return false;
        auto attributes = tail.substr(tag.size(), n - tag.size());
        constexpr S default_div = " style=\"font-family: Calibri, Helvetica, sans-serif; "
                                  "font-size: 12pt; color: rgb(0, 0, 0);\"";
        if (!attributes.empty()) {
            if (attributes.starts_with(" class=") && (tag == "<div" || tag == "<p")) {
                if (!ascii_token(attributes.substr(7)))
                    return false;
            } else if (attributes.starts_with(" lang=") && tag == "<span") {
                if (!ascii_token(attributes.substr(6)))
                    return false;
            } else if (tag != "<div" || attributes != default_div)
                return false;
        }
        tail.remove_prefix(n + 1);
        return true;
    };
    eat(nl);
    if (!open("<div"))
        return {};
    eat(nl);
    const bool para = open("<p");
    if (para && !open("<span"))
        return {};
    auto n = tail.find('<');
    if (!n || n == S::npos)
        return {};
    auto text = tail.substr(0, n);
    if (text.front() == ' ' || text.back() == ' ' || text.find("  ") != S::npos ||
        !std::all_of(text.begin(), text.end(),
                     [](unsigned char c) { return c >= 32 && c < 127 && c != '&'; }))
        return {};
    tail.remove_prefix(n);
    if (para) {
        eat("<o:p></o:p>");
        if (!eat("</span></p>"))
            return {};
    }
    if (!eat("</div>"))
        return {};
    eat(nl);
    if (!eat("</body>"))
        return {};
    eat(nl);
    if (!eat("</html>") || (!tail.empty() && tail != nl))
        return {};
    Encoder e;
    e.editor = true;
    if (auto at = body_tag.find(" link=\"#"); at != S::npos) {
        at += 8;
        if (at + 6 >= body_tag.size() || body_tag[at + 6] != '"')
            return {};
        for (auto& v : e.link) {
            auto a = body_tag.data() + at;
            auto r = std::from_chars(a, a + 2, v, 16);
            if (r.ec != std::errc{} || r.ptr != a + 2)
                return {};
            at += 2;
        }
    }
    std::string retained(input);
    retained.erase(marker, meta.size());
    if (!e.body(retained))
        return {};
    bool glyphs = false;
    auto decoded = original_rtf_html(e.out, 936, {}, &glyphs);
    // Check the inverse with the exact CP-specific declaration and its source
    // position. No substitutions in text, styles, URLs, comments or whitespace.
    if (!decoded.ok() || glyphs || decoded.value() != retained)
        return {};
    auto rtf = msg_lzfu_compress(e.out);
    if (!rtf)
        return {};
    return MsgEditorBody{std::string(text) + (para ? "\r\n\r\n" : "\r\n"), std::move(*rtf)};
}
// MS-OXRTFEX: fromtext. Font choices and the final paragraph are the
// independently observed Unicode file provider projection for text/1252.
std::optional<std::vector<uint8_t>> msg_plain_rtf(std::span<const uint8_t> text) {
    if (text.empty() || text.size() % 2 || text.size() > 128 * 1024)
        return {};
    std::string out =
        "{\\rtf1\\ansi\\ansicpg1252\\fromtext \\fbidis \\deff0{\\fonttbl\r\n"
        "{\\f0\\fswiss Arial;}\r\n{\\f1\\fmodern Courier New;}\r\n"
        "{\\f2\\fnil\\fcharset2 Symbol;}\r\n{\\f3\\fmodern\\fcharset0 Courier New;}}\r\n"
        "{\\colortbl\\red0\\green0\\blue0;\\red0\\green0\\blue255;}\r\n"
        "\\uc1\\pard\\plain\\deftab360 \\f0\\fs20 ";
    for (size_t i = 0; i < text.size(); i += 2) {
        const uint16_t c = uint16_t(text[i]) | (uint16_t(text[i + 1]) << 8);
        if ((c >= 0xd800 && c <= 0xdbff) &&
            (i + 3 >= text.size() || text[i + 3] < 0xdc || text[i + 3] > 0xdf))
            return {};
        if (c >= 0xdc00 && c <= 0xdfff && (i < 2 || text[i - 1] < 0xd8 || text[i - 1] > 0xdb))
            return {};
        if (c == '\r' && i + 3 < text.size() && text[i + 2] == '\n' && !text[i + 3]) {
            out += "\\par\r\n";
            i += 2;
        } else if (c == '\t')
            out += "\\tab ";
        else if (c >= ' ' && c < 127) {
            if (c == '{' || c == '}' || c == '\\')
                out += '\\';
            out += static_cast<char>(c);
        } else if (c >= 160) {
            // MS-OXRTFEX: signed UTF-16 code units with a one-character fallback.
            // Preserve surrogate pairs as two escapes, never encode lossy ANSI text.
            out += "\\u";
            out += std::to_string(c < 32768 ? int(c) : int(c) - 65536);
            out += '?';
        } else
            return {};
    }
    if (text[text.size() - 2] != '\n' || text.back())
        out += "\\par\r\n";
    out += '}';
    return msg_lzfu_compress(out);
}
std::optional<std::vector<uint8_t>> msg_html_rtf936(std::string_view encoded,
                                                    std::string_view decoded) {
    if (encoded.empty() || encoded.size() > 64 * 1024 || decoded.size() > 128 * 1024)
        return {};
    Encoder e;
    if (!e.body(encoded))
        return {};
    bool glyphs = false;
    auto check = original_rtf_html(e.out, 936, {}, &glyphs);
    if (!check.ok() || glyphs || check.value() != decoded)
        return {};
    return msg_lzfu_compress(e.out);
}
std::optional<MsgHtmlBodies> msg_encapsulate_html(std::span<const uint8_t> html, uint32_t cpid) {
    constexpr uint32_t supported[] = {936, 65001, 20127, 1252, 950, 932, 50220, 54936};
    if (html.empty() || html.size() > kMsgEncapsulationInput ||
        std::find(std::begin(supported), std::end(supported), cpid) == std::end(supported) ||
        std::find(html.begin(), html.end(), 0) != html.end())
        return {};
    util::ByteView bytes(html.data(), html.size());
    auto document = decode_mail_text(bytes, cpid);
    if (!document.ok())
        return {};
    auto visible = extract_body_text(BodyKind::html, bytes, cpid);
    constexpr auto unusable =
        (1u << unsigned(BodyGap::input_limit)) | (1u << unsigned(BodyGap::output_limit)) |
        (1u << unsigned(BodyGap::html_markup)) | (1u << unsigned(BodyGap::html_entity));
    if (!visible.ok() || (visible.value().gaps & unusable))
        return {};
    // MS-OXRTFEX 2.1.3: keep the complete HTML (including formatting, links and CIDs)
    // in the ignorable destination. RTF-only readers see the separate text rendition.
    // The same character/paragraph runs supply PR_BODY_W and its synchronized RTF.
    std::string raw = "{\\rtf1\\ansi\\ansicpg1252\\fromhtml1 \\deff0"
                      "{\\fonttbl{\\f0\\fswiss\\fcharset0 Arial;}}{\\*\\htmltag64}"
                      "\\uc1\\pard\\plain\\f0 {\\*\\htmltag ";
    MsgHtmlBodies result;
    auto append = [&](const std::string& utf8, bool plain) {
        if (utf8.empty() || utf8.size() > kMsgEncapsulationInput * 4)
            return false;
        std::wstring wide(utf8.size(), L'\0');
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), int(utf8.size()),
                                    wide.data(), int(wide.size()));
        if (n <= 0)
            return false;
        auto unit = [&](uint16_t c) {
            result.plain.push_back(static_cast<uint8_t>(c));
            result.plain.push_back(static_cast<uint8_t>(c >> 8));
        };
        for (int i = 0; i < n; ++i) {
            if (raw.size() > kMsgRtfBytes - 32)
                return false; // same bound as LZFu and the independent inverse
            uint16_t c = wide[i];
            bool crlf = c == '\r' && i + 1 < n && wide[i + 1] == '\n';
            if (crlf || (plain && (c == '\r' || c == '\n'))) {
                raw += "\\par ";
                if (crlf)
                    ++i;
                if (plain) {
                    unit('\r');
                    unit('\n');
                }
                continue;
            }
            if (plain)
                unit(c);
            if (c == '\t')
                raw += "\\tab ";
            else if (c >= 32 && c < 127) {
                if (c == '\\' || c == '{' || c == '}')
                    raw += '\\';
                raw += static_cast<char>(c);
            } else {
                // Signed UTF-16 units, including both halves of supplementary characters.
                raw += "\\u";
                raw += std::to_string(c < 32768 ? int(c) : int(c) - 65536);
                raw += '?';
            }
        }
        return true;
    };
    if (!append(document.value(), false))
        return {};
    raw += "}\\htmlrtf ";
    if (!visible.value().text.empty() && !append(visible.value().text, true))
        return {};
    raw += "\\htmlrtf0 }";
    auto inverse = original_rtf_html(raw, 1252, {});
    if (!inverse.ok() || inverse.value() != document.value())
        return {};
    auto packed = msg_lzfu_compress(raw);
    if (!packed)
        return {};
    result.rtf = std::move(*packed);
    return result;
}
} // namespace openmailstudio::msg
