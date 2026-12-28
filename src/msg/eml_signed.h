#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <string>

#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::msg::eml_signed {
struct Entity {
    std::string content_type;
    uint64_t body_offset = 0;
};
// MS-OXOSMIME 2.1.3.1.2.3: retain the last Content-Type and the original
// signed MIME body byte-for-byte. This validates framing, not certificate trust.
inline util::Result<Entity> inspect(const SubsetValue& value, const ExportCancel& cancel) {
    auto bad = [] {
        return util::make_error(util::ErrorKind::kUnsupported, "eml_export.signed_mime", 0);
    };
    Entity result;
    std::string line, field_name, field_wire, field_value, content_value;
    std::string boundary, protocol;
    bool headers = true, cr = false, closed = false, signature_header = false,
         signature_headers = false, signature_base64 = false;
    uint64_t signature_bytes = 0, signature_header_bytes = 0;
    unsigned padding = 0;
    unsigned delimiters = 0;
    uint64_t position = 0;
    auto lowercase = [](std::string s) {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        return s;
    };
    auto trim = [](std::string s) {
        auto first = s.find_first_not_of(" \t");
        return first == s.npos ? std::string{}
                               : s.substr(first, s.find_last_not_of(" \t") - first + 1);
    };
    auto finish_field = [&] {
        if (field_name == "content-type") {
            result.content_type = field_wire;
            content_value = field_value;
        }
    };
    auto parameters = [&]() {
        auto token = [](std::string_view s) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
                return c > 32 && c < 127 &&
                       std::string_view("()<>@,;:\\\"/[]?=").find(c) == std::string_view::npos;
            });
        };
        auto semicolon = content_value.find(';');
        if (lowercase(trim(content_value.substr(0, semicolon))) != "multipart/signed" ||
            semicolon == content_value.npos)
            return false;
        size_t p = semicolon + 1;
        std::map<std::string, std::string> params;
        while (p < content_value.size()) {
            auto equal = content_value.find('=', p);
            if (equal == content_value.npos)
                return false;
            auto key = lowercase(trim(content_value.substr(p, equal - p)));
            p = equal + 1;
            while (p < content_value.size() &&
                   (content_value[p] == ' ' || content_value[p] == '\t'))
                ++p;
            std::string value;
            if (p < content_value.size() && content_value[p] == '"') {
                ++p;
                while (p < content_value.size() && content_value[p] != '"') {
                    if (content_value[p] == '\\' && ++p == content_value.size())
                        return false;
                    value += content_value[p++];
                }
                if (p == content_value.size())
                    return false;
                ++p;
                while (p < content_value.size() &&
                       (content_value[p] == ' ' || content_value[p] == '\t'))
                    ++p;
                if (p < content_value.size() && content_value[p] != ';')
                    return false;
            } else {
                auto end = content_value.find(';', p);
                value = trim(content_value.substr(p, end == content_value.npos ? end : end - p));
                p = end == content_value.npos ? content_value.size() : end;
                if (!token(value))
                    return false;
            }
            if (!token(key) || value.empty() || !params.emplace(key, value).second)
                return false;
            if (p < content_value.size() && ++p == content_value.size())
                return false;
        }
        boundary = params["boundary"];
        protocol = lowercase(params["protocol"]);
        // RFC 2046 5.1.1 / RFC 1847 2.1. Reserve our generated boundary namespace.
        return !boundary.empty() && boundary.size() <= 70 && boundary.back() != ' ' &&
               std::all_of(boundary.begin(), boundary.end(),
                           [](unsigned char c) {
                               return std::isalnum(c) ||
                                      std::string_view("'()+_,-./:=? ").find(c) !=
                                          std::string_view::npos;
                           }) &&
               (protocol == "application/pkcs7-signature" ||
                protocol == "application/x-pkcs7-signature") &&
               !params["micalg"].empty();
    };
    auto complete_line = [&]() {
        if (headers) {
            if (position > kExportHeaderBytes)
                return false;
            if (line.empty()) {
                finish_field();
                headers = false;
                result.body_offset = position;
                return parameters();
            }
            if (line.front() == ' ' || line.front() == '\t') {
                if (field_name.empty())
                    return false;
                field_wire += "\r\n" + line;
                field_value += ' ' + trim(line);
            } else {
                finish_field();
                auto colon = line.find(':');
                if (colon == line.npos || !colon ||
                    !std::all_of(line.begin(), line.begin() + colon,
                                 [](unsigned char c) { return c > 32 && c < 127 && c != ':'; }))
                    return false;
                field_name = lowercase(line.substr(0, colon));
                field_wire = line;
                field_value = trim(line.substr(colon + 1));
            }
        } else {
            if (line.starts_with("--=_openmailstudio-"))
                return false;
            auto delimiter = "--" + boundary;
            if (trim(line) == delimiter) {
                if (closed || ++delimiters > 2)
                    return false;
                if (delimiters == 2) {
                    signature_headers = true;
                    field_name.clear();
                    field_value.clear();
                }
                return true;
            }
            if (trim(line) == delimiter + "--") {
                if (closed || delimiters != 2 || signature_headers || !signature_header ||
                    !signature_base64 || !signature_bytes || signature_bytes % 4)
                    return false;
                closed = true;
                return true;
            }
            if (delimiters == 2 && !closed) {
                if (signature_headers) {
                    signature_header_bytes += line.size() + 2;
                    if (signature_header_bytes > kExportHeaderBytes)
                        return false;
                    auto finish = [&]() {
                        if (field_name == "content-type") {
                            if (signature_header)
                                return false;
                            auto media =
                                lowercase(trim(field_value.substr(0, field_value.find(';'))));
                            // RFC 2311 Appendix C.1: historical x- is equivalent.
                            if (media != "application/pkcs7-signature" &&
                                media != "application/x-pkcs7-signature")
                                return false;
                            signature_header = true;
                        } else if (field_name == "content-transfer-encoding") {
                            if (signature_base64 || lowercase(trim(field_value)) != "base64")
                                return false;
                            signature_base64 = true;
                        }
                        return true;
                    };
                    if (line.empty()) {
                        if (!finish())
                            return false;
                        signature_headers = false;
                    } else if (line.front() == ' ' || line.front() == '\t') {
                        if (field_name.empty())
                            return false;
                        field_value += ' ' + trim(line);
                    } else {
                        if (!finish())
                            return false;
                        auto colon = line.find(':');
                        if (!colon || colon == line.npos ||
                            !std::all_of(line.begin(), line.begin() + colon, [](unsigned char c) {
                                return c > 32 && c < 127 && c != ':';
                            }))
                            return false;
                        field_name = lowercase(line.substr(0, colon));
                        field_value = trim(line.substr(colon + 1));
                    }
                } else {
                    for (unsigned char c : line) {
                        if (c == ' ' || c == '\t')
                            continue;
                        if (c == '=') {
                            if (++padding > 2)
                                return false;
                        } else if (padding || !(std::isalnum(c) || c == '+' || c == '/'))
                            return false;
                        ++signature_bytes;
                    }
                }
            }
        }
        return true;
    };
    std::vector<uint8_t> buffer(64 * 1024);
    while (position < value.byte_count()) {
        if (cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        auto size = size_t(std::min<uint64_t>(buffer.size(), value.byte_count() - position));
        if (value.source) {
            auto read = value.source->read_at(position, buffer.data(), size);
            if (!read.ok())
                return read.error();
        } else
            std::copy_n(value.bytes.data() + position, size, buffer.data());
        for (size_t i = 0; i < size; ++i) {
            auto c = buffer[i];
            ++position;
            if (cr) {
                if (c != '\n')
                    return bad();
                cr = false;
                if (!complete_line())
                    return bad();
                line.clear();
            } else if (c == '\r')
                cr = true;
            else if (c == '\n' || (c < 32 && c != '\t') || c >= 127 || line.size() == 998)
                return bad();
            else
                line += char(c);
        }
    }
    if (cr || (!line.empty() && !complete_line()) || headers || !closed || !signature_header)
        return bad();
    return result;
}
} // namespace openmailstudio::msg::eml_signed
