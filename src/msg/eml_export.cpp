#include "eml_builder.h"
#include "eml_object_tnef.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg::eml_detail {
util::DataError refusal(const char* field) {
    return util::make_error(util::ErrorKind::kUnsupported, field, 0);
}
std::string lower(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
std::string trim(std::string s) {
    auto first = s.find_first_not_of(" \t");
    if (first == s.npos)
        return {};
    return s.substr(first, s.find_last_not_of(" \t") - first + 1);
}
bool clean(std::string_view s) {
    return std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
// RFC 2045 5.1: MIME tokens allow dot, but exclude tspecials (unlike atext).
bool mime_token(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return c > 32 && c < 127 &&
               std::string_view("()<>@,;:\\\"/[]?=").find(c) == std::string_view::npos;
    });
}
// RFC 5322 3.4 / 4.1: one mailbox, with an optional ASCII phrase/quoted display name.
// Transport framing is checked separately. Address lists, comments and quoted local parts
// remain outside this subset; preserve the validated original wire field when accepted.
bool reply_mailbox(std::string_view s) {
    if (address(s))
        return true;
    auto open = s.rfind('<');
    if (open == s.npos || s.back() != '>' || !address(s.substr(open + 1, s.size() - open - 2)))
        return false;
    auto phrase = s.substr(0, open);
    while (!phrase.empty()) {
        auto start = phrase.find_first_not_of(" \t");
        if (start == phrase.npos)
            return true;
        phrase.remove_prefix(start);
        if (phrase.front() == '"') {
            size_t end = 1;
            for (; end < phrase.size() && phrase[end] != '"'; ++end) {
                if (phrase[end] == '\\' && ++end == phrase.size())
                    return false;
            }
            if (end == phrase.size())
                return false;
            phrase.remove_prefix(end + 1);
            if (!phrase.empty() && phrase.front() != ' ' && phrase.front() != '\t')
                return false;
        } else {
            auto end = phrase.find_first_of(" \t");
            auto word = phrase.substr(0, end);
            for (auto c : word)
                if (c != '.' && !atom(std::string_view(&c, 1)))
                    return false;
            if (end == phrase.npos)
                return true;
            phrase.remove_prefix(end);
        }
    }
    return true;
}
// Conservative RFC 5322 3.6.4 subset. Unsupported syntax is refused, never sanitized.
bool identifiers(std::string s, bool single) {
    size_t count = 0;
    s = trim(std::move(s));
    while (!s.empty()) {
        auto end = s.find('>');
        auto content = end == s.npos ? std::string_view{} : std::string_view(s).substr(1, end - 1);
        auto at = content.find('@');
        // RFC 5322 message identifiers do not inherit SMTP's 254-byte address limit.
        if (s.front() != '<' || end == s.npos || content.size() > 900 || at == content.npos ||
            !dots(content.substr(0, at)) || !dots(content.substr(at + 1)))
            return false;
        ++count;
        s = trim(s.substr(end + 1));
    }
    return count && (!single || count == 1);
}
std::string b64(ByteView bytes) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned n = unsigned(bytes.data()[i]) << 16;
        if (i + 1 < bytes.size())
            n |= unsigned(bytes.data()[i + 1]) << 8;
        if (i + 2 < bytes.size())
            n |= bytes.data()[i + 2];
        out += alphabet[n >> 18];
        out += alphabet[(n >> 12) & 63];
        out += i + 1 < bytes.size() ? alphabet[(n >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? alphabet[n & 63] : '=';
    }
    return out;
}
ByteView bytes(std::string_view s) {
    return {reinterpret_cast<const uint8_t*>(s.data()), s.size()};
}
std::string json_string(std::string_view s) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else
            out += char(c);
    }
    return out + '"';
}
// RFC 2047 2/4: independent UTF-8 B words, <=75 bytes and never split a code point.
std::string words(const std::string& s) {
    std::string out;
    for (size_t pos = 0; pos < s.size();) {
        size_t end = std::min(pos + 30, s.size());
        while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80)
            --end;
        if (!out.empty())
            out += "\r\n ";
        out += "=?UTF-8?B?" + b64(bytes(std::string_view(s).substr(pos, end - pos))) + "?=";
        pos = end;
    }
    return out;
}
std::string lines(std::string s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out += "\r\n";
            if (i + 1 < s.size() && s[i + 1] == '\n')
                ++i;
        } else if (s[i] == '\n')
            out += "\r\n";
        else
            out += s[i];
    }
    return out;
}
// RFC 2046: a message/rfc822 body is an encapsulated message, not a
// base64-encoded leaf. Keep the original wire bytes, including its headers.
Status wire_message(const SubsetValue& v, const ExportCancel& cancel,
                    const util::ByteConsumer* output) {
    bool headers = true, field_seen = false, cr = false;
    size_t header_bytes = 0;
    std::string line;
    std::vector<uint8_t> chunk(65536);
    for (uint64_t at = 0; at < v.byte_count();) {
        if (cancel && cancel())
            return refusal("browse.canceled");
        auto n = static_cast<size_t>(std::min<uint64_t>(chunk.size(), v.byte_count() - at));
        const uint8_t* p;
        if (v.source) {
            auto rc = v.source->read_at(at, chunk.data(), n);
            if (!rc.ok())
                return rc;
            p = chunk.data();
        } else
            p = v.bytes.data() + at;
        if (output) {
            auto rc = (*output)({p, n});
            if (!rc.ok())
                return rc;
        } else
            for (size_t j = 0; j < n; ++j) {
                const auto c = p[j];
                if (headers && ++header_bytes > 1024 * 1024)
                    return refusal("eml_export.rfc822_headers");
                if (cr) {
                    if (c != '\n')
                        return refusal("eml_export.rfc822_wire");
                    cr = false;
                    if (headers) {
                        if (line.empty()) {
                            if (!field_seen)
                                return refusal("eml_export.rfc822_headers");
                            headers = false;
                        } else if (line[0] != ' ' && line[0] != '\t') {
                            auto colon = line.find(':');
                            if (!colon || colon == line.npos ||
                                !std::all_of(line.begin(), line.begin() + colon,
                                             [](char k) { return k >= 33 && k <= 126; }))
                                return refusal("eml_export.rfc822_headers");
                            field_seen = true;
                        } else if (!field_seen)
                            return refusal("eml_export.rfc822_headers");
                    }
                    line.clear();
                } else if (c == '\r')
                    cr = true;
                else {
                    if (!c || c >= 128 || c == '\n' || line.size() >= 998)
                        return refusal("eml_export.rfc822_wire");
                    line.push_back(static_cast<char>(c));
                    if (line == "--=_openmailstudio-")
                        return refusal("eml_export.rfc822_boundary");
                }
            }
        at += n;
    }
    return !output && (headers || cr) ? Status(refusal("eml_export.rfc822_wire")) : Status{};
}
// RFC 2231 3/4.1: UTF-8 percent-encoded continuations, split only between octets.
std::string filename(const std::string& name) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    size_t pos = 0, index = 0;
    while (pos < name.size()) {
        out += ";\r\n filename*" + std::to_string(index) + "*=" + (index == 0 ? "utf-8''" : "");
        auto end = pos + std::min(size_t(15), name.size() - pos);
        while (end > pos && end < name.size() &&
               (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80)
            --end;
        // Source names are strictly decoded before this point. Still guarantee
        // progress if a future caller supplies an invalid continuation sequence.
        if (end == pos)
            ++end;
        for (; pos < end; ++pos) {
            auto c = static_cast<unsigned char>(name[pos]);
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
        ++index;
    }
    return out;
}
Status emit(const Part& part, const util::ByteConsumer& output, const ExportCancel& cancel,
            unsigned& token, std::vector<uint8_t>& chunk) {
    auto put = [&](std::string_view s) -> Status {
        if (cancel && cancel())
            return refusal("browse.canceled");
        return output(bytes(s));
    };
    std::string boundary;
    if (part.signed_entity) {
        auto status = put(part.mime + "\r\n\r\n");
        if (!status.ok())
            return status;
        for (uint64_t pos = part.payload_offset; pos < part.payload->byte_count();) {
            if (cancel && cancel())
                return refusal("browse.canceled");
            auto n = size_t(std::min<uint64_t>(chunk.size(), part.payload->byte_count() - pos));
            if (part.payload->source) {
                status = part.payload->source->read_at(pos, chunk.data(), n);
                if (!status.ok())
                    return status;
            } else
                std::copy_n(part.payload->bytes.data() + pos, n, chunk.data());
            status = output({chunk.data(), n});
            if (!status.ok())
                return status;
            pos += n;
        }
        return {};
    }
    auto header = "Content-Type: " + part.mime;
    if (part.mime == "message/rfc822" || part.mime == "message/delivery-status")
        header += "\r\nContent-Transfer-Encoding: 7bit";
    else if (!part.children.empty()) {
        // RFC 2046 5.1.1: '-' cannot occur in the base64 leaf bodies; unique per container.
        boundary = "=_openmailstudio-" + std::to_string(++token);
        header += ";\r\n boundary=\"" + boundary + "\"";
        if (part.mime == "multipart/related")
            header += "; type=\"text/html\"";
    } else
        header += "\r\nContent-Transfer-Encoding: base64";
    if (!part.name.empty())
        header +=
            "\r\nContent-Disposition: " + std::string(part.related ? "inline" : "attachment") +
            filename(part.name);
    if (!part.cid.empty())
        header += "\r\nContent-ID: <" + part.cid + ">";
    if (!part.original_cid.empty())
        header += "\r\nX-OPENMAILSTUDIO-Original-Content-ID: " + words(part.original_cid);
    if (!part.original_mime.empty())
        header += "\r\nX-OPENMAILSTUDIO-Original-Content-Type: " + words(part.original_mime);
    for (const auto& alias : part.aliases)
        header += "\r\nX-OPENMAILSTUDIO-Inline-Resource-Alias: " + words(alias);
    if (!part.location.empty())
        header += "\r\nContent-Location: " + part.location;
    if (!part.original_location.empty())
        header += "\r\nX-OPENMAILSTUDIO-Original-Content-Location: " + words(part.original_location);
    auto status = put(header + "\r\n\r\n");
    if (!status.ok())
        return status;
    if (part.mime == "message/delivery-status")
        return put(part.text);
    if (part.mime == "message/rfc822") {
        if (part.payload)
            return wire_message(*part.payload, cancel, &output);
        status = put(part.message_headers);
        if (!status.ok())
            return status;
        return emit(part.children.front(), output, cancel, token, chunk);
    }
    if (!part.children.empty()) {
        for (const auto& child : part.children) {
            status = put("--" + boundary + "\r\n");
            if (!status.ok())
                return status;
            status = emit(child, output, cancel, token, chunk);
            if (!status.ok())
                return status;
            status = put("\r\n");
            if (!status.ok())
                return status;
        }
        return put("--" + boundary + "--\r\n");
    }
    auto source = part.payload          ? part.payload->source
                  : part.object_payload ? part.object_payload->object_source
                                        : util::SharedBytes{};
    const auto* payload = part.payload          ? &part.payload->bytes
                          : part.object_payload ? &part.object_payload->object_data
                                                : nullptr;
    uint64_t size = source ? source->size() : payload ? payload->size() : part.text.size();
    // RFC 2045 6.8: 57 octets -> 76 columns. Read ~57 KiB, write ~78 KiB at a time.
    for (uint64_t pos = 0; pos < size;) {
        if (cancel && cancel())
            return refusal("browse.canceled");
        size_t n = static_cast<size_t>(std::min<uint64_t>(57 * 1024, size - pos));
        const uint8_t* data = nullptr;
        if (source) {
            status = source->read_at(pos, chunk.data(), n);
            if (!status.ok())
                return status;
            data = chunk.data();
        } else
            data = payload ? payload->data() + pos
                           : reinterpret_cast<const uint8_t*>(part.text.data()) + pos;
        std::string encoded;
        encoded.reserve(80 * 1024);
        for (size_t i = 0; i < n; i += 57)
            encoded += b64({data + i, std::min(size_t(57), n - i)}) + "\r\n";
        status = put(encoded);
        if (!status.ok())
            return status;
        pos += n;
    }
    return {};
}
} // namespace openmailstudio::msg::eml_detail

