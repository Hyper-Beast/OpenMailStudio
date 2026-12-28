#define NOMINMAX
#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>
#include <sstream>
#include <windows.h>
#ifndef _WINCRYPT_H_
#include <wincrypt.h>
#endif

#include "openmailstudio/msg/standalone_file.h"

#include "source_text.h"
#include "attachment_bytes.h"
#include "inline_images.h"
#include "mime_base64.h"

namespace openmailstudio::msg {
namespace {
using S = std::string_view;
using Bytes = std::vector<uint8_t>;
using Headers = std::map<std::string, std::string>;
S trim(S s) {
    auto a = s.find_first_not_of(" \t\r\n");
    return a == s.npos ? S{} : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
std::string lower(S s) {
    std::string t(s);
    for (char& c : t)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return t;
}
int hex(char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                  : -1;
}
std::optional<Bytes> transfer(S s, S encoding, bool word = false) {
    // RFC 2045 sections 6.7-6.8: no guessed padding or silently skipped bad octets.
    Bytes out;
    if (encoding == "base64")
        return mime_base64(s);
    if (encoding == "quoted-printable") {
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '=') {
                out.push_back(word && s[i] == '_' ? ' ' : s[i]);
                continue;
            }
            if (!word && s.substr(i + 1, 2) == "\r\n") {
                i += 2;
                continue;
            }
            if (!word && s.substr(i + 1, 1) == "\n") {
                ++i;
                continue;
            }
            if (i + 2 >= s.size() || hex(s[i + 1]) < 0 || hex(s[i + 2]) < 0)
                return {};
            out.push_back(uint8_t(hex(s[i + 1]) * 16 + hex(s[i + 2])));
            i += 2;
        }
    } else if (encoding.empty() || encoding == "binary" || encoding == "8bit" || encoding == "7bit")
        out.assign(s.begin(), s.end());
    else
        return {};
    return out;
}
// Record independently decodable ranges, always at a quartet / QP token boundary.
// A short read seeks straight to its range even for MIME with arbitrary folding.
util::SharedBytes mime_part(std::shared_ptr<const uint8_t> owner, S data, std::string enc,
                            const BrowseCancel& cancel) {
    std::shared_ptr<const uint8_t> start(owner, reinterpret_cast<const uint8_t*>(data.data()));
    if (enc.empty() || enc == "binary" || enc == "8bit" || enc == "7bit")
        return memory_part(std::move(start), data.size());
    const bool b64 = enc == "base64";
    if (!b64 && enc != "quoted-printable")
        return {};
    struct Range {
        size_t source, decoded;
    };
    std::vector<Range> index;
    size_t used = 0, begin = 0, symbols = 0;
    bool padded = false;
    for (size_t i = 0; i < data.size();) {
        if (!(i % 65536) && cancel && cancel())
            return {};
        char c = data[i++];
        if (b64) {
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                if (padded && c != '=')
                    return {};
                if (c == '=')
                    padded = true;
                ++symbols;
            }
        } else if (c == '=') {
            if (i >= data.size())
                return {};
            i = std::min(data.size(), i + (data[i] == '\n' ? 1 : 2));
        }
        if (i < data.size() && (i - begin < 48 * 1024 || (b64 && symbols % 4)))
            continue;
        if (cancel && cancel())
            return {};
        auto block = transfer(data.substr(begin, i - begin), enc);
        if (!block)
            return {};
        index.push_back({begin, used});
        used += block->size();
        begin = i;
    }
    index.push_back({data.size(), used});
    return std::make_shared<AttachmentBytes>(
        used,
        [start = std::move(start), index = std::move(index),
         enc = std::move(enc)](size_t pos, uint8_t* dst, size_t n) -> util::Status {
            auto next = std::upper_bound(index.begin(), index.end(), pos,
                                         [](size_t p, const Range& r) { return p < r.decoded; });
            while (n && next != index.end()) {
                const auto& r = next[-1];
                auto b = transfer({reinterpret_cast<const char*>(start.get() + r.source),
                                   next->source - r.source},
                                  enc);
                if (!b || b->size() != next->decoded - r.decoded)
                    break;
                size_t skip = pos - r.decoded, take = std::min(n, b->size() - skip);
                if (take)
                    std::memcpy(dst, b->data() + skip, take);
                pos += take;
                dst += take;
                n -= take;
                ++next;
            }
            if (n)
                return util::make_error(util::ErrorKind::kBadField, "eml.attachment_range", pos);
            return {};
        });
}
std::optional<std::string> decode(const Bytes& b, S cs) {
    static const std::map<std::string, unsigned> cp{
        {"utf-8", 65001},    {"utf8", 65001},        {"", 65001},
        {"us-ascii", 20127}, {"iso-8859-1", 28591},  {"gb2312", 936},
        {"gbk", 936},        {"gb18030", 54936},     {"big5", 950},
        {"shift_jis", 932},  {"iso-2022-jp", 50220}, {"euc-kr", 949},
        {"utf-16le", 1200}};
    unsigned page = 0;
    auto label = lower(cs);
    auto it = cp.find(label);
    if (it != cp.end())
        page = it->second;
    else if (label.starts_with("windows-125") && label.size() == 12 && label.back() >= '0' &&
             label.back() <= '8')
        page = 1250 + label.back() - '0';
    else
        return {};
    auto r = decode_source_bytes(b, page);
    if (!r.ok() || r.value().find('\0') != S::npos)
        return {};
    return r.take();
}
std::string words(S s, bool& bad) {
    // RFC 2047 section 6.2: suppress only whitespace between adjacent encoded words.
    std::string out;
    bool last = false;
    while (!s.empty()) {
        auto a = s.find("=?");
        if (a == S::npos) {
            out += s;
            break;
        }
        auto b = s.find('?', a + 2), c = b == S::npos ? b : s.find('?', b + 1),
             d = c == S::npos ? c : s.find("?=", c + 1);
        if (d == S::npos || c != b + 2) {
            out += s.substr(0, a + 2);
            s.remove_prefix(a + 2);
            last = false;
            continue;
        }
        auto code = lower(s.substr(b + 1, 1));
        auto bytes = transfer(s.substr(c + 1, d - c - 1),
                              code == "b"   ? "base64"
                              : code == "q" ? "quoted-printable"
                                            : "?",
                              true);
        // RFC 2231 section 5: the language following '*' is a display hint,
        // not part of the code page. Leave malformed words visibly undecoded.
        auto charset = s.substr(a + 2, b - a - 2);
        if (auto star = charset.find('*'); star != S::npos && star != 0) {
            auto language = charset.substr(star + 1);
            if (!language.empty() && language.front() != '-' && language.back() != '-' &&
                language.find("--") == S::npos &&
                language.find_first_not_of(
                    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == S::npos)
                charset = charset.substr(0, star);
        }
        auto text = bytes ? decode(*bytes, charset) : std::nullopt;
        if (!last || !trim(s.substr(0, a)).empty() || !text)
            out += s.substr(0, a);
        if (text)
            out += *text;
        else {
            bad = true;
            out += s.substr(a, d + 2 - a);
        }
        last = text.has_value();
        s.remove_prefix(d + 2);
    }
    if (!decode_source_bytes({reinterpret_cast<const uint8_t*>(out.data()), out.size()}, 65001)
             .ok()) {
        bad = true;
        return {};
    }
    return out;
}
struct Type {
    std::string name;
    Headers p;
    std::set<std::string> malformed;
};
Type type(S s) {
    Type t;
    auto i = s.find(';');
    t.name = lower(trim(s.substr(0, i)));
    while (i != S::npos) {
        s = trim(s.substr(i + 1));
        i = s.find('=');
        if (i == S::npos)
            break;
        auto key = lower(trim(s.substr(0, i)));
        s = trim(s.substr(i + 1));
        std::string val;
        if (s.starts_with('"')) {
            size_t j = 1;
            for (; j < s.size() && s[j] != '"'; ++j) {
                if (s[j] == '\\' && j + 1 < s.size())
                    ++j;
                val += s[j];
            }
            if (j == s.size())
                t.malformed.insert(key);
            s = s.substr(std::min(j + 1, s.size()));
            i = s.find(';');
        } else {
            i = s.find(';');
            val = trim(s.substr(0, i));
        }
        if (!t.p.emplace(key, std::move(val)).second)
            t.malformed.insert(key);
    }
    return t;
}
std::string filename(const Type& t, const std::string& k, bool& bad) {
    // RFC 2231 sections 3-4: join consecutive segments before charset decoding.
    // The header is bounded already. Iterate only the supplied fields, never
    // up to an untrusted section number or a fixed prefix of a longer name.
    auto prefix = k + "*";
    size_t parts = 0;
    for (auto it = t.p.lower_bound(prefix); it != t.p.end() && it->first.starts_with(prefix); ++it)
        ++parts;
    auto plain = t.p.find(k);
    if (!parts && plain == t.p.end())
        return {};
    auto fallback = [&]() -> std::string {
        if (t.malformed.contains(k)) {
            bad = true;
            return {};
        }
        return plain == t.p.end() ? std::string{} : words(plain->second, bad);
    };
    if (!parts)
        return fallback();
    auto invalid = [&]() {
        bad = true;
        return fallback();
    };
    std::string value;
    bool encoded = false;
    std::string charset;
    auto append = [&](S part, bool esc, bool first) {
        if (esc && first) {
            auto a = part.find('\''), b = a == S::npos ? a : part.find('\'', a + 1);
            if (b == S::npos)
                return false;
            charset = part.substr(0, a);
            part.remove_prefix(b + 1);
        }
        for (size_t i = 0; i < part.size(); ++i) {
            if (esc && part[i] == '%') {
                if (i + 2 >= part.size() || hex(part[i + 1]) < 0 || hex(part[i + 2]) < 0)
                    return false;
                value += char(hex(part[i + 1]) * 16 + hex(part[i + 2]));
                i += 2;
            } else
                value += part[i];
        }
        return true;
    };
    const bool single = t.p.contains(prefix);
    if (single && parts != 1)
        return invalid();
    for (size_t i = 0; i < parts; ++i) {
        auto key = single ? k : prefix + std::to_string(i);
        bool esc = t.p.contains(key + "*");
        if (esc)
            key += '*';
        auto part = t.p.find(key);
        if (part == t.p.end() || t.malformed.contains(key) || !append(part->second, esc, i == 0))
            return invalid();
        encoded |= esc;
    }
    if (encoded) {
        auto text = decode(Bytes(value.begin(), value.end()), charset);
        return text ? std::move(*text) : invalid();
    }
    bool damaged = false;
    auto text = words(value, damaged);
    if (damaged && plain != t.p.end())
        return invalid();
    bad |= damaged;
    return text;
}
std::string address_name(S name, bool& bad) {
    if (name.size() < 2 || name.front() != '"' || name.back() != '"')
        return words(name, bad);
    std::string unquoted;
    for (size_t i = 1; i + 1 < name.size(); ++i) {
        if (name[i] == '\\' && i + 2 < name.size())
            ++i;
        unquoted += name[i];
    }
    return words(unquoted, bad);
}
void addresses(StandaloneFile& f, S s, const std::string& role, bool& bad) {
    bool quoted = false;
    unsigned angle = 0, comment = 0;
    size_t from = 0;
    S group;
    for (size_t i = 0; i <= s.size(); ++i) {
        char c = i == s.size() ? ',' : s[i];
        if ((quoted || comment) && c == '\\' && i + 1 < s.size()) {
            ++i;
            continue;
        }
        if (!comment && c == '"')
            quoted = !quoted;
        if (!quoted) {
            if (c == '(')
                ++comment;
            else if (c == ')' && comment)
                --comment;
            else if (!comment) {
                if (c == '<')
                    ++angle;
                else if (c == '>' && angle)
                    --angle;
                else if (!angle && c == ':') {
                    group = trim(s.substr(from, i - from));
                    from = i + 1;
                } else if (!angle && (c == ',' || c == ';')) {
                    S token = trim(s.substr(from, i - from));
                    from = i + 1;
                    // Offline exports use an empty group for an unavailable SMTP address.
                    // A populated group contributes only its actual members.
                    S name = token.empty() && c == ';' ? group : S{}, addr;
                    group = {};
                    if (token.empty() && name.empty())
                        continue;
                    auto a = token.rfind('<'), b = token.rfind('>');
                    if (a != S::npos && b != S::npos && a < b) {
                        name = trim(token.substr(0, a));
                        addr = trim(token.substr(a + 1, b - a - 1));
                    } else
                        addr = token;
                    auto n = address_name(name, bad), ad = words(addr, bad);
                    if (role == "from") {
                        if (!f.record.sender.empty())
                            f.record.sender += ", ";
                        f.record.sender += n.empty() ? ad : n + (ad.empty() ? "" : " <" + ad + ">");
                    } else
                        f.recipient({role, n, ad});
                }
            }
        }
    }
    if (quoted || angle || comment)
        bad = true;
}
uint64_t maildate(std::string s) {
    auto comma = s.find(',');
    if (comma != s.npos)
        s.erase(0, comma + 1);
    std::istringstream in(s);
    int day, year, h = 0, m = 0, sec = 0;
    std::string mon, clock, zone;
    if (!(in >> day >> mon >> year >> clock >> zone) ||
        sscanf_s(clock.c_str(), "%d:%d:%d", &h, &m, &sec) < 2)
        return 0;
    constexpr S months = "janfebmaraprmayjunjulaugsepoctnovdec";
    auto pos = months.find(lower(mon));
    if (mon.size() != 3 || pos == S::npos || pos % 3 || year < 1601 || year > 9999)
        return 0;
    int offset = 0;
    if (zone != "UT" && zone != "GMT" && zone != "UTC") {
        if (zone.size() != 5 || (zone[0] != '-' && zone[0] != '+') ||
            zone.find_first_not_of("0123456789", 1) != S::npos)
            return 0;
        int hh = std::stoi(zone.substr(1, 2)), mm = std::stoi(zone.substr(3));
        if (hh >= 24 || mm >= 60)
            return 0;
        offset = (hh * 60 + mm) * (zone[0] == '-' ? -1 : 1);
    }
    if (day < 1 || day > 31 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59)
        return 0;
    SYSTEMTIME st{WORD(year), WORD(pos / 3 + 1), 0, WORD(day), WORD(h), WORD(m), WORD(sec), 0};
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft))
        return 0;
    const auto local = int64_t(uint64_t(ft.dwHighDateTime) << 32 | ft.dwLowDateTime);
    const auto utc = local - int64_t(offset) * 600000000;
    return utc >= 0 ? static_cast<uint64_t>(utc) : 0;
}
struct Body {
    std::optional<std::string> plain, html;
};
struct Parser {
    StandaloneFile& f;
    BrowseCancel cancel;
    std::shared_ptr<const uint8_t> owner;
    bool bad = false, identified = false;
    unsigned nodes = 0;
    size_t cms_remaining = viewer_limits::embedded_storage;
    Body part(S raw, unsigned depth, bool eligible = true, bool related = false,
              S defaultType = "text/plain", bool bodyAlternative = false) {
        Body body;
        if (depth > 16 || ++nodes > 512 || (cancel && cancel())) {
            bad = true;
            return body;
        }
        Headers h;
        size_t off = 0;
        std::string key;
        size_t lines = 0;
        bool separator = false;
        while (off < raw.size()) {
            auto end = raw.find('\n', off);
            if (end == S::npos)
                end = raw.size();
            if (end > 128 * 1024 || ++lines > 2048) {
                bad = true;
                off = raw.size();
                break;
            }
            auto line = raw.substr(off, end - off);
            if (line.ends_with('\r'))
                line.remove_suffix(1);
            off = std::min(end + 1, raw.size());
            if (line.empty()) {
                separator = true;
                break;
            }
            if (line.find('\0') != S::npos) {
                bad = true;
                off = raw.size();
                break;
            }
            if ((line[0] == ' ' || line[0] == '\t') && !key.empty()) {
                h[key] += ' ';
                h[key] += trim(line);
                continue;
            }
            auto colon = line.find(':');
            if (colon == 0 || colon == S::npos) {
                bad = true;
                key.clear();
                continue;
            }
            key = lower(line.substr(0, colon));
            if (key.size() > 128) {
                bad = true;
                off = raw.size();
                break;
            }
            auto& v = h[key];
            if (!v.empty())
                v += ", ";
            v += trim(line.substr(colon + 1));
        }
        if (!separator)
            bad = true;
        if (!depth) {
            for (auto k : {"from", "date", "subject", "to", "message-id", "mime-version",
                           "content-type", "received"})
                identified |= h.contains(k);
            if (!identified)
                return body;
            f.record.subject = words(h["subject"], bad);
            f.record.date = maildate(h["date"]);
            for (auto role : {"from", "to", "cc", "bcc"})
                addresses(f, h[role], role, bad);
        }
        auto data = raw.substr(off);
        auto ct = type(h["content-type"]), disp = type(h["content-disposition"]);
        if (ct.name.empty())
            ct.name = defaultType;
        bool damagedName = false;
        auto name = filename(disp, "filename", damagedName);
        if (name.empty())
            name = filename(ct, "name", damagedName);
        bad |= damagedName;
        // Preserve a text attachment with an unreadable name as a separate part.
        bool file = disp.name == "attachment" || damagedName || !name.empty();
        auto cid = h["content-id"];
        if (ct.name.starts_with("multipart/") && !file) {
            auto boundary = ct.p["boundary"];
            if (boundary.empty() || boundary.size() > 70) {
                bad = true;
                return body;
            }
            bool signedPart = ct.name == "multipart/signed";
            if (signedPart) {
                if (eligible)
                    f.security = "unverified";
                if (!depth) f.signed_root = true;
                f.attach("signed-entity.eml", memory_part({owner,reinterpret_cast<const uint8_t*>(raw.data())},raw.size()));
            }
            std::string marker = "--" + boundary;
            std::vector<S> children;
            size_t prev = S::npos;
            bool closed = false;
            for (size_t i = 0; i < data.size();) {
                auto end = data.find('\n', i);
                if (end == S::npos)
                    end = data.size();
                auto line = data.substr(i, end - i);
                while (!line.empty() &&
                       (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
                    line.remove_suffix(1);
                if (line.starts_with(marker) &&
                    (line.size() == marker.size() || line.substr(marker.size()) == "--")) {
                    if (prev != S::npos) {
                        auto e = i;
                        if (e > prev && data[e - 1] == '\n')
                            --e;
                        if (e > prev && data[e - 1] == '\r')
                            --e;
                        children.push_back(data.substr(prev, e - prev));
                    }
                    if (line.size() != marker.size()) {
                        closed = true;
                        break;
                    }
                    prev = std::min(end + 1, data.size());
                    if (children.size() >= 512) {
                        bad = true;
                        break;
                    }
                }
                i = end + 1;
            }
            if (!closed) {
                bad = true;
                if (prev != S::npos && children.size() < 512)
                    children.push_back(data.substr(prev));
            }
            bool alt = ct.name == "multipart/alternative", rel = ct.name == "multipart/related";
            size_t root = 0;
            if (rel && !ct.p["start"].empty()) {
                root = children.size();
                for (size_t i = 0; i < children.size(); ++i) {
                    auto line = children[i];
                    for (size_t j = 0; j < 2048 && !line.empty(); ++j) {
                        auto e = line.find('\n');
                        if (e == S::npos || trim(line.substr(0, e)).empty())
                            break;
                        auto hdr = line.substr(0, e);
                        auto c = hdr.find(':');
                        if (c != S::npos && lower(hdr.substr(0, c)) == "content-id" &&
                            trim(hdr.substr(c + 1)) == ct.p["start"]) {
                            root = i;
                            break;
                        }
                        line.remove_prefix(e + 1);
                    }
                }
                if (root == children.size())
                    bad = true;
            }
            for (size_t i = 0; i < children.size() && nodes <= 512; ++i) {
                auto child =
                    part(children[i], depth + 1,
                         eligible && (rel ? i == root : alt || (!body.plain && !body.html)),
                         rel && i != root,
                         ct.name == "multipart/digest" ? "message/rfc822" : "text/plain",
                         alt || (rel && i == root));
                if (child.plain)
                    body.plain = std::move(child.plain);
                if (child.html)
                    body.html = std::move(child.html);
            }
            return body;
        }
        auto source = mime_part(owner, data, lower(trim(h["content-transfer-encoding"])), cancel);
        if (!source) {
            bad = true;
            f.attach(name, {}, cid);
            return body;
        }
        const bool cms_type =
            ct.name == "application/pkcs7-mime" || ct.name == "application/x-pkcs7-mime";
        // A top-level S/MIME envelope commonly has a filename and attachment disposition.
        // A separate .p7m in a mixed message belongs to the attachment, not the body.
        const bool cms_part = cms_type && (!depth || (eligible && !file));
        if (cms_type && !cms_part && name.empty())
            name = "smime.p7m";
        const bool body_part =
            eligible && !file &&
            (ct.name == "text/plain" || ct.name == "text/html" || ct.name == "application/rtf");
        // A filename alone is common on an inline invitation or a body alternative.
        // A calendar attachment in multipart/mixed must never classify its parent.
        const bool calendar = eligible && ct.name == "text/calendar" && disp.name != "attachment" &&
                              (!file || disp.name == "inline" || !depth || bodyAlternative);
        if (ct.name == "text/calendar" && name.empty())
            name = "calendar.ics";
        if (name.empty() && ct.name == "message/rfc822")
            name = "message.eml";
        if (!(cms_part || body_part || calendar) ||
            source->size() > (cms_part   ? cms_remaining
                              : calendar ? 256u * 1024
                                         : kBodyInputBytes)) {
            if (body_part) {
                f.record.body_state = "truncated";
                f.record.truncated = true;
            }
            if (calendar)
                bad = true;
            if (cms_part) {
                bad = true;
                f.security = "protected";
                if (name.empty())
                    name = "smime.p7m";
            }
            const bool image = !cid.empty() && inline_image_candidate(name, ct.name, disp.name);
            f.attach(name, std::move(source), cid, related && !file && !cid.empty(), 1, image);
            return body;
        }
        auto payload = std::make_shared<Bytes>(size_t(source->size()));
        if (!source->read_at(0, payload->data(), payload->size()).ok()) {
            bad = true;
            return body;
        }
        if (cms_part) {
            cms_remaining -= payload->size();
            // Inspect the stored CMS content type without validating a signer,
            // accessing certificate stores, or attempting decryption.
            HCRYPTMSG message = CryptMsgOpenToDecode(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                                     0, 0, 0, nullptr, nullptr);
            std::unique_ptr<void, decltype(&CryptMsgClose)> decoder(message, &CryptMsgClose);
            DWORD cms = 0, n = sizeof(cms);
            if (message && CryptMsgUpdate(message, payload->data(), DWORD(payload->size()), TRUE))
                CryptMsgGetParam(message, CMSG_TYPE_PARAM, 0, &cms, &n);
            if (cms == CMSG_SIGNED) {
                f.security = "unverified";
                DWORD length = 0;
                if (message && depth < 16 &&
                    CryptMsgGetParam(message, CMSG_CONTENT_PARAM, 0, nullptr, &length) && length &&
                    length <= kBodyInputBytes) {
                    auto inner = std::make_shared<Bytes>(length);
                    if (CryptMsgGetParam(message, CMSG_CONTENT_PARAM, 0, inner->data(), &length)) {
                        decoder.reset();
                        payload.reset();
                        auto previous=owner;
                        owner={inner,inner->data()};
                        body = part(S(reinterpret_cast<const char*>(inner->data()), length),
                                    depth + 1, eligible);
                        owner=std::move(previous);
                    }
                }
            } else if (cms == CMSG_ENVELOPED)
                f.security = "encrypted";
            else {
                f.security = "protected";
                bad = true;
            }
            if (name.empty())
                name = "smime.p7m";
            f.attach(name, std::move(source), cid, related && !file && !cid.empty());
            return body;
        }
        if (ct.name == "application/rtf" && eligible && !file &&
            payload->size() <= kBodyInputBytes) {
            if (data.size() && payload->size() >= 5 &&
                std::equal(payload->begin(), payload->begin() + 5, "{\\rtf")) {
                f.rich = {"rtf", *payload, 0};
                f.record.rtf_available = true;
                f.record.body_state = "rtf-only";
                auto text = extract_raw_rtf(
                    {reinterpret_cast<const char*>(payload->data()), payload->size()}, 0, cancel);
                if (text.ok()) {
                    f.record.body_state = text.value().complete ? "rtf-text" : "rtf-text-partial";
                    f.record.body = std::move(text.take().text);
                }
                if (name.empty())
                    name = "body.rtf";
            }
        }
        if (calendar) {
            auto text = decode(*payload, ct.p["charset"]);
            if (!text || !calendar_part(*text))
                bad = true;
        }
        if (eligible && !file && (ct.name == "text/plain" || ct.name == "text/html") &&
            payload->size() <= kBodyInputBytes) {
            auto text = decode(*payload, ct.p["charset"]);
            if (text && text->size() <= kBodyInputBytes) {
                (ct.name == "text/plain" ? body.plain : body.html) = std::move(text);
                return body;
            }
            bad = true;
        }
        if (name.empty() && ct.name == "message/rfc822")
            name = "message.eml";
        f.attach(name, std::move(source), cid, related && !file && !cid.empty());
        return body;
    }
    bool calendar_part(const std::string& text);
};
// RFC 5545: unfold before splitting a content line. Keep the entire .ics as an
// attachment even when only part of a VEVENT is representable in the card.
bool Parser::calendar_part(const std::string& text) {
    if (text.size() > 256 * 1024)
        return false;
    std::vector<std::string> lines;
    S rest = text;
    while (!rest.empty()) {
        auto end = rest.find('\n');
        auto line = rest.substr(0, end);
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (!lines.empty() && (line.starts_with(' ') || line.starts_with('\t')))
            lines.back() += line.substr(1);
        else
            lines.emplace_back(line);
        if (lines.size() > 4096)
            return false;
        rest = end == S::npos ? S{} : rest.substr(end + 1);
    }
    bool in = false, done = false, wrap = false, closed = false, partial = false;
    std::string method, summary;
    Headers fields;
    unsigned component = 0;
    std::vector<BrowseRecipient> guests;
    for (auto& line : lines) {
        // RFC 5545 3.1: only an unquoted colon ends the property and its parameters.
        bool quoted = false;
        size_t colon = 0;
        for (; colon < line.size(); ++colon) {
            if (line[colon] == '"')
                quoted = !quoted;
            else if (!quoted && line[colon] == ':')
                break;
        }
        if (colon == line.size()) {
            if (in && !line.empty())
                partial = true;
            continue;
        }
        auto key = type(S(line).substr(0, colon));
        std::string val = line.substr(colon + 1);
        if (key.name == "begin") {
            if (lower(val) == "vcalendar")
                wrap = true;
            else if (lower(val) == "vevent" && wrap && !done) {
                in = true;
                component = 0;
            } else if (in)
                ++component;
            else if (done)
                partial = true;
            continue;
        }
        if (key.name == "end") {
            if (in && component)
                --component;
            else if (in && lower(val) == "vevent") {
                done = true;
                in = false;
            } else if (lower(val) == "vcalendar")
                closed = true;
            continue;
        }
        if (!in) {
            if (key.name == "method")
                method = lower(val);
            continue;
        }
        if (component)
            continue;
        auto unescape = [&] {
            std::string out;
            for (size_t i = 0; i < val.size(); ++i) {
                if (val[i] == '\\' && i + 1 < val.size()) {
                    ++i;
                    out += val[i] == 'n' || val[i] == 'N' ? '\n' : val[i];
                } else
                    out += val[i];
            }
            return out;
        };
        if (key.name == "summary")
            summary = unescape();
        if (key.name == "location")
            fields["location"] = unescape();
        if (key.name == "organizer" || key.name == "attendee") {
            if (guests.size() >= 2048) {
                partial = true;
                continue;
            }
            auto role = lower(key.p["role"]);
            auto place = lower(key.p["cutype"]);
            auto address = val;
            if (lower(S(val).substr(0, 7)) == "mailto:")
                address = val.substr(7);
            guests.push_back({place == "resource" || place == "room"      ? "bcc"
                              : role == "opt-participant"                 ? "cc"
                              : role.empty() || role == "req-participant" ? "to"
                                                                          : "other",
                              key.p["cn"], address, key.name == "organizer"});
        }
        if (key.name == "rrule" || key.name == "exdate" || key.name == "recurrence-id") {
            partial = true;
            fields["recurring"] = "1";
        }
        if (key.name == "dtstart" || key.name == "dtend") {
            bool start = key.name == "dtstart", date = val.size() == 8,
                 utc = val.size() == 16 && val.back() == 'Z';
            auto digits = [&](size_t p, size_t n) {
                return val.substr(p, n).find_first_not_of("0123456789") == S::npos;
            };
            if ((!date && !utc && val.size() != 15) || !digits(0, 8) ||
                (!date && (val[8] != 'T' || !digits(9, 6)))) {
                partial = true;
                continue;
            }
            SYSTEMTIME st{WORD(stoi(val.substr(0, 4))), WORD(stoi(val.substr(4, 2))), 0,
                          WORD(stoi(val.substr(6, 2)))};
            if (!date) {
                st.wHour = WORD(stoi(val.substr(9, 2)));
                st.wMinute = WORD(stoi(val.substr(11, 2)));
                st.wSecond = WORD(stoi(val.substr(13, 2)));
            }
            FILETIME ft;
            if (!SystemTimeToFileTime(&st, &ft)) {
                partial = true;
                continue;
            }
            std::string iso = val.substr(0, 4) + "-" + val.substr(4, 2) + "-" + val.substr(6, 2);
            if (!date)
                iso += "T" + val.substr(9, 2) + ":" + val.substr(11, 2) + ":" + val.substr(13, 2);
            if (utc)
                fields[start ? "start" : "end"] = iso + "Z";
            else
                fields[start ? "wallStart" : "wallEnd"] = iso;
            if (date)
                fields["allDay"] = "1";
            if (key.p.contains("tzid"))
                fields[start ? "startZone" : "endZone"] = key.p["tzid"];
        }
    }
    if (!done || !closed || !f.record.item_kind.empty())
        return false;
    f.record.item_kind = method == "request"  ? "request"
                         : method == "cancel" ? "cancel"
                                              : "appointment";
    f.record.display_name = summary;
    f.calendar_guests.emplace();
    for (auto& guest : guests) {
        if (guest.name.size() > 8192 || guest.address.size() > 8192 ||
            (guest.name.empty() && guest.address.empty())) {
            partial = true;
            continue;
        }
        f.calendar_guests->push_back(std::move(guest));
    }
    for (auto& [k, v] : fields) {
        if (v.size() > 8192) {
            partial = true;
            continue;
        }
        f.record.fields.emplace_back(k, v);
    }
    f.record.structured_partial = partial;
    return true;
}
} // namespace
util::Status read_eml(StandaloneFile& f, std::shared_ptr<const uint8_t> source, size_t size,
                      BrowseCancel cancel) {
    std::string_view raw(reinterpret_cast<const char*>(source.get()), size);
    Parser parser{f, cancel, std::move(source)};
    auto b = parser.part(raw, 0);
    if (cancel && cancel())
        return util::make_error(util::ErrorKind::kIo, "browse.canceled", 0);
    if (!parser.identified)
        return util::make_error(util::ErrorKind::kBadSignature, "eml.headers", 0);
    if (parser.bad)
        f.partial();
    if (b.plain) {
        f.record.plain_available = true;
        f.record.body = std::move(*b.plain);
        f.record.body_state = f.record.body.empty() ? "empty" : "plain";
    }
    if (b.html) {
        f.rich = {"html", Bytes(b.html->begin(), b.html->end()), 65001};
        f.record.html_available = true;
        if (!b.plain)
            f.record.body_state = "html-only";
    } else if (b.plain && f.record.body.size() > kBrowseBodyBytes)
        f.rich = {"plain", Bytes(f.record.body.begin(), f.record.body.end()), 65001};
    return {};
}
} // namespace openmailstudio::msg
