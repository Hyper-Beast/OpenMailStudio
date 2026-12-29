#include "eml_builder.h"
#include "attachment_metadata.h"
#include "eml_html_cid.h"
#include "rtf_html.h"
#include "source_text.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg::eml_detail {
// [MS-OXTNEF] 2.1.3.2/2.1.3.4, 2.2.3.1–2: a body-only TNEF alternative.
// Only the already validated original compressed RTF is encapsulated. There are
// no recipients, attachments, named properties, rules or source identity changes.
std::string rtf_body_tnef(std::string_view compressed, uint32_t message_cp) {
    const auto integer = [](uint32_t value, unsigned bytes = 4) {
        std::string result;
        for (unsigned i = 0; i < bytes; ++i)
            result += static_cast<char>(value >> (i * 8));
        return result;
    };
    const auto attribute = [&](uint32_t tag, std::string_view data) {
        uint16_t checksum = 0;
        for (unsigned char c : data)
            checksum = static_cast<uint16_t>(checksum + c);
        return std::string(1, '\x01') + integer(tag) + integer(static_cast<uint32_t>(data.size())) +
               std::string(data) + integer(checksum, 2);
    };
    const auto scalar = [&](uint32_t tag, std::string data) {
        data.append((4 - data.size() % 4) % 4, '\0');
        return integer(tag) + data;
    };
    // MS-OXRTFCP binary plus representation metadata for the sole RTF body.
    // OEM strings here are ASCII only; MessageCodepage retains the source hint.
    auto properties = integer(4) + integer(0x10090102) + integer(1) +
                      integer(static_cast<uint32_t>(compressed.size())) + std::string(compressed);
    properties.append((4 - compressed.size() % 4) % 4, '\0');
    properties += scalar(0x0e1f000b, integer(1, 2));
    properties += scalar(0x10160003, integer(2));
    properties += scalar(0x3ffd0003, integer(message_cp ? message_cp : 1252));
    // MS-OXTNEF signature, legacy key, version, OEM CP, class and MessageProps.
    return integer(0x223e9f78) + integer(1, 2) + attribute(0x00089006, integer(0x00010000)) +
           attribute(0x00069007, integer(1252) + integer(0)) +
           attribute(0x00078008, std::string("IPM.Note\0", 9)) + attribute(0x00069003, properties);
}

void Build::fail(const char* code) {
    if (!error)
        error = refusal(code);
}

void Build::append_extra(std::string value) {
    if (extra.size() > 1024 * 1024 || value.size() > 1024 * 1024 - extra.size())
        fail("eml_export.header_limit");
    else
        extra += value;
}

const SubsetValue* Build::find(const Values& values, uint16_t id) {
    auto it =
        std::find_if(values.begin(), values.end(), [&](const auto& v) { return v.prop_id == id; });
    return it == values.end() ? nullptr : &*it;
}

std::vector<uint8_t> Build::load(const SubsetValue& v, size_t cap) {
    if (error)
        return {};
    if (!v.readable || v.absent) {
        fail("eml_export.missing_value");
        return {};
    }
    if (v.byte_count() > cap) {
        fail("eml_export.value_limit");
        return {};
    }
    if (!v.source)
        return v.bytes;
    std::vector<uint8_t> out(static_cast<size_t>(v.byte_count()));
    auto read = v.source->read_at(0, out.data(), out.size());
    if (!read.ok())
        error = read.error();
    return out;
}

uint64_t Build::number(const Values& values, uint16_t id, uint16_t type, size_t size) {
    auto v = find(values, id);
    if (!v || v->absent)
        return 0;
    if (v->prop_type != type) {
        fail("eml_export.property_type");
        return 0;
    }
    auto data = load(*v, size);
    if (data.size() != size) {
        fail("eml_export.property_size");
        return 0;
    }
    uint64_t n = 0;
    for (size_t i = 0; i < size; ++i)
        n |= uint64_t(data[i]) << (8 * i);
    return n;
}

std::string Build::checked(util::Result<std::string> result) {
    if (!result.ok()) {
        if (!error)
            error = result.error();
        return {};
    }
    return result.take();
}

std::string Build::decode(const std::vector<uint8_t>& data, uint32_t codepage) {
    return error ? std::string{} : checked(decode_source_bytes(data, codepage));
}

std::string Build::text(const Values& values, uint16_t id, size_t cap) {
    auto v = find(values, id);
    if (!v || error)
        return {};
    if (v->prop_type != 0x001f && v->prop_type != 0x001e) {
        fail("eml_export.property_type");
        return {};
    }
    auto data = load(*v, cap);
    return error ? std::string{} : checked(decode_source_string(data, id, v->prop_type, cp, cap));
}

