#include "body_text_internal.h"
#include <array>
#include <charconv>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include "html_text_style.h"

namespace openmailstudio::msg::body_detail {
// HTML character references: WHATWG HTML, named character references and numeric references.
// Unknown named references remain visible and make extraction explicitly incomplete.
std::string entities(std::string_view in, BodyText& body, bool attribute = false) {
    struct Ref {
        std::string_view name;
        uint32_t first, second;
        bool legacy;
    };
    static constexpr Ref named[] = {
#include "html_entities.inc"
    };
    constexpr uint32_t c1[] = {0x20ac, 0x81,   0x201a, 0x192,  0x201e, 0x2026, 0x2020, 0x2021,
                               0x2c6,  0x2030, 0x160,  0x2039, 0x152,  0x8d,   0x17d,  0x8f,
                               0x90,   0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
                               0x2dc,  0x2122, 0x161,  0x203a, 0x153,  0x9d,   0x17e,  0x178};
    auto alnum = [](char c) { return alpha(c) || (c >= '0' && c <= '9'); };
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        if (in[i] != '&') {
            out += in[i++];
            continue;
        }
        size_t start = i + 1, end = start;
        if (start < in.size() && in[start] == '#') {
            ++start;
            bool hexadecimal = start < in.size() && (in[start] == 'x' || in[start] == 'X');
            if (hexadecimal)
                ++start;
            uint32_t c = 0;
            auto parsed =
                std::from_chars(in.data() + start, in.data() + in.size(), c, hexadecimal ? 16 : 10);
            if (parsed.ptr != in.data() + start) {
                if (parsed.ec != std::errc{} || !c || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
                    c = 0xfffd;
                else if (c >= 128 && c <= 159)
                    c = c1[c - 128];
                text_encoding::append_utf8(out, c);
                i = static_cast<size_t>(parsed.ptr - in.data());
                if (i < in.size() && in[i] == ';')
                    ++i;
                continue;
            }
            body.partial(BodyGap::html_entity);
        } else {
            while (end < in.size() && end - start < 31 && alnum(in[end]))
                ++end;
            bool matched = false;
            for (size_t stop = end; stop > start; --stop) {
                auto name = in.substr(start, stop - start);
                auto ref = std::lower_bound(
                    std::begin(named), std::end(named), name,
                    [](const Ref& ref, std::string_view key) { return ref.name < key; });
                bool semi = stop < in.size() && in[stop] == ';';
                if (ref == std::end(named) || ref->name != name || (!semi && !ref->legacy))
                    continue;
                if (!semi && attribute && stop < in.size() && (alnum(in[stop]) || in[stop] == '='))
                    break;
                auto cp = ref->first;
                // Preserve the established text-search whitespace convention.
                if (!attribute && (cp == 160 || cp == 0x2002 || cp == 0x2003 || cp == 0x2009))
                    cp = 32;
                text_encoding::append_utf8(out, cp);
                if (ref->second)
                    text_encoding::append_utf8(out, ref->second);
                i = stop + (semi ? 1u : 0u);
                matched = true;
                break;
            }
            if (matched)
                continue;
            if (end > start && end < in.size() && in[end] == ';')
                body.partial(BodyGap::html_entity);
        }
        out += in[i++];
    }
    return out;
}
Result<BodyText> html_text(std::string_view input, BodyCancel cancel, bool search) {
    Output out, candidate;
    std::optional<Output> visible_variant;
    out.body.kind = "html";
    std::string hidden;
    unsigned hidden_depth = 0;
    unsigned pre = 0;
    // Word/Outlook frequently repeat exactly the same style on every span or cell.
    // Keys borrow the current decoded document; retain no mail data across parses.
    std::unordered_map<std::string_view, html_style::Inline> styles;
    std::optional<bool> local_css_only;
    auto isolated_inline = [&]() {
        if (!local_css_only.has_value()) {
            // Reject possible stylesheet sources even if they appear after the element.
            // False positives merely leave the projection partial.
            local_css_only = true;
            for (size_t p = input.find('<'); p != input.npos; p = input.find('<', p + 1)) {
                auto tail = input.substr(p + 1);
                if (!tail.empty() &&
                    (tail.front() == 's' || tail.front() == 'S' || tail.front() == 'l' ||
                     tail.front() == 'L' || tail.front() == '?')) {
                    auto prefix = lower(tail.substr(0, 5));
                    if (prefix.starts_with("style") || prefix.starts_with("link") ||
                        prefix.starts_with("?xml")) {
                        local_css_only = false;
                        break;
                    }
                }
            }
        }
        return *local_css_only;
    };
    // Search has a second projection: keep client-dependent text, but never promote
    // it to a visible hit. This projection is not used to display the original mail.
    struct Scope {
        std::string tag;
        bool maybe, ignore, boundary;
    };
    std::vector<Scope> scopes;
    unsigned conditions = 0;
    std::optional<html_style::SheetHints> sheets;
    auto sheet_rules = [&]() -> const html_style::SheetHints& {
        if (sheets)
            return *sheets;
        auto& found = sheets.emplace();
        if (isolated_inline())
            return found;
        for (size_t i = input.find('<'); i != input.npos && !found.global;
             i = input.find('<', i + 1)) {
            auto tail = input.substr(i + 1);
            auto is = [&](std::string_view name) {
                return tail.size() > name.size() &&
                       ascii_equals(tail.substr(0, name.size()), name) &&
                       (space(tail[name.size()]) || tail[name.size()] == '>' ||
                        tail[name.size()] == '/');
            };
            if (!is("style") && !is("link"))
                continue;
            auto end = input.find('>', i + 1);
            if (end == input.npos || end - i > 16384) {
                found.global = true;
                break;
            }
            if (is("link")) {
                found.global = lower(input.substr(i, end - i)).find("stylesheet") != input.npos;
                i = end;
                continue;
            }
            auto close = end;
            do {
                close = input.find('<', close + 1);
            } while (close != input.npos && !ascii_equals(input.substr(close, 7), "</style"));
            if (close == input.npos || close - end > 65536) {
                found.global = true;
                break;
            }
            found.sheet(lower(input.substr(end + 1, close - end - 1)));
            i = close;
        }
        return found;
    };
    bool maybe = false, ignore = false, extra = false, pending_boundary = false;
    bool split_branches = false;
    auto boundary = [&] {
        split_branches = true;
        if (!extra)
            pending_boundary = true;
        if (extra && !candidate.body.text.empty() && candidate.body.text.back() != '\0')
            candidate.append(std::string_view("\0", 1), true);
        candidate.pending_space = false;
    };
    auto route = [&](auto emit) {
        if (!search) {
            emit(out);
            return;
        }
        if (ignore)
            return;
        const bool uncertain = maybe || conditions || sheet_rules().global;
        if (uncertain && !extra) {
            candidate.body.text = out.body.text;
            candidate.pending_space = out.pending_space;
            extra = true;
            if (pending_boundary)
                boundary();
        }
        if (extra)
            emit(candidate);
        // A phrase may cross an uncertain visible span and an omitted hidden
        // sibling. Keep the rendition with hidden branches omitted as well.
        if (hidden.empty() && !conditions) {
            if (uncertain && !visible_variant) {
                visible_variant.emplace();
                visible_variant->body.text = out.body.text;
                visible_variant->pending_space = out.pending_space;
            }
            if (visible_variant)
                emit(*visible_variant);
        }
        if (!uncertain)
            emit(out);
    };
    auto append = [&](std::string_view text, bool preserve) {
        route([&](Output& dest) { dest.append(text, preserve); });
    };
    auto shown = [&] { return search ? !ignore : hidden.empty(); };
    for (size_t i = 0; i < input.size();) {
        if (stopped(cancel))
            return bad("body.canceled");
        if (search && input[i] == '<') {
            // Word uses both downlevel-hidden and downlevel-revealed conditional comments.
            auto tail = input.substr(i);
            auto starts = [&](std::string_view prefix) {
                return ascii_equals(tail.substr(0, prefix.size()), prefix);
            };
            const bool wrapped = starts("<!--[if");
            if (wrapped || starts("<![if")) {
                const auto prefix = wrapped ? 7u : 5u;
                auto stop = tail.substr(0, 1024).find("]>");
                if (tail.size() > prefix && space(tail[prefix]) && stop != tail.npos) {
                    boundary();
                    ++conditions;
                    out.body.partial(BodyGap::html_conditional);
                    i += stop + 2;
                    if (input.substr(i, 5) == "<!-->")
                        i += 5;
                    else if (input.substr(i, 8) == "<!-- -->")
                        i += 8;
                    continue;
                }
            }
            size_t end = starts("<!--<![endif]-->") ? 16
                         : starts("<![endif]-->")   ? 12
                         : starts("<![endif]>")     ? 10
                                                    : 0;
            if (end && conditions) {
                boundary();
                --conditions;
                i += end;
                continue;
            }
        }
        if (input.substr(i, 4) == "<!--") {
            if (input.substr(i + 4, 1) == ">") {
                i += 5;
                continue;
            }
            if (input.substr(i + 4, 2) == "->") {
                i += 6;
                continue;
            }
            auto end = input.find("-->", i + 4);
            if (end == std::string_view::npos) {
                out.body.partial(BodyGap::html_markup);
                break;
            }
            auto comment = html_style::trim(input.substr(i + 4, end - i - 4));
            if (lower(comment.substr(0, 3)) == "[if")
                out.body.partial(BodyGap::html_conditional);
            i = end + 3;
            continue;
        }
        if (input[i] == '<') {
            const auto first = i + 1 + (i + 1 < input.size() && input[i + 1] == '/' ? 1 : 0);
            if (first >= input.size() ||
                (!alpha(input[first]) && input[first] != '!' && input[first] != '?')) {
                // WHATWG 13.2.5.6: an invalid first tag-name character leaves '<' as text.
                if (shown())
                    append("<", pre != 0);
                ++i;
                continue;
            }
            size_t end = i + 1;
            char quote = 0;
            for (; end < input.size(); ++end) {
                char c = input[end];
                if (quote) {
                    if (c == quote)
                        quote = 0;
                } else if (c == '\'' || c == '"')
                    quote = c;
                else if (c == '>')
                    break;
                if (end - i > 16384)
                    return bad("body.html_tag_limit", i);
            }
            if (end == input.size()) {
                out.body.partial(BodyGap::html_markup);
                break;
            }
            size_t start = i + 1;
            bool closing = start < end && input[start] == '/';
            if (closing)
                ++start;
            auto stop = start;
            // WHATWG 13.2.5.8: punctuation belongs to a tag name; script-widget is not script.
            while (stop < end && !space(input[stop]) && input[stop] != '/')
                ++stop;
            auto name = lower(input.substr(start, stop - start));
            // This is a bounded text projection, not an HTML tree builder. Other elements
            // may have conditional/layout-dependent text; retain their text but flag the gap.
            static const std::set<std::string> supported_tags = {
                "html",     "head",  "body",       "title",  "meta",  "link",    "base",
                "script",   "style", "template",   "p",      "div",   "span",    "br",
                "hr",       "pre",   "blockquote", "a",      "b",     "strong",  "i",
                "em",       "u",     "s",          "strike", "small", "big",     "font",
                "center",   "sub",   "sup",        "code",   "tt",    "kbd",     "samp",
                "var",      "abbr",  "acronym",    "cite",   "dfn",   "q",       "ul",
                "ol",       "li",    "dl",         "dt",     "dd",    "table",   "thead",
                "tbody",    "tfoot", "tr",         "td",     "th",    "caption", "col",
                "colgroup", "h1",    "h2",         "h3",     "h4",    "h5",      "h6",
                "wbr",      "img",   "!doctype"};
            if (!supported_tags.count(name))
                out.body.partial(BodyGap::html_element);
            // WHATWG HTML, "The noscript element": visibility and parsing depend on the
            // scripting flag. This simplified extractor has no browsing context; skipping
            // its conditional content must not certify a complete visible-text negative.
            if (name == "noscript")
                out.body.partial(BodyGap::html_conditional);
            // Attribute parsing is bounded by the tag limit above. Do not include explicitly
            // hidden subtrees in the simplified text. CSS selector/layout evaluation is outside
            // this extractor, so stylesheet-dependent text is always reported as incomplete.
            bool invisible = false, style_seen = false,
                 uncertain_style = search && sheet_rules().tags.contains(name);
            for (size_t at = stop; !closing && at < end;) {
                while (at < end && (space(input[at]) || input[at] == '/'))
                    ++at;
                auto key_start = at;
                while (at < end && !space(input[at]) && input[at] != '=' && input[at] != '/')
                    ++at;
                auto key = input.substr(key_start, at - key_start);
                if (at == key_start) {
                    ++at;
                    continue;
                }
                while (at < end && space(input[at]))
                    ++at;
                std::string_view value;
                if (at < end && input[at] == '=') {
                    ++at;
                    while (at < end && space(input[at]))
                        ++at;
                    char delimiter =
                        at < end && (input[at] == '\'' || input[at] == '"') ? input[at++] : 0;
                    auto value_start = at;
                    while (at < end && (delimiter ? input[at] != delimiter : !space(input[at])))
                        ++at;
                    value = input.substr(value_start, at - value_start);
                    if (delimiter && at < end)
                        ++at;
                }
                if (ascii_equals(key, "hidden"))
                    invisible = true;
                if (search && (ascii_equals(key, "class") || ascii_equals(key, "id"))) {
                    const auto& rules = sheet_rules();
                    const auto& selectors = ascii_equals(key, "class") ? rules.classes : rules.ids;
                    if (!selectors.empty()) {
                        auto attr =
                            lower(value.find('&') == value.npos ? std::string(value)
                                                                : entities(value, out.body, true));
                        std::string_view tokens(attr);
                        while (!(tokens = html_style::trim(tokens)).empty()) {
                            auto split = tokens.find_first_of(" \n\r\t\f");
                            uncertain_style |= selectors.contains(tokens.substr(0, split));
                            if (split == tokens.npos)
                                break;
                            tokens.remove_prefix(split + 1);
                        }
                    }
                }
                if (ascii_equals(key, "style")) {
                    if (style_seen)
                        continue; // HTML keeps the first occurrence of an attribute.
                    style_seen = true;
                    html_style::Inline css;
                    if (auto found = styles.find(value); found != styles.end())
                        css = found->second;
                    else {
                        css = html_style::inspect(value.find('&') == value.npos
                                                      ? lower(value)
                                                      : lower(entities(value, out.body, true)));
                        if (styles.size() < 128)
                            styles.emplace(value, css);
                    }
                    // Zero-opacity tracking spans commonly contain non-body text.
                    // Only exclude them when neither a sheet nor another declaration
                    // could change that opacity. Otherwise retain searchable text.
                    bool leaf = false;
                    if ((css.transparent && name == "span") || css.visibility_hidden) {
                        auto next = input.find('<', end + 1);
                        if (next != input.npos) {
                            auto tail = input.substr(next + 1);
                            leaf = tail.size() >= name.size() + 2 && tail[0] == '/' &&
                                   ascii_equals(tail.substr(1, name.size()), name) &&
                                   (tail[1 + name.size()] == '>' || space(tail[1 + name.size()]));
                        }
                    }
                    if (css.transparent && name == "span" && leaf && isolated_inline())
                        invisible = true;
                    else if (!css.text_only)
                        out.body.partial(BodyGap::inline_css);
                    if ((css.hidden || (css.visibility_hidden && leaf)) && isolated_inline())
                        invisible = true;
                    uncertain_style |=
                        !css.text_only || css.hidden || css.visibility_hidden || css.transparent;
                }
                if (name == "link" && ascii_equals(key, "rel") &&
                    lower(value).find("stylesheet") != std::string::npos)
                    out.body.partial(BodyGap::external_css);
            }
            const bool raw_candidate = name == "textarea" || name == "xmp" || name == "plaintext" ||
                                       name == "iframe" || name == "noembed" || name == "noframes";
            auto raw_text = [&](std::string_view value) {
                if (!shown() || (!search && (invisible || (name != "textarea" && name != "xmp" &&
                                                           name != "plaintext"))))
                    return;
                bool saved = maybe;
                maybe |= invisible || uncertain_style || name == "iframe" || name == "noembed" ||
                         name == "noframes";
                if (name == "textarea")
                    append(entities(value, out.body), true);
                else if (name == "iframe" || name == "noembed" || name == "noframes") {
                    // May contain another markup language. Do not match source code as prose.
                    if (value.find('<') == value.npos)
                        append(value, true);
                } else
                    append(value, true);
                maybe = saved;
            };
            if (!closing && name == "plaintext") {
                out.body.partial(BodyGap::html_element);
                raw_text(input.substr(end + 1));
                break;
            }
            if (!closing &&
                (name == "script" || name == "style" || name == "textarea" || name == "title" ||
                 name == "xmp" || name == "iframe" || name == "noembed" || name == "noframes")) {
                if (name != "script" && name != "style" && !(name == "title" && hidden == "head"))
                    out.body.partial(name == "title" ? BodyGap::html_title : BodyGap::html_element);
                // Raw-text elements may contain '<' or apparent closing ancestor tags. Only
                // their own end tag ends the skipped region (HTML raw-text parsing).
                size_t close = end + 1;
                for (;; ++close) {
                    close = input.find('<', close);
                    if (close == std::string_view::npos)
                        break;
                    auto tail = input.substr(close + 1);
                    if (tail.size() > name.size() && tail[0] == '/' &&
                        lower(tail.substr(1, name.size())) == name &&
                        (tail.size() == name.size() + 1 || space(tail[name.size() + 1]) ||
                         tail[name.size() + 1] == '>' || tail[name.size() + 1] == '/'))
                        break;
                }
                if (close == std::string_view::npos) {
                    out.body.partial(BodyGap::html_markup);
                    if (raw_candidate)
                        raw_text(input.substr(end + 1));
                    break;
                }
                if (name == "style" &&
                    (close - end - 1 > 65536 ||
                     !html_style::paint_only_sheet(lower(input.substr(end + 1, close - end - 1)))))
                    out.body.partial(BodyGap::stylesheet);
                // RCDATA decodes references; RAWTEXT preserves literal markup/references.
                // Form/legacy layout semantics remain explicitly incomplete.
                if (raw_candidate)
                    raw_text(input.substr(end + 1, close - end - 1));
                auto close_end = input.find('>', close);
                if (close_end == std::string_view::npos) {
                    out.body.partial(BodyGap::html_markup);
                    break;
                }
                i = close_end + 1;
                continue;
            }
            static const std::set<std::string> void_tags = {
                "area",  "base", "br",   "col",   "embed",  "hr",    "img",
                "input", "link", "meta", "param", "source", "track", "wbr"};
            const bool self_closing = void_tags.count(name) != 0;
            if (search && !self_closing && !closing && !name.starts_with('!') &&
                !name.starts_with('?')) {
                const bool branch = invisible || name == "template" || name == "noscript";
                if (scopes.size() >= 512) {
                    out.body.partial(BodyGap::html_markup);
                    break;
                }
                scopes.push_back({name, maybe, ignore, branch});
                if (branch)
                    boundary();
                maybe |= branch || uncertain_style;
                ignore |= name == "head" || name == "xml";
            }
            if (search && closing && !scopes.empty()) {
                auto found = std::find_if(scopes.rbegin(), scopes.rend(),
                                          [&](const auto& p) { return p.tag == name; });
                if (found != scopes.rend()) {
                    if (found->boundary)
                        boundary();
                    maybe = found->maybe;
                    ignore = found->ignore;
                    scopes.erase(found.base() - 1, scopes.end());
                }
            }
            const bool prior_hidden = !hidden.empty();
            if (!hidden.empty()) {
                if (name == hidden) {
                    if (closing && !--hidden_depth)
                        hidden.clear();
                    else if (!closing && !self_closing)
                        ++hidden_depth;
                }
            } else if (!closing && !self_closing &&
                       (invisible || name == "head" || name == "template" || name == "noscript")) {
                hidden = name;
                hidden_depth = 1;
            }
            if (search || (!prior_hidden && hidden.empty() && !invisible)) {
                if (name == "pre")
                    pre = closing ? (pre ? pre - 1 : 0) : pre + 1;
                if (name == "br" || name == "p" || name == "div" || name == "tr" || name == "li" ||
                    name == "table" ||
                    (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') ||
                    name == "hr" || name == "blockquote")
                    route([](Output& dest) { dest.line(); });
                if (name == "td" || name == "th")
                    append(" ", false);
            }
            i = end + 1;
        } else {
            auto end = input.find('<', i);
            if (end == std::string_view::npos)
                end = input.size();
            if (shown()) {
                auto text = input.substr(i, end - i);
                if (text.find('&') == text.npos)
                    append(text, pre != 0);
                else
                    append(entities(text, out.body), pre != 0);
            }
            i = end;
        }
        if (out.body.text.size() >= kBodyTextBytes) {
            out.body.partial(BodyGap::output_limit);
            break;
        }
    }
    if (!hidden.empty())
        out.body.partial(BodyGap::html_markup);
    if (search && conditions)
        out.body.partial(BodyGap::html_conditional);
    if (visible_variant && split_branches) {
        const auto& v = visible_variant->body.text;
        if (visible_variant->full)
            out.body.partial(BodyGap::output_limit);
        if (!v.empty() && v != out.body.text && v != candidate.body.text) {
            boundary();
            candidate.append(v, true);
        }
    }
    if (candidate.full)
        out.body.partial(BodyGap::output_limit);
    out.body.possible = std::move(candidate.body.text);
    if (stopped(cancel))
        return bad("body.canceled");
    return std::move(out.body);
}
} // namespace openmailstudio::msg::body_detail
