#include "msg_html_plain.h"

#include <algorithm>
#include <array>
#include <vector>

namespace openmailstudio::msg {
namespace {
using S = std::string_view;
bool space(char c) {
    return c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == '\f';
}
void trim_left(S& v) {
    while (!v.empty() && space(v.front()))
        v.remove_prefix(1);
}
S trim(S v) {
    trim_left(v);
    while (!v.empty() && space(v.back()))
        v.remove_suffix(1);
    return v;
}
bool among(S s, std::initializer_list<S> list) {
    return std::find(list.begin(), list.end(), s) != list.end();
}
S word(S& s) {
    size_t i = 0;
    while (i < s.size() && ((s[i] >= 'a' && s[i] <= 'z') || s[i] == '-'))
        ++i;
    S w = s.substr(0, i);
    s.remove_prefix(i);
    return w;
}
bool style(S css) {
    // Only presentation declarations tested with the text projection. In
    // particular, do not guess whether hidden, generated or preformatted text
    // would be present in a provider-generated body.
    while (!(css = trim(css)).empty()) {
        auto end = css.find(';');
        auto item = css.substr(0, end);
        auto sep = item.find(':');
        if (sep == S::npos ||
            !among(trim(item.substr(0, sep)),
                   {"font", "color", "width", "margin", "margin-top", "margin-bottom",
                    "padding-top", "padding-left", "border", "border-left", "border-top",
                    "border-collapse", "background-color", "text-align"}))
            return false;
        auto v = trim(item.substr(sep + 1));
        if (v.empty() || v.find_first_of("(){}@!<>\\/&") != S::npos)
            return false;
        if (end == S::npos)
            break;
        css.remove_prefix(end + 1);
    }
    return true;
}
bool attributes(S tag, S s) {
    std::array<S, 16> seen{};
    size_t count = 0;
    while (!(s = trim(s)).empty()) {
        auto k = word(s);
        trim_left(s);
        if (k.empty() || count == seen.size() ||
            std::find(seen.begin(), seen.begin() + count, k) != seen.begin() + count ||
            !s.starts_with('='))
            return false;
        seen[count++] = k;
        s.remove_prefix(1);
        trim_left(s);
        if (s.empty())
            return false;
        char q = s.front();
        bool quoted = q == '"' || q == '\'';
        if (quoted)
            s.remove_prefix(1);
        auto n = quoted ? s.find(q) : s.find_first_of(" \t\r\n\f");
        if (quoted && n == S::npos)
            return false;
        auto v = s.substr(0, n);
        if (v.find_first_of("<>") != S::npos)
            return false;
        if (k == "style") {
            if (!style(v))
                return false;
        } else if (k == "src" && tag == "img") {
            if (!v.starts_with("cid:") || v.size() == 4)
                return false;
        } else if (!(k == "lang" && tag == "html") &&
                   !(tag == "img" && among(k, {"width", "height", "alt"})) &&
                   !(tag == "table" && among(k, {"cellpadding", "cellspacing", "border"})) &&
                   !(among(tag, {"td", "th"}) &&
                     among(k, {"align", "valign", "colspan", "rowspan"})))
            return false;
        if (n == S::npos)
            break;
        s.remove_prefix(n + size_t(quoted));
        if (!s.empty() && !space(s.front()))
            return false;
    }
    return tag != "img" ||
           std::find(seen.begin(), seen.begin() + count, "src") != seen.begin() + count;
}
struct Element {
    S name;
    size_t marker;
    unsigned ordinal = 0;
};
struct Text {
    std::vector<Element> stack;
    std::string out;
    size_t marker = 0;
    unsigned pending = 0, quotes = 0, lists = 0;
    bool bol = true, trailing_space = false, body = false, saw_body = false, closed = false,
         saw_html = false;
    bool paragraph_end = false;
    bool final_cid_after_paragraph = false;
    S parent() const { return stack.empty() ? S{} : stack.back().name; }
    void boundary(unsigned n) {
        if (marker)
            pending = std::max(n, pending);
        trailing_space = false;
    }
    void flush() {
        while (pending) {
            out += "\r\n";
            --pending;
            bol = true;
        }
    }
    void write(S s) {
        final_cid_after_paragraph = false;
        flush();
        if (bol)
            out.append(quotes, '\t');
        out += s;
        bol = false;
        ++marker;
        paragraph_end = false;
    }
    bool text(S s) {
        if (!body)
            return trim(s).empty();
        if (among(parent(), {"table", "tr", "ol", "ul"}))
            return trim(s).empty();
        for (size_t i = 0; i < s.size();) {
            if (space(s[i])) {
                if (!bol && !pending)
                    trailing_space = true;
                ++i;
                continue;
            }
            if (trailing_space) {
                write(" ");
                trailing_space = false;
            }
            if (s[i] == '&') {
                auto n = s.find(';', i + 1);
                if (n == S::npos || n - i > 6)
                    return false;
                auto e = s.substr(i, n - i + 1);
                if (e == "&amp;")
                    write("&");
                else if (e == "&lt;")
                    write("<");
                else if (e == "&gt;")
                    write(">");
                else if (e == "&quot;")
                    write("\"");
                else if (e == "&nbsp;")
                    write(" ");
                else
                    return false;
                i = n + 1;
            } else if (s.substr(i).starts_with("\xc2\xa0")) {
                write(" ");
                i += 2;
            } else {
                auto n = i + 1;
                while (n < s.size() && !space(s[n]) && s[n] != '&' &&
                       !s.substr(n).starts_with("\xc2\xa0"))
                    ++n;
                write(s.substr(i, n - i));
                i = n;
            }
        }
        return true;
    }
    bool tag(S raw) {
        if (raw != "/body" && raw != "/html")
            final_cid_after_paragraph = false;
        if (raw == "!doctype html")
            return !saw_html && stack.empty();
        bool end = raw.starts_with('/');
        if (end)
            raw.remove_prefix(1);
        S t = word(raw);
        if (t.empty())
            return false;
        if (end) {
            if (!trim(raw).empty() || stack.empty() || parent() != t)
                return false;
            auto elem = stack.back();
            stack.pop_back();
            if (t == "body") {
                body = false;
                closed = true;
                return true;
            }
            if (!body)
                return true;
            if (t == "p" && marker != elem.marker) {
                if (trailing_space)
                    write(" ");
                boundary(2);
                paragraph_end = true;
            } else if (t == "th" || t == "td") {
                write("\t");
                trailing_space = false;
            } else if (t == "tr" || t == "div")
                boundary(1);
            else if (t == "blockquote") {
                boundary(2);
                --quotes;
            } else if (t == "ol" || t == "ul") {
                boundary(2);
                --lists;
            } else if (t == "table")
                boundary(2);
            return true;
        }
        bool empty = among(t, {"br", "hr", "img"});
        raw = trim(raw);
        if (empty && raw.ends_with('/'))
            raw.remove_suffix(1);
        if (stack.size() >= 32 || !attributes(t, raw))
            return false;
        S p = parent();
        if (t == "html") {
            if (saw_html || !stack.empty())
                return false;
            saw_html = true;
        } else if (t == "head") {
            if (saw_body || p != "html")
                return false;
        } else if (t == "body") {
            if (saw_body || p != "html")
                return false;
            saw_body = body = true;
        } else if (!body)
            return false;
        else if (t == "tr") {
            if (p != "table")
                return false;
            boundary(1);
        } else if (t == "td" || t == "th") {
            if (p != "tr")
                return false;
        } else if (t == "li") {
            if (p != "ol" && p != "ul")
                return false;
            boundary(1);
            auto n = ++stack.back().ordinal;
            write(std::string(lists - 1, '\t') + (p == "ol" ? std::to_string(n) + "." : "*") +
                  "\t");
        } else if (among(t, {"p", "table", "ol", "ul", "blockquote", "div", "hr"})) {
            if (!among(p, {"body", "div", "blockquote", "li", "td", "th"}))
                return false;
            boundary(t == "div" ? 1 : 2);
            if (t == "blockquote")
                ++quotes;
            else if (t == "ol" || t == "ul")
                ++lists;
            else if (t == "hr") {
                write("________________________________");
                boundary(2);
            }
        } else if (among(p, {"table", "tr", "ol", "ul"}))
            return false;
        else if (t == "br") {
            if (trailing_space)
                write(" ");
            flush();
            out += "\r\n";
            bol = true;
            trailing_space = false;
            ++marker;
        } else if (t == "img") {
            const bool after_paragraph = p == "body" && paragraph_end && pending == 2 &&
                                         raw.find("alt") == S::npos;
            write("");
            final_cid_after_paragraph = after_paragraph;
        } else if (!among(t, {"b", "i", "u", "s", "span", "sub", "sup"}))
            return false;
        if (!empty)
            stack.push_back({t, marker});
        return true;
    }
};
} // namespace
std::optional<std::string> msg_html_plain(std::string_view html, bool allow_final_cid) {
    if (html.size() > 128 * 1024 || html.find('\0') != S::npos)
        return {};
    Text t;
    for (size_t pos = 0; pos < html.size();) {
        auto n = html.find('<', pos);
        if (n == S::npos)
            n = html.size();
        if (!t.text(html.substr(pos, n - pos)))
            return {};
        if (n == html.size())
            break;
        auto last = html.find('>', n + 1);
        if (last == S::npos || last - n > 4096 || !t.tag(html.substr(n + 1, last - n - 1)))
            return {};
        pos = last + 1;
    }
    // Only the explicitly closed paragraph form has an independently measured
    // final CRLF policy. Do not extrapolate it to loose text or malformed markup.
    if (!t.stack.empty() || !t.closed)
        return {};
    // With a final inline image the file provider consumes one final CRLF
    // when reading PR_BODY. Outlook's own MSG stores this last paragraph mark
    // in addition to the two breaks already flushed before the image.
    if (allow_final_cid && t.final_cid_after_paragraph && !t.pending) {
        t.out += "\r\n";
        return std::move(t.out);
    }
    if (!t.paragraph_end || t.pending != 2)
        return {};
    t.flush();
    return std::move(t.out);
}
} // namespace openmailstudio::msg