namespace openmailstudio::msg {
using namespace eml_detail;
Status serialize_eml(const MessageExportView& view, const util::ByteConsumer& output,
                     ExportCancel cancel, std::vector<std::string>* notices) {
    if (notices)
        notices->clear();
    if (cancel && cancel())
        return refusal("browse.canceled");
    if (view.raw.messages.size() != 1)
        return refusal("eml_export.message");
    ExportContentBudget budget;
    Build b(budget);
    b.cancel = cancel;
    b.resolved_addresses = &view.resolved_addresses;
    if (view.address_resolution_incomplete)
        b.notices.insert("eml_export.address_resolution_incomplete");
    const auto& m = view.raw.messages[0];
    auto headers = b.headers(m);
    if (b.error)
        return *b.error;
    auto root = b.message(m);
    if (b.error)
        return *b.error;
    for (const auto& notice : b.notices)
        headers += "X-OPENMAILSTUDIO-Export-Notice: " + notice + "\r\n";
    if (headers.size() > 1024 * 1024)
        return refusal("eml_export.header_limit");
    if (cancel && cancel())
        return refusal("browse.canceled");
    auto status = output(bytes(headers));
    if (!status.ok())
        return status;
    unsigned token = 0;
    std::vector<uint8_t> chunk(64 * 1024);
    status = emit(root, output, cancel, token, chunk);
    if (status.ok() && notices)
        notices->assign(b.notices.begin(), b.notices.end());
    return status;
}
} // namespace openmailstudio::msg
