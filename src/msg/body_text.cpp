#include "body_text_internal.h"
#include <array>
#include <charconv>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include "rtf_html.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg {
using namespace body_detail;
Result<std::string> decode_utf16_text(ByteView bytes, bool truncated) {
    if (bytes.size() % 2)
        return bad("body.utf16_length");
    std::string out;
    out.reserve(bytes.size() / 2);
    auto unit = [&](size_t i) -> uint32_t {
        return bytes.data()[i] | (uint32_t(bytes.data()[i + 1]) << 8);
    };
    for (size_t i = 0; i < bytes.size(); i += 2) {
        uint32_t c = unit(i);
        if (i == 0 && c == 0xfeff)
            continue;
        if (c >= 0xd800 && c <= 0xdbff) {
            if (truncated && i + 2 == bytes.size())
                break;
            if (i + 4 > bytes.size())
                return bad("body.utf16", i);
            auto low = unit(i + 2);
            if (low < 0xdc00 || low > 0xdfff)
                return bad("body.utf16", i + 2);
            c = 0x10000 + ((c - 0xd800) << 10) + low - 0xdc00;
            i += 2;
        } else if (c >= 0xdc00 && c <= 0xdfff)
            return bad("body.utf16", i);
        if (c)
            text_encoding::append_utf8(out, c);
    }
    return out;
}
Result<std::string> decode_mail_text(ByteView bytes, uint32_t codepage, bool truncated) {
    if (bytes.size() > kBodyInputBytes)
        return bad("body.input_limit");
    if (bytes.size() >= 2 && bytes.data()[0] == 0xff && bytes.data()[1] == 0xfe)
        return decode_utf16_text(ByteView(bytes.data() + 2, bytes.size() - 2, bytes.base() + 2),
                                 truncated);
    if (bytes.size() >= 3 && bytes.data()[0] == 0xef && bytes.data()[1] == 0xbb &&
        bytes.data()[2] == 0xbf) {
        codepage = 65001;
        bytes = ByteView(bytes.data() + 3, bytes.size() - 3, bytes.base() + 3);
    }
    if (codepage == 1200)
        return decode_utf16_text(bytes, truncated);
    if (!codepage)
        codepage = 65001;
    // RTF has many short runs of ASCII markup between controls. ASCII bytes
    // map identically in these codepages (never apply this to stateful encodings).
    if (!bytes.empty() && (codepage == 65001 || codepage == 936 || codepage == 1252) &&
        std::all_of(bytes.data(), bytes.data() + bytes.size(),
                    [](uint8_t c) { return c && c < 128; }))
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!IsValidCodePage(codepage) || codepage == CP_UTF7 || codepage == CP_SYMBOL)
        return util::make_error(util::ErrorKind::kUnsupported, "body.codepage", 0, codepage);
    if (bytes.empty())
        return std::string{};
    // No locale-dependent CP_ACP. A cut final multibyte character is omitted only for partial
    // input.
    size_t count = bytes.size();
    DWORD flags = MB_ERR_INVALID_CHARS;
    bool verify_roundtrip = false;
    int wide_count =
        MultiByteToWideChar(codepage, flags, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(count), nullptr, 0);
    if (!wide_count) {
        if (GetLastError() == ERROR_INVALID_FLAGS) {
            // Windows' ISO-2022-JP converter does not accept MB_ERR_INVALID_CHARS.
            // Accept only whole, reversible inputs; never guess their encoding.
            if (codepage != 50220 || truncated)
                return util::make_error(util::ErrorKind::kUnsupported, "body.codepage_strict", 0,
                                        codepage);
            // A converter may pass an unknown escape through verbatim. A byte-for-byte
            // round trip alone would not detect that. Validate RFC 1468 designations
            // and complete JIS pairs before asking Windows for the Unicode mapping.
            bool pairs = false;
            for (size_t i = 0; i < count;) {
                auto c = bytes.data()[i++];
                if (c == 0x1b) {
                    if (count - i < 2)
                        return bad("body.iso2022jp", i - 1);
                    const auto a = bytes.data()[i++], b = bytes.data()[i++];
                    if (a == '(' && (b == 'B' || b == 'J'))
                        pairs = false;
                    else if (a == '$' && (b == 'B' || b == '@'))
                        pairs = true;
                    else
                        return bad("body.iso2022jp", i - 3);
                } else if (c >= 128 || c == 14 || c == 15)
                    return bad("body.iso2022jp", i - 1);
                else if (pairs) {
                    if (c < 33 || c > 126 || i == count || bytes.data()[i] < 33 ||
                        bytes.data()[i] > 126)
                        return bad("body.iso2022jp", i - 1);
                    ++i;
                }
            }
            if (pairs)
                return bad("body.iso2022jp", count);
            flags = 0;
            verify_roundtrip = true;
        } else if (truncated && codepage == 65001) {
            size_t start = count - 1;
            while (start && (bytes.data()[start] & 0xc0) == 0x80)
                --start;
            auto lead = bytes.data()[start];
            size_t width = lead >= 0xc2 && lead <= 0xdf   ? 2
                           : lead >= 0xe0 && lead <= 0xef ? 3
                           : lead >= 0xf0 && lead <= 0xf4 ? 4
                                                          : 0;
            bool valid = width && count - start < width;
            for (size_t at = start + 1; at < count; ++at)
                valid &= (bytes.data()[at] & 0xc0) == 0x80;
            if (start + 1 < count) {
                auto next = bytes.data()[start + 1];
                if (lead == 0xe0)
                    valid &= next >= 0xa0;
                if (lead == 0xed)
                    valid &= next <= 0x9f;
                if (lead == 0xf0)
                    valid &= next >= 0x90;
                if (lead == 0xf4)
                    valid &= next <= 0x8f;
            }
            if (valid)
                count = start;
        } else if (truncated && IsDBCSLeadByteEx(codepage, bytes.data()[count - 1]))
            --count;
        if (!count)
            return std::string{};
        wide_count =
            MultiByteToWideChar(codepage, flags, reinterpret_cast<const char*>(bytes.data()),
                                static_cast<int>(count), nullptr, 0);
    }
    if (!wide_count)
        return bad("body.encoding");
    if (codepage == 65001) {
        // The Windows validation above covered exactly count bytes, including
        // the truncation rules. Do not round-trip valid UTF-8 through UTF-16.
        auto text = std::string(reinterpret_cast<const char*>(bytes.data()), count);
        if (text.starts_with("\xef\xbb\xbf"))
            text.erase(0, 3);
        std::erase(text, '\0');
        return text;
    }
    std::wstring wide(static_cast<size_t>(wide_count), L'\0');
    if (MultiByteToWideChar(codepage, flags, reinterpret_cast<const char*>(bytes.data()),
                            static_cast<int>(count), wide.data(), wide_count) != wide_count)
        return bad("body.encoding");
    if (verify_roundtrip) {
        std::vector<char> encoded(count);
        int written = WideCharToMultiByte(codepage, 0, wide.data(), wide_count, encoded.data(),
                                          static_cast<int>(count), nullptr, nullptr);
        if (written != static_cast<int>(count) ||
            std::memcmp(encoded.data(), bytes.data(), count) != 0)
            return util::make_error(util::ErrorKind::kUnsupported, "body.codepage_strict", 0,
                                    codepage);
    }
    static_assert(sizeof(wchar_t) == 2); // Windows uses little-endian UTF-16.
    return decode_utf16_text(
        ByteView(reinterpret_cast<const uint8_t*>(wide.data()), wide.size() * 2));
}
Result<std::string> decode_html_source(ByteView bytes, uint32_t codepage, bool truncated,
                                       bool* used_meta) {
    if (used_meta)
        *used_meta = false;
    if (bytes.size() > kBodyInputBytes)
        return bad("body.input_limit");
    const bool bom = bytes.size() >= 2 && bytes.data()[0] == 0xff && bytes.data()[1] == 0xfe ||
                     bytes.size() >= 3 && bytes.data()[0] == 0xef && bytes.data()[1] == 0xbb &&
                         bytes.data()[2] == 0xbf;
    if (!codepage && !bom) {
        // WHATWG HTML 13.2.3.2 prescan: declarations belong to meta attributes, not
        // arbitrary text/comments/other attributes. Only this bounded encoding subset is supported.
        auto prefix = lower(std::string_view(reinterpret_cast<const char*>(bytes.data()),
                                             std::min(bytes.size(), size_t(1024))));
        for (size_t at = 0; at < prefix.size();) {
            if (prefix.compare(at, 4, "<!--") == 0) {
                if (prefix.compare(at + 4, 1, ">") == 0) {
                    at += 5;
                    continue;
                }
                if (prefix.compare(at + 4, 2, "->") == 0) {
                    at += 6;
                    continue;
                }
                auto end = prefix.find("-->", at + 4);
                if (end == std::string::npos)
                    break;
                at = end + 3;
                continue;
            }
            if (prefix[at++] != '<')
                continue;
            auto start = at;
            if (at < prefix.size() && prefix[at] == '/')
                ++at;
            while (at < prefix.size() && !space(prefix[at]) && prefix[at] != '/' &&
                   prefix[at] != '>')
                ++at;
            const bool meta = prefix.substr(start, at - start) == "meta";
            std::map<std::string, std::string> attributes;
            bool closed = false;
            while (at < prefix.size()) {
                while (at < prefix.size() && (space(prefix[at]) || prefix[at] == '/'))
                    ++at;
                if (at == prefix.size())
                    break;
                if (prefix[at] == '>') {
                    ++at;
                    closed = true;
                    break;
                }
                auto key_start = at;
                while (at < prefix.size() && !space(prefix[at]) && prefix[at] != '=' &&
                       prefix[at] != '/' && prefix[at] != '>')
                    ++at;
                auto key = prefix.substr(key_start, at - key_start);
                if (at == key_start) {
                    ++at;
                    continue;
                }
                while (at < prefix.size() && space(prefix[at]))
                    ++at;
                std::string value;
                if (at < prefix.size() && prefix[at] == '=') {
                    ++at;
                    while (at < prefix.size() && space(prefix[at]))
                        ++at;
                    char quote = at < prefix.size() && (prefix[at] == '\'' || prefix[at] == '"')
                                     ? prefix[at++]
                                     : 0;
                    auto value_start = at;
                    while (at < prefix.size() &&
                           (quote ? prefix[at] != quote : !space(prefix[at]) && prefix[at] != '>'))
                        ++at;
                    value = prefix.substr(value_start, at - value_start);
                    if (quote && at < prefix.size())
                        ++at;
                }
                attributes.emplace(std::move(key), std::move(value)); // first duplicate wins
            }
            if (!closed)
                break;
            if (!meta)
                continue;
            std::string name;
            if (auto charset = attributes.find("charset"); charset != attributes.end())
                name = charset->second;
            else if (attributes["http-equiv"] == "content-type") {
                const auto& content = attributes["content"];
                auto pos = content.find("charset");
                if (pos != std::string::npos) {
                    pos += 7;
                    while (pos < content.size() && space(content[pos]))
                        ++pos;
                    if (pos < content.size() && content[pos++] == '=') {
                        while (pos < content.size() && space(content[pos]))
                            ++pos;
                        char quote =
                            pos < content.size() && (content[pos] == '\'' || content[pos] == '"')
                                ? content[pos++]
                                : 0;
                        auto end = pos;
                        while (end < content.size() &&
                               (quote ? content[end] != quote
                                      : !space(content[end]) && content[end] != ';'))
                            ++end;
                        name = content.substr(pos, end - pos);
                    }
                }
            }
            while (!name.empty() && space(name.front()))
                name.erase(name.begin());
            while (!name.empty() && space(name.back()))
                name.pop_back();
            if (name.empty())
                continue;
            static const std::map<std::string, uint32_t> encodings = {
                {"utf-8", 65001},   {"utf8", 65001},        {"gb2312", 936},
                {"gbk", 936},       {"gb18030", 54936},     {"big5", 950},
                {"shift_jis", 932}, {"windows-1252", 1252}, {"iso-8859-1", 1252},
                {"us-ascii", 1252}, {"utf-16", 65001},      {"utf-16le", 65001},
                {"utf-16be", 65001}};
            auto found = encodings.find(name);
            if (found == encodings.end())
                return util::make_error(util::ErrorKind::kUnsupported, "body.html_charset", at);
            // Binary HTML exported to MSG retains its original bytes and meta.
            // Match the mailbox renderer and EML writer when a stale declaration
            // disagrees with valid UTF-8. Stored codepages and BOMs bypass this scan.
            if (found->second != 65001) {
                auto utf8 = decode_mail_text(bytes, 65001, truncated);
                if (utf8.ok())
                    return utf8;
                auto recovered = decode_mail_text(bytes, found->second, truncated);
                if (used_meta)
                    *used_meta = recovered.ok();
                return recovered;
            }
            codepage = found->second;
            break;
        }
    }
    return decode_mail_text(bytes, codepage, truncated);
}
Result<BodyText> extract_body_text(BodyKind kind, ByteView bytes, uint32_t codepage, bool truncated,
                                   BodyCancel cancel, bool for_search, bool contact_notes) {
    if (stopped(cancel))
        return bad("body.canceled");
    if (bytes.size() > kBodyInputBytes)
        return bad("body.input_limit");
    if (kind == BodyKind::rtf) {
        if (truncated)
            return util::make_error(util::ErrorKind::kUnsupported, "body.rtf_partial", 0);
        auto raw = decompress_rtf(bytes, cancel);
        if (!raw.ok())
            return raw.error();
        return extract_raw_rtf(
            {reinterpret_cast<const char*>(raw.value().data()), raw.value().size()}, codepage,
            cancel, for_search, contact_notes);
    }
    auto decoded = kind == BodyKind::html ? decode_html_source(bytes, codepage, truncated)
                                          : decode_mail_text(bytes, codepage, truncated);
    if (!decoded.ok())
        return decoded.error();
    if (kind == BodyKind::html) {
        auto result = html_text(decoded.value(), cancel, for_search);
        if (!result.ok())
            return result.error();
        auto body = result.take();
        if (truncated)
            body.partial(BodyGap::input_limit);
        return body;
    }
    BodyText result;
    result.kind = "plain";
    result.text = decoded.take();
    if (truncated)
        result.partial(BodyGap::input_limit);
    if (result.text.size() > kBodyTextBytes) {
        size_t end = kBodyTextBytes;
        while (end && (static_cast<unsigned char>(result.text[end]) & 0xc0) == 0x80)
            --end;
        result.text.resize(end);
        result.partial(BodyGap::output_limit);
    }
    if (stopped(cancel))
        return bad("body.canceled");
    return result;
}
} // namespace openmailstudio::msg
