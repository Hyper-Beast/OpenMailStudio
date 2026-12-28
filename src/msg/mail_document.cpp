#include "openmailstudio/msg/mail_document.h"

#include <algorithm>
#include <array>
#include <string_view>

#include "openmailstudio/msg/body_text.h"
#include "rtf_html.h"
#include "mime_base64.h"

namespace openmailstudio::msg {
namespace {
// RFC 2397. Only explicit base64 raster types whose signatures agree may
// enter the same isolated image pipeline as message-local attachments.
std::optional<InlineImage> data_image(std::string_view url) {
    auto comma = url.find(',');
    if (comma == url.npos || comma > 28)
        return {};
    std::string header(url.substr(0, comma));
    for (char& c : header)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    if (header != "data:image/png;base64" && header != "data:image/jpeg;base64" &&
        header != "data:image/gif;base64" && header != "data:image/bmp;base64")
        return {};
    auto payload = url.substr(comma + 1);
    if (payload.size() > (kInlineImageBytes + 2) / 3 * 4)
        return {};
    auto bytes = mime_base64(payload);
    if (!bytes || bytes->empty() || bytes->size() > kInlineImageBytes)
        return {};
    auto mime = raster_mime({bytes->data(), bytes->size()});
    if (mime.empty() || header != "data:" + mime + ";base64")
        return {};
    return InlineImage{std::move(mime), std::move(*bytes)};
}
// Outlook HTML can encode a Wingdings bullet (slot 0x9f) as the CP1252
// character U+0178. Limit the display substitution to a single marker run.
bool wingdings_style(std::string_view style) {
    auto trim = [](std::string_view s) {
        constexpr auto whitespace = " \t\r\n\f";
        s.remove_prefix(std::min(s.size(), s.find_first_not_of(whitespace)));
        return s.empty() ? s : s.substr(0, s.find_last_not_of(whitespace) + 1);
    };
    bool use_wingdings = false;
    while (!style.empty()) {
        auto end = style.find(';');
        auto declaration = style.substr(0, end);
        auto colon = declaration.find(':');
        if (colon != declaration.npos) {
            auto key = trim(declaration.substr(0, colon));
            if (key == "font-family") {
                auto value = declaration.substr(colon + 1);
                auto first = trim(value.substr(0, value.find(',')));
                use_wingdings = first == "wingdings" || first == "'wingdings'" ||
                                first == "\"wingdings\"";
            } else if (key == "font")
                use_wingdings = false;
        }
        if (end == style.npos)
            break;
        style.remove_prefix(end + 1);
    }
    return use_wingdings;
}
} // namespace

util::Result<std::string> reader_markup(const MailDocument& document, bool& simplified,
                                        BodyCancel cancel, bool* bitmap) {
    if (bitmap)
        *bitmap = false;
    const auto& bytes = document.bytes;
    std::string_view source(bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::string plain;
    simplified = false;
    if (document.kind == "rtf") {
        if (is_html_rtf(source)) {
            // Same de-encapsulation and symbol mapping as the accepted EML alternative.
            bool unmapped = false;
            auto html = original_rtf_html(source, document.codepage, cancel, &unmapped, true);
            if (!html.ok()) return html.error();
            if (unmapped) return util::make_error(util::ErrorKind::kUnsupported,"preview.rtf_glyph",0);
            return html;
        }
        auto styled = rtf_font_html(source, document.codepage, cancel, bitmap);
        if (styled.ok() || (cancel && cancel())) return styled;
        auto text = rtf_plain_alternative(source, document.codepage, cancel);
        if (!text.ok()) return text.error();
        plain = text.take();
        source = plain;
        simplified = true;
    } else if (document.kind != "plain")
        return util::make_error(util::ErrorKind::kUnsupported,"preview.body_kind",0);
    std::string html = "<pre style=\"white-space:pre-wrap;overflow-wrap:anywhere;font:inherit\">";
    for (size_t i=0;i<source.size();++i) {
        if (!(i%4096) && cancel && cancel())
            return util::make_error(util::ErrorKind::kBadField,"browse.canceled",0);
        if (source[i]=='&') html+="&amp;";
        else if (source[i]=='<') html+="&lt;";
        else if (source[i]=='>') html+="&gt;";
        else html+=source[i];
        if (html.size()>kBodyInputBytes-6)
            return util::make_error(util::ErrorKind::kUnsupported,"preview.document_limit",0);
    }
    html += "</pre>";
    return html;
}
util::Result<std::string> content_id(const std::string& value, bool url) {
    auto invalid = [] { return util::make_error(util::ErrorKind::kUnsupported, "preview.cid", 0); };
    if (value.empty() || value.size() > 1024)
        return invalid();
    std::string result;
    if (url) {
        if (value.size() < 4 || (value[0] != 'c' && value[0] != 'C') ||
            (value[1] != 'i' && value[1] != 'I') || (value[2] != 'd' && value[2] != 'D') ||
            value[3] != ':')
            return invalid();
        auto hex = [](char c) -> int {
            return c >= '0' && c <= '9'   ? c - '0'
                   : c >= 'a' && c <= 'f' ? c - 'a' + 10
                   : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                          : -1;
        };
        for (size_t i = 4; i < value.size(); ++i) {
            if (value[i] == '%') {
                if (i + 2 >= value.size() || hex(value[i + 1]) < 0 || hex(value[i + 2]) < 0)
                    return invalid();
                result += static_cast<char>((hex(value[i + 1]) << 4) | hex(value[i + 2]));
                i += 2;
            } else {
                if (value[i] == '?' || value[i] == '#')
                    return invalid();
                result += value[i];
            }
        }
    } else {
        result = value;
        if (result.size() >= 2 && result.front() == '<' && result.back() == '>')
            result = result.substr(1, result.size() - 2);
    }
    if (result.empty() || result.size() > 512 ||
        std::any_of(result.begin(), result.end(), [](unsigned char c) {
            return c <= 32 || c >= 127 || c == '<' || c == '>' || c == '"' || c == '\\';
        }))
        return invalid();
    return result;
}
std::string raster_mime(util::ByteView bytes) {
    auto starts = [&](std::string_view prefix) {
        return bytes.size() >= prefix.size() &&
               std::equal(prefix.begin(), prefix.end(), bytes.data(),
                          [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; });
    };
    if (starts(std::string_view("\x89PNG\r\n\x1a\n", 8)))
        return "image/png";
    if (starts(std::string_view("\xff\xd8\xff", 3)))
        return "image/jpeg";
    if (starts("GIF87a") || starts("GIF89a"))
        return "image/gif";
    if (starts("BM"))
        return "image/bmp";
    return {};
}
util::Result<PreparedHtml> prepare_preview_html(const std::string& html, uint64_t generation,
                                                BodyCancel cancel, bool mark_links) {
    auto canceled = [] {
        return util::make_error(util::ErrorKind::kBadField, "browse.canceled", 0);
    };
    if (cancel && cancel())
        return canceled();
    auto invalid = [] {
        return util::make_error(util::ErrorKind::kUnsupported, "preview.html", 0);
    };
    if (!generation || html.size() > kBodyInputBytes)
        return invalid();
    PreparedHtml result;
    auto lower = [](std::string value) {
        for (auto& c : value)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return value;
    };
    auto space = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
    };
    const auto folded = lower(html);
    auto decode_attribute = [&](std::string_view value) -> std::string {
        std::string out;
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] != '&') {
                out += value[i];
                continue;
            }
            auto end = value.find(';', i + 1);
            if (end == std::string_view::npos || end - i > 12)
                return {};
            auto name = value.substr(i + 1, end - i - 1);
            unsigned c = name == "amp"    ? '&'
                         : name == "quot" ? '"'
                         : name == "apos" ? '\''
                         : name == "lt"   ? '<'
                         : name == "gt"   ? '>'
                                          : 0;
            if (!name.empty() && name[0] == '#') {
                unsigned base = name.size() > 1 && (name[1] == 'x' || name[1] == 'X') ? 16 : 10;
                auto start = base == 16 ? 2u : 1u;
                if (start == name.size())
                    return {};
                c = 0;
                for (size_t n = start; n < name.size(); ++n) {
                    auto ch = name[n];
                    unsigned digit = ch >= '0' && ch <= '9'                 ? ch - '0'
                                     : base == 16 && ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                                     : base == 16 && ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                                                            : 255;
                    if (digit >= base || c > 127 / base)
                        return {};
                    c = c * base + digit;
                }
            }
            if (!c || c > 126)
                return {};
            out += static_cast<char>(c);
            i = end;
        }
        out.erase(0, out.find_first_not_of(" \t\r\n\f"));
        while (!out.empty() && space(out.back()))
            out.pop_back();
        return out;
    };
    size_t copied = 0;
    bool anchor = false;
    size_t link_growth=0;
    for (size_t at = 0; at < html.size();) {
        if ((at & 4095) == 0 && cancel && cancel())
            return canceled();
        if (html[at] != '<') {
            auto prefix=mark_links && !anchor && (html[at]=='h' || html[at]=='H') ?
                (folded.compare(at,8,"https://")==0 ? 8u : folded.compare(at,7,"http://")==0 ? 7u : 0u) : 0u;
            if (prefix) {
                size_t end=at+prefix;
                int parens=0,brackets=0;
                while (end<html.size()) {
                    unsigned char c=html[end];
                    if (c<=32 || c>=127 || c=='<' || c=='>' || c=='"' || c=='\'' || c=='\\') break;
                    if ((c==')' && !parens) || (c==']' && !brackets)) break;
                    parens+=(c=='(')-(c==')'); brackets+=(c=='[')-(c==']');
                    ++end;
                }
                auto tail=end;
                while (tail>at+prefix && std::string_view(".,!:").find(html[tail-1])!=std::string_view::npos) --tail;
                // Limit optional decoration so it cannot crowd a large, otherwise readable
                // document out of the preview. Only raw ASCII text, never markup or attributes,
                // is copied into the quoted href. Entities remain encoded in both copies.
                auto size=tail-at;
                if (tail>at+prefix && size<=8192 && html[at+prefix]!='/' &&
                    html.size()+link_growth+size+32 <= kBodyInputBytes-8192) {
                    result.html.append(html,copied,at-copied);
                    result.html+="<a href=\"";
                    result.html.append(html,at,size);
                    result.html+="\">";
                    result.html.append(html,at,size);
                    result.html+="</a>";
                    copied=tail; link_growth+=size+15;
                }
                at=end;
                continue;
            }
            ++at;
            continue;
        }
        if (html.compare(at, 4, "<!--") == 0) {
            if (html.compare(at + 4, 1, ">") == 0) { at += 5; continue; }
            if (html.compare(at + 4, 2, "->") == 0) { at += 6; continue; }
            auto end = html.find("-->", at + 4);
            if (end == std::string::npos)
                return invalid();
            at = end + 3;
            continue;
        }
        size_t p = at + 1, name_start = p;
        // In the HTML data state, e.g. "1 < 2" is text. Do not consume the
        // next real tag as attributes of an empty tag.
        const auto first = p + (p < html.size() && html[p] == '/' ? 1 : 0);
        if (first >= html.size() ||
            (!(folded[first] >= 'a' && folded[first] <= 'z') &&
             html[first] != '!' && html[first] != '?')) {
            ++at;
            continue;
        }
        // WHATWG HTML 13.2.5.8: after an initial ASCII letter, punctuation/digits remain
        // part of the name until whitespace, slash or >. Never treat img-custom as img.
        if (p < html.size() &&
            ((html[p] >= 'a' && html[p] <= 'z') || (html[p] >= 'A' && html[p] <= 'Z'))) {
            while (p < html.size() && !space(html[p]) && html[p] != '/' && html[p] != '>')
                ++p;
            if (p - at > 64 * 1024)
                return invalid();
        }
        auto tag = lower(html.substr(name_start, p - name_start));
        if (tag=="a") anchor=true;
        else if (folded.compare(at,3,"</a")==0 && at+3<html.size() &&
                 (space(html[at+3]) || html[at+3]=='>' || html[at+3]=='/')) anchor=false;
        bool saw_src = false;
        bool saw_style = false;
        std::string_view marker_style;
        while (p < html.size() && html[p] != '>') {
            if (cancel && cancel())
                return canceled();
            if (p - at > 64 * 1024)
                return invalid();
            if (space(html[p]) || html[p] == '/') {
                ++p;
                continue;
            }
            size_t key_start = p;
            while (p < html.size() && !space(html[p]) && html[p] != '=' && html[p] != '>' && html[p] != '/')
                ++p;
            auto key = lower(html.substr(key_start, p - key_start));
            bool image_source = tag == "img" && key == "src" && !saw_src;
            if (tag == "img" && key == "src")
                saw_src = true; // Includes an empty/boolean first attribute.
            // Like src, only the first style attribute participates in HTML rendering.
            const bool first_style = key == "style" && !saw_style;
            saw_style |= first_style;
            while (p < html.size() && space(html[p]))
                ++p;
            if (p == html.size() || html[p] != '=')
                continue;
            ++p;
            while (p < html.size() && space(html[p]))
                ++p;
            char quote = p < html.size() && (html[p] == '\'' || html[p] == '"') ? html[p++] : 0;
            size_t value_start = p;
            while (p < html.size() &&
                   (quote ? html[p] != quote : !space(html[p]) && html[p] != '>'))
                ++p;
            if (p == html.size())
                return invalid();
            size_t value_end = p;
            if (quote)
                ++p;
            if (first_style && (tag == "span" || tag == "font") && value_end - value_start <= 4096)
                marker_style = std::string_view(folded).substr(value_start, value_end - value_start);
            if (!image_source)
                continue;
            auto url = decode_attribute(
                std::string_view(html).substr(value_start, value_end - value_start));
            // Detect a web reference even if its query contains a literal unescaped '&'.
            // Report its presence only; never include an address in UI status or fetch it.
            size_t start=value_start;
            while(start<value_end && space(html[start])) ++start;
            auto web=[](std::string_view s){return s.starts_with("https://") || s.starts_with("http://") || s.starts_with("//");};
            result.external_images |= web(std::string_view(folded).substr(start,value_end-start)) || web(lower(url));
            std::string target;
            const auto count = result.images.size() + result.embedded.size();
            auto next_url = [&] {
                return "https://mail.invalid/" + std::to_string(generation) + "/image/" +
                       std::to_string(count);
            };
            auto cid = content_id(url, true);
            if (cid.ok()) {
                auto uri = std::find_if(result.images.begin(), result.images.end(),
                                        [&](const auto& e) { return e.second == cid.value(); });
                if (uri != result.images.end())
                    target = uri->first;
                else {
                    if (count == 64)
                        return invalid();
                    target = next_url();
                    result.images.emplace(target, cid.take());
                }
            } else if (auto image = data_image(url)) {
                if (count == 64)
                    return invalid();
                target = next_url();
                result.embedded.emplace(target, std::move(*image));
            } else
                continue;
            result.html.append(html, copied, value_start - copied);
            result.html += target;
            copied = value_end;
            if (result.html.size() > kBodyInputBytes)
                return invalid();
        }
        if (p == html.size())
            return invalid();
        at = p + 1;
        if (!marker_style.empty()) {
            auto text = std::string_view(folded).substr(at);
            for (std::string_view glyph : {"Ÿ", "&#376;", "&#x178;", "&#159;", "&#x9f;"}) {
                if (!text.starts_with(glyph) ||
                    !text.substr(glyph.size()).starts_with("</" + tag + ">"))
                    continue;
                // Decode styles only for a possible standalone glyph, never for ordinary runs.
                if (!wingdings_style(decode_attribute(marker_style)))
                    break;
                result.html.append(html, copied, at - copied);
                result.html += "•";
                at += glyph.size();
                copied = at;
                break;
            }
        }
        // WHATWG HTML 13.2.6.4.7 (in body): plaintext consumes the entire remaining source;
        // xmp/iframe/noembed and in-head noframes use the generic RAWTEXT algorithm.
        // Mail scripting is disabled, so noscript is parsed as ordinary markup here.
        if (tag == "plaintext")
            break;
        if (tag == "script" || tag == "style" || tag == "textarea" || tag == "title" ||
            tag == "xmp" || tag == "iframe" || tag == "noembed" || tag == "noframes") {
            // Do not rewrite apparent img tags inside HTML raw-text/RCDATA elements.
            auto needle = "</" + tag;
            auto close = folded.find(needle, at);
            while (close != std::string::npos) {
                auto end = close + needle.size();
                if (end < html.size() && (space(html[end]) || html[end] == '>' || html[end] == '/'))
                    break;
                close = folded.find(needle, end);
            }
            if (close == std::string::npos)
                return invalid();
            at = close;
        }
    }
    result.html.append(html, copied, html.size() - copied);
    if (cancel && cancel())
        return canceled();
    if (result.html.size() > kBodyInputBytes)
        return invalid();
    return result;
}
} // namespace openmailstudio::msg