std::string Build::heading(const Values& v, uint16_t id) {
    if (auto field = find(v, id); field && field->absent)
        return {};
    auto s = text(v, id);
    // Preserve legal Subject tabs (RFC 5322 2.2/3.2.5) and all UTF-8 bytes.
    const auto control = [id](unsigned char c) {
        return (c < 32 && !(id == 0x0037 && c == '\t')) || c == 127;
    };
    const auto first = std::find_if(s.begin(), s.end(), control);
    if (first == s.end())
        return s;

    // Only repair display text. Joining pieces of an address, a content ID or
    // a MIME type could silently change the identity of the original field.
    const bool filename = id == 0x3707 || id == 0x3704;
    if (id == 0x0037)
        notices.insert("eml_export.subject_cleaned");
    else if (id == 0x0c1a || id == 0x0042 || id == 0x3001)
        notices.insert("eml_export.display_name_cleaned");
    else if (filename && !protected_message)
        notices.insert("eml_export.attachment_name_cleaned");
    else {
        fail("eml_export.header_control");
        return {};
    }

    // Treat a run such as CRLF as a single separator. Do not join words or
    // turn a control-only filename into an empty name.
    auto out = first;
    for (auto it = first; it != s.end();) {
        if (!control(*it)) {
            *out++ = *it++;
            continue;
        }
        it = std::find_if_not(it, s.end(), control);
        if (filename)
            *out++ = '_';
        else if (out != s.begin() && it != s.end() && out[-1] != ' ' && *it != ' ')
            *out++ = ' ';
    }
    s.erase(out, s.end());
    return s;
}

std::string Build::attachment_heading(const SubsetAttachment& a, uint16_t id) {
    if (attachment_row_matches(a) &&
        attachment_projection(find(a.values, id) != nullptr, a.row_values, id).from_row)
        return heading(a.row_values, id);
    return heading(a.values, id);
}

std::string Build::attachment_name(const SubsetAttachment& a) {
    auto name = attachment_heading(a, 0x3707);
    return name.empty() ? attachment_heading(a, 0x3704) : name;
}

