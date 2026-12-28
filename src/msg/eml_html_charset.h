#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "openmailstudio/util/status.h"

namespace openmailstudio::msg {
namespace eml_html {
inline bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}
inline bool equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        auto c = a[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != b[i])
            return false;
    }
    return true;
}
struct Attribute {
    size_t start = 0, length = 0;
    bool present = false;
};
// Input has ALREADY been strictly decoded using the property type/codepage/BOM.
// WHATWG HTML 4.2.5 (charset / Encoding declaration state): synchronize only real
// meta attributes with the new UTF-8 representation, never infer source encoding here.
// This bounded lexical pass preserves markup, comments, raw text and other attributes.
using AttributeVisitor = std::function<util::Result<std::string>(
    std::string_view, std::string_view, std::string_view, std::string_view)>;
struct SourceEncoding {
    std::string_view label;
    bool matches = false;
};
inline util::Result<std::string> utf8_declarations(std::string_view input,
                                                   const AttributeVisitor& visitor = {},
                                                   bool rewrite_declarations = true,
                                                   SourceEncoding* encoding = nullptr) {
    auto bad = [] {
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.html_markup", 0);
    };
    std::string out;
    std::vector<std::pair<Attribute, std::string>> edits;
    auto edit = [&](Attribute attr, std::string replacement) -> bool {
        if (edits.size() >= 65536)
            return false;
        edits.emplace_back(attr, std::move(replacement));
        return true;
    };
    size_t at = 0, copied = 0;
    bool has_encoding = false, all_match = true;
    while ((at = input.find('<', at)) != input.npos) {
        if (input.substr(at, 4) == "<!--") {
            auto end = input.find("-->", at + 4);
            if (end == input.npos)
                return bad();
            at = end + 3;
            continue;
        }
        ++at;
        if (at == input.size())
            break;
        if (input[at] == '!' || input[at] == '?') {
            auto end = input.find('>', at);
            if (end == input.npos)
                return bad();
            at = end + 1;
            continue;
        }
        const bool closing = input[at] == '/';
        if (closing)
            ++at;
        auto start = at;
        if (at == input.size() ||
            !((input[at] >= 'a' && input[at] <= 'z') || (input[at] >= 'A' && input[at] <= 'Z')))
            continue;
        while (at < input.size() && !space(input[at]) && input[at] != '/' && input[at] != '>')
            ++at;
        auto name = input.substr(start, at - start);
        const bool meta = !closing && equal(name, "meta");
        Attribute charset, content, equiv;
        std::vector<std::pair<std::string_view, Attribute>> attributes;
        std::string_view relationship;
        bool closed = false;
        while (at < input.size()) {
            while (at < input.size() && (space(input[at]) || input[at] == '/'))
                ++at;
            if (at == input.size())
                break;
            if (input[at] == '>') {
                ++at;
                closed = true;
                break;
            }
            start = at;
            while (at < input.size() && !space(input[at]) && input[at] != '=' && input[at] != '/' &&
                   input[at] != '>')
                ++at;
            auto key = input.substr(start, at - start);
            if (at == start)
                return bad();
            while (at < input.size() && space(input[at]))
                ++at;
            Attribute attr{at, 0, true};
            if (at < input.size() && input[at] == '=') {
                ++at;
                while (at < input.size() && space(input[at]))
                    ++at;
                const char quote =
                    at < input.size() && (input[at] == '\'' || input[at] == '"') ? input[at++] : 0;
                attr.start = at;
                while (at < input.size() &&
                       (quote ? input[at] != quote : !space(input[at]) && input[at] != '>'))
                    ++at;
                attr.length = at - attr.start;
                if (quote && at == input.size())
                    return bad();
                if (quote)
                    ++at;
            } else if (meta &&
                       (equal(key, "charset") || equal(key, "content") || equal(key, "http-equiv")))
                return bad();
            if (meta) {
                auto target = equal(key, "charset")      ? &charset
                              : equal(key, "content")    ? &content
                              : equal(key, "http-equiv") ? &equiv
                                                         : nullptr;
                if (target) {
                    if (target->present)
                        return bad();
                    *target = attr;
                }
            }
            if (!closing && visitor) {
                if (attributes.size() >= 65536)
                    return bad();
                attributes.emplace_back(key, attr);
                // HTML uses the first instance of a duplicate attribute.
                if (equal(key, "rel") && relationship.data() == nullptr)
                    relationship = input.substr(attr.start, attr.length);
            }
        }
        if (!closed)
            return bad();
        for (const auto& [key, attr] : attributes) {
            auto value = input.substr(attr.start, attr.length);
            auto changed = visitor(name, key, value, relationship);
            if (!changed.ok())
                return changed.error();
            if (changed.value() != value && !edit(attr, changed.take()))
                return bad();
        }
        if (meta) {
            const bool content_type =
                equiv.present && equal(input.substr(equiv.start, equiv.length), "content-type");
            // Character references in pragma names need a full HTML parser; refuse ambiguity.
            if (equiv.present && input.substr(equiv.start, equiv.length).find('&') != input.npos)
                return bad();
            if (content_type && !content.present)
                return bad();
            if (encoding && charset.present) {
                has_encoding = true;
                all_match &= equal(input.substr(charset.start, charset.length), encoding->label);
            }
            if (encoding && content_type) {
                has_encoding = true;
                auto mime = input.substr(content.start, content.length);
                auto pos = mime.find(';');
                if (pos == mime.npos || !equal(mime.substr(0, pos), "text/html"))
                    all_match = false;
                else {
                    mime.remove_prefix(pos + 1);
                    while (!mime.empty() && space(mime.front()))
                        mime.remove_prefix(1);
                    all_match &= equal(mime.substr(0, 8), "charset=") &&
                                 equal(mime.substr(8 > mime.size() ? mime.size() : 8), encoding->label);
                }
            }
            if (rewrite_declarations && charset.present && !edit(charset, "utf-8"))
                return bad();
            if (rewrite_declarations && content_type && !edit(content, "text/html;charset=utf-8"))
                return bad();
        }
        // HTML raw-text/RCDATA content is not a sequence of tags. Scripting is disabled
        // in mail clients; also preserve noscript literally to avoid environment-dependent edits.
        if (!closing &&
            (equal(name, "script") || equal(name, "style") || equal(name, "title") ||
             equal(name, "textarea") || equal(name, "xmp") || equal(name, "iframe") ||
             equal(name, "noembed") || equal(name, "noframes") || equal(name, "noscript"))) {
            const auto raw_start = at;
            while ((at = input.find("</", at)) != input.npos) {
                const auto end = at + 2 + name.size();
                if (equal(input.substr(at + 2, name.size()), name) && end < input.size() &&
                    (space(input[end]) || input[end] == '>' || input[end] == '/'))
                    break;
                at += 2;
            }
            // Script double-escaped states require a full tokenizer. Never edit past an
            // apparent close when the legacy escaped-script syntax might keep it as text.
            if (equal(name, "script") &&
                input.substr(raw_start, at == input.npos ? at : at - raw_start).find("<!--") !=
                    input.npos)
                return bad();
            if (equal(name, "style") && visitor) {
                auto value = input.substr(raw_start, at == input.npos ? at : at - raw_start);
                auto changed = visitor(name, "#style", value, {});
                if (!changed.ok())
                    return changed.error();
                if (changed.value() != value &&
                    !edit({raw_start, value.size(), true}, changed.take()))
                    return bad();
            }
            if (at == input.npos)
                break;
        } else if (!closing && equal(name, "plaintext"))
            break;
    }
    std::sort(edits.begin(), edits.end(),
              [](const auto& a, const auto& b) { return a.first.start < b.first.start; });
    for (const auto& [attr, replacement] : edits) {
        if (attr.start < copied)
            return bad();
        out.append(input.substr(copied, attr.start - copied));
        out += replacement;
        copied = attr.start + attr.length;
    }
    out.append(input.substr(copied));
    if (encoding)
        encoding->matches = has_encoding && all_match;
    return out;
}
} // namespace eml_html
} // namespace openmailstudio::msg
