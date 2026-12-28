#pragma once

#include <cctype>
#include <map>
#include <set>

#include "eml_html_charset.h"

namespace openmailstudio::msg::eml_html {
inline int hex_digit(char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}
// Attribute references are decoded before the RFC 2392 URL percent decoding. The
// original markup is retained when no CID mapping is needed. Unsupported entity
// forms in a CID URL are refused rather than silently changing its target.
inline std::string attribute_text(std::string_view input) {
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] != '&') {
            out += input[i];
            continue;
        }
        auto end = input.find(';', i + 1);
        if (end == input.npos || end - i > 12) {
            out += input[i];
            continue;
        }
        auto name = input.substr(i + 1, end - i - 1);
        unsigned c = name == "amp"      ? '&'
                     : name == "quot"   ? '"'
                     : name == "apos"   ? '\''
                     : name == "lt"     ? '<'
                     : name == "gt"     ? '>'
                     : name == "colon"  ? ':'
                     : name == "commat" ? '@'
                                        : 0;
        if (name.starts_with('#')) {
            bool hexadecimal = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
            unsigned radix = hexadecimal ? 16 : 10;
            c = 0;
            for (size_t at = hexadecimal ? 2 : 1; at < name.size(); ++at) {
                auto digit = hex_digit(name[at]);
                if (digit < 0 || unsigned(digit) >= radix || c > 126 / radix) {
                    c = 0;
                    break;
                }
                c = c * radix + unsigned(digit);
            }
        }
        if (!c || c > 126) {
            out.append(input.substr(i, end - i + 1));
        } else
            out += char(c);
        i = end;
    }
    return out;
}
inline util::Result<std::string>
cid_url(std::string_view input, const std::map<std::string, std::string>& ids, bool entities = true,
        std::set<std::string>* missing = nullptr, std::set<std::string>* referenced = nullptr) {
    auto value = entities ? attribute_text(input) : std::string(input);
    auto start = value.find_first_not_of(" \t\r\n\f");
    if (start == value.npos || !equal(std::string_view(value).substr(start, 4), "cid:"))
        return std::string(input);
    auto end = value.find_last_not_of(" \t\r\n\f") + 1;
    std::string decoded;
    for (size_t i = start + 4; i < end; ++i) {
        if (value[i] == '%') {
            if (i + 2 >= end || hex_digit(value[i + 1]) < 0 || hex_digit(value[i + 2]) < 0)
                return util::make_error(util::ErrorKind::kUnsupported, "eml_export.cid_url", 0);
            decoded += char(hex_digit(value[i + 1]) * 16 + hex_digit(value[i + 2]));
            i += 2;
        } else
            decoded += value[i];
    }
    auto found = ids.find(decoded);
    if (found == ids.end() && missing) {
        if (missing->size() >= 4096)
            return util::make_error(util::ErrorKind::kUnsupported, "eml_export.cid_limit", 0);
        missing->insert(decoded);
        return std::string(input);
    }
    if (found == ids.end())
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.cid_missing", 0);
    if (found->second.empty())
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.cid_ambiguous", 0);
    if (referenced)
        referenced->insert(decoded);
    return found->second == decoded ? std::string(input) : "cid:" + found->second;
}
inline util::Result<std::string> css_urls(std::string_view input,
                                          const std::map<std::string, std::string>& ids,
                                          std::set<std::string>* missing = nullptr,
                                          std::set<std::string>* referenced = nullptr) {
    std::string out;
    size_t copied = 0;
    for (size_t at = 0; at < input.size();) {
        if (input.substr(at, 2) == "/*") {
            auto end = input.find("*/", at + 2);
            at = end == input.npos ? input.size() : end + 2;
        } else if (input[at] == '\'' || input[at] == '"') {
            auto quote = input[at++];
            while (at < input.size()) {
                if (input[at++] == quote)
                    break;
                if (input[at - 1] == '\\' && at < input.size())
                    ++at;
            }
        } else if (equal(input.substr(at, 4), "url(") &&
                   (!at ||
                    !(std::isalnum(static_cast<unsigned char>(input[at - 1])) ||
                      input[at - 1] == '-' || input[at - 1] == '_' || input[at - 1] == '\\'))) {
            at += 4;
            while (at < input.size() && space(input[at]))
                ++at;
            const char quote =
                at < input.size() && (input[at] == '\'' || input[at] == '"') ? input[at++] : 0;
            auto begin = at;
            while (at < input.size() && (quote ? input[at] != quote : input[at] != ')'))
                ++at;
            auto value = input.substr(begin, at - begin);
            auto mapped = cid_url(value, ids, false, missing, referenced);
            if (!mapped.ok())
                return mapped.error();
            if (mapped.value() != value) {
                out.append(input.substr(copied, begin - copied));
                out += mapped.value();
                copied = at;
            }
            if (at < input.size())
                ++at;
        } else
            ++at;
    }
    out.append(input.substr(copied));
    return out;
}
inline util::Result<std::string> cid_links(std::string_view input,
                                           const std::map<std::string, std::string>& ids,
                                           std::set<std::string>* missing = nullptr,
                                           std::set<std::string>* referenced = nullptr) {
    return utf8_declarations(
        input,
        [&](std::string_view tag, std::string_view key, std::string_view value,
            std::string_view relationship) -> util::Result<std::string> {
            // WHATWG HTML URL attributes, including VML's src and SVG's
            // xlink:href.
            const bool src = equal(key, "src") &&
                             (equal(tag, "img") || equal(tag, "input") || equal(tag, "iframe") ||
                              equal(tag, "script") || equal(tag, "source") || equal(tag, "audio") ||
                              equal(tag, "video") || equal(tag, "embed") || equal(tag, "frame") ||
                              equal(tag, "v:imagedata") || equal(tag, "v:fill"));
            const bool href = equal(key, "href") &&
                              (equal(tag, "a") || equal(tag, "area") || equal(tag, "base") ||
                               equal(tag, "link") || equal(tag, "image") || equal(tag, "use"));
            if (equal(tag, "link") && equal(key, "href")) {
                // WHATWG HTML 4.6.8: rel defines whether link creates an external
                // resource. Unknown/metadata relations (e.g. Office authoring links)
                // do not prove a displayed MIME resource is missing. Keep the URL
                // verbatim if unavailable, but map an existing CID if necessary.
                auto rel = attribute_text(relationship);
                bool resource = false;
                for (size_t start = 0; start < rel.size();) {
                    while (start < rel.size() && space(rel[start]))
                        ++start;
                    auto end = start;
                    while (end < rel.size() && !space(rel[end]))
                        ++end;
                    auto token = std::string_view(rel).substr(start, end - start);
                    resource |= equal(token, "stylesheet") || equal(token, "icon") ||
                                equal(token, "preload") || equal(token, "modulepreload") ||
                                equal(token, "prefetch") || equal(token, "manifest");
                    start = end;
                }
                auto mapped = cid_url(value, ids, true, resource ? missing : nullptr, referenced);
                if (!resource && !mapped.ok() && mapped.error().field == "eml_export.cid_missing")
                    return std::string(value);
                return mapped;
            }
            if (src || href || equal(key, "background") ||
                (equal(key, "poster") && equal(tag, "video")) ||
                (equal(key, "data") && equal(tag, "object")) || equal(key, "xlink:href"))
                return cid_url(value, ids, true, missing, referenced);
            if (equal(key, "style")) {
                auto decoded = attribute_text(value);
                auto changed = css_urls(decoded, ids, missing, referenced);
                if (!changed.ok())
                    return changed.error();
                if (changed.value() == decoded)
                    return std::string(value);
                std::string encoded;
                for (auto c : changed.value())
                    encoded += c == '&'    ? "&amp;"
                               : c == '"'  ? "&quot;"
                               : c == '\'' ? "&#39;"
                               : c == '<'  ? "&lt;"
                               : c == '>'  ? "&gt;"
                                           : std::string(1, c);
                return encoded;
            }
            if (key == "#style")
                return css_urls(value, ids, missing, referenced);
            // srcset is a URL-list grammar, not a single URL attribute.
            // Keep non-CID lists; refuse CID lists until parsed in full.
            const auto has_cid = [&] {
                auto decoded = attribute_text(value);
                for (size_t i = 0; i + 4 <= decoded.size(); ++i)
                    if (equal(std::string_view(decoded).substr(i, 4), "cid:")) return true;
                return false;
            };
            if (equal(key, "srcset") && has_cid())
                return util::make_error(util::ErrorKind::kUnsupported, "eml_export.cid_context", 0);
            return std::string(value);
        }, false); // The body builder already selected and validated the MIME charset.
}
} // namespace openmailstudio::msg::eml_html