Part Build::body(const SubsetMessage& m) {
    if (source_record) {
        // An IPM.Network item is not an ordinary email. Its application/json
        // body is an explicitly identified source-record archive, with raw bytes,
        // types, absent values and named identities; no email body is fabricated.
        Part p;
        p.mime = "application/json";
        auto properties = [&](const Values& values, bool schema = false) {
            std::string out = "[";
            for (const auto& v : values) {
                if (out.size() > 1)
                    out += ',';
                out += "{\"id\":" + std::to_string(v.prop_id) +
                       ",\"type\":" + std::to_string(v.prop_type) +
                       ",\"absent\":" + (v.absent ? "true" : "false");
                if (!schema && !v.absent) {
                    auto data = load(v, kExportTextBytes);
                    out += ",\"data_base64\":" + json_string(b64({data.data(), data.size()}));
                }
                if (v.named) {
                    std::vector<uint8_t> name;
                    for (auto c : v.name) {
                        name.push_back(uint8_t(c));
                        name.push_back(uint8_t(c >> 8));
                    }
                    out +=
                        ",\"named\":true,\"name_resolved\":" +
                        std::string(v.name_resolved ? "true" : "false") +
                        ",\"name_is_string\":" + (v.name_is_string ? "true" : "false") +
                        ",\"name_utf16le_base64\":" + json_string(b64({name.data(), name.size()})) +
                        ",\"numeric_name\":" + std::to_string(v.numeric_name) +
                        ",\"guid_index\":" + std::to_string(v.guid_index) +
                        ",\"guid_resolved\":" + (v.guid_resolved ? "true" : "false") +
                        ",\"guid_base64\":" + json_string(b64({v.guid.data(), v.guid.size()}));
                }
                out += '}';
                if (out.size() > kExportTextBytes) {
                    fail("eml_export.value_limit");
                    break;
                }
            }
            return out + ']';
        };
        p.text = "{\"format\":\"openmailstudio.source-record.v1\",\"message_class\":\"IPM.Network\","
                 "\"recipient_table_present\":" +
                 std::string(m.recipient_table ? "true" : "false") +
                 ",\"properties\":" + properties(m.values) +
                 ",\"recipient_columns\":" + properties(m.recipient_columns, true) +
                 ",\"recipients\":[";
        for (size_t i = 0; i < m.recipients.size(); ++i) {
            if (i)
                p.text += ',';
            p.text += "{\"row_id\":" + std::to_string(m.recipients[i].row_id) +
                      ",\"properties\":" + properties(m.recipients[i].values) + '}';
            if (p.text.size() > kExportTextBytes) {
                fail("eml_export.value_limit");
                break;
            }
        }
        p.text += "]}";
        return p;
    }
    std::vector<Part> alternatives;
    if (find(m.values, 0x1000)) {
        Part p;
        p.mime = "text/plain; charset=utf-8";
        p.text = lines(text(m.values, 0x1000, kExportTextBytes));
        alternatives.push_back(std::move(p));
    }
    if (auto v = find(m.values, 0x1013)) {
        Part p;
        eml_html::SourceEncoding source_encoding{};
        std::vector<uint8_t> original;
        if (v->prop_type == 0x0102) {
            auto data = load(*v, kExportTextBytes);
            uint32_t encoding = html_cp ? html_cp : cp;
            std::span<const uint8_t> payload(data);
            consume_html_bom(payload, encoding);
            // Decode strictly before synchronizing the in-band encoding declaration.
            p.text = lines(checked(decode_source_bytes(payload, encoding)));
            const bool ascii_latin1 =
                encoding == 28591 && alternatives.empty() && m.attachments.empty() &&
                std::all_of(payload.begin(), payload.end(), [](auto c) { return c < 128; });
            if (archive_item || ascii_latin1) {
                switch (encoding) {
                case 936:
                    source_encoding.label = "gb2312";
                    break;
                case 1252:
                    source_encoding.label = "windows-1252";
                    break;
                case 20127:
                    source_encoding.label = "us-ascii";
                    break;
                case 28591:
                    source_encoding.label = "iso-8859-1";
                    break;
                case 65001:
                    source_encoding.label = "utf-8";
                    break;
                }
                if (!source_encoding.label.empty())
                    original.assign(payload.begin(), payload.end());
            }
        } else
            p.text = lines(text(m.values, 0x1013, kExportTextBytes));
        if (!error) {
            auto normalized = eml_html::utf8_declarations(
                p.text, {}, true, source_encoding.label.empty() ? nullptr : &source_encoding);
            if (!normalized.ok())
                error = normalized.error();
            else if (source_encoding.matches)
                p.text.assign(original.begin(), original.end());
            else
                p.text = normalized.take();
        }
        // For an ASCII-only standalone HTML body the original bytes also encode Latin-1.
        // Keeping a matching source declaration preserves Outlook's plain-text link rendering.
        p.mime = source_encoding.matches
                     ? "text/html; charset=" + std::string(source_encoding.label)
                     : "text/html; charset=utf-8";
        alternatives.push_back(std::move(p));
    }
    if (alternatives.empty()) {
        if (auto v = find(m.values, 0x1009)) {
            if (v->prop_type != 0x0102) {
                fail("eml_export.property_type");
                return {};
            }
            auto data = load(*v, kBodyInputBytes);
            if (error)
                return {};
            auto unpacked = decompress_rtf({data.data(), data.size()}, cancel);
            if (!unpacked.ok()) {
                error = unpacked.error();
                return {};
            }
            Part p;
            // IANA application/rtf: binary, charset belongs to the RTF itself.
            p.mime = "application/rtf";
            p.text.assign(reinterpret_cast<const char*>(unpacked.value().data()),
                          unpacked.value().size());
            if (!p.text.starts_with("{\\rtf"))
                fail("eml_export.rtf_header");
            notices.insert("eml_export.rtf_body");
            // RFC 2046 5.1.4: retain the exact RTF and expose its complete
            // encapsulated HTML as a standard alternative. Outlook's MIME
            // importer treats a lone application/rtf body as attachments.
            // This is de-encapsulation, never a preview/text approximation.
            if (!error && is_html_rtf(p.text)) {
                bool private_glyphs = false;
                auto html = original_rtf_html(p.text, cp, cancel, &private_glyphs, true);
                if (html.ok() && !private_glyphs && html.value().size() <= kExportTextBytes) {
                    auto normalized = eml_html::utf8_declarations(lines(html.value()));
                    if (normalized.ok()) {
                        alternatives.push_back(std::move(p));
                        Part standard;
                        standard.mime = "text/html; charset=utf-8";
                        standard.text = normalized.take();
                        alternatives.push_back(std::move(standard));
                    }
                }
            } else if (!error) {
                auto plain = rtf_plain_alternative(p.text, cp, cancel);
                if (plain.ok() && plain.value().size() <= kExportTextBytes) {
                    Part standard;
                    standard.mime = "text/plain; charset=utf-8";
                    standard.text = plain.take();
                    alternatives.push_back(std::move(standard));
                    alternatives.push_back(std::move(p));
                }
            }
            if (alternatives.empty() && !error && !is_html_rtf(p.text) &&
                lower(heading(m.values, 0x001a)) == "ipm.note") {
                // A complex native RTF remains opaque to our text extractor.
                // Keep its standard RTF bytes and a body-only TNEF alternative
                // for Outlook; never approximate it with preview text.
                alternatives.push_back(std::move(p));
                Part native;
                native.mime = "application/ms-tnef";
                native.text =
                    rtf_body_tnef({reinterpret_cast<const char*>(data.data()), data.size()}, cp);
                alternatives.push_back(std::move(native));
            }
            if (alternatives.empty())
                return p;
        } else {
            fail("eml_export.body_missing");
            return {};
        }
    }
    if (alternatives.size() == 1)
        return std::move(alternatives[0]);
    Part result;
    result.mime = "multipart/alternative";
    result.children = std::move(alternatives);
    return result;
}
} // namespace openmailstudio::msg::eml_detail
