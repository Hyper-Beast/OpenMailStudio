#include "eml_builder.h"
#include "openmailstudio/util/sha256.h"

#include "attachment_metadata.h"
#include "eml_html_cid.h"
#include "eml_object_tnef.h"
#include "eml_signed.h"
#include "rtf_html.h"
#include "source_text.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg::eml_detail {
Part Build::message(const SubsetMessage& m, unsigned depth) {
    if (archive_item) {
        Part root, description, object;
        // The TNEF encoder consumes the whole subtree in one pass.
        if (!payload_budget.add_message(m, depth)) {
            fail("eml_export.content_limit");
            return root;
        }
        root.mime = "multipart/mixed";
        description.mime = "text/plain; charset=utf-8";
        if (auto plain = find(m.values, 0x1000); plain && !plain->absent)
            description.text = lines(text(m.values, 0x1000, kExportTextBytes));
        else if (auto html = find(m.values, 0x1013); html && !html->absent)
            description = body(m); // Outlook reads the MIME body before opening the TNEF object.
        object.mime = "application/ms-tnef";
        object.name = "winmail.dat";
        auto encoded = eml_object::Encoder(cancel).encode(m);
        if (!encoded.ok()) {
            error = encoded.error();
            return root;
        }
        object.text = encoded.take();
        root.children.push_back(std::move(description));
        // The Office MIME importer can omit by-value files when opening
        // its own TNEF appointments. Also expose the original bytes as
        // ordinary MIME attachments for readers that do not open TNEF.
        for (const auto& a : m.attachments) {
            if (number(a.values, 0x3705, 3, 4) != 1)
                continue;
            auto payload = find(a.values, 0x3701);
            if (!binary_attachment_read(a, payload) || payload->tag != 0x37010102) {
                fail("eml_export.attachment_missing");
                return root;
            }
            Part file;
            file.payload = payload;
            file.name = attachment_name(a);
            if (file.name.empty()) {
                fail("eml_export.attachment_name");
                return root;
            }
            file.mime = attachment_heading(a, 0x370e);
            auto slash = file.mime.find('/');
            if (file.mime.empty())
                file.mime = "application/octet-stream";
            else if (slash == file.mime.npos || !mime_token(file.mime.substr(0, slash)) ||
                     !mime_token(file.mime.substr(slash + 1)) ||
                     lower(file.mime).starts_with("message/") ||
                     lower(file.mime).starts_with("multipart/")) {
                fail("eml_export.attachment_mime");
                return root;
            }
            root.children.push_back(std::move(file));
        }
        root.children.push_back(std::move(object));
        return root;
    }
    if (signed_message) {
        Part signed_part;
        if (m.attachments.size() != 1) {
            fail("eml_export.signed_mime");
            return signed_part;
        }
        const auto& a = m.attachments.front();
        auto payload = find(a.values, 0x3701);
        if (!a.pc_read || !a.payload_read || !payload || !payload->readable || payload->absent ||
            payload->prop_type != 0x102 || number(a.values, 0x3705, 3, 4) != 1 ||
            lower(heading(a.values, 0x370e)) != "multipart/signed") {
            fail("eml_export.signed_mime");
            return signed_part;
        }
        if (!payload_budget.add(payload->byte_count())) {
            fail("eml_export.value_limit");
            return signed_part;
        }
        auto inspected = eml_signed::inspect(*payload, cancel);
        if (!inspected.ok())
            error = inspected.error();
        else {
            signed_part.mime = inspected.value().content_type;
            signed_part.payload_offset = inspected.value().body_offset;
            signed_part.payload = payload;
            signed_part.signed_entity = true;
        }
        return signed_part;
    }
    if (protected_message && !find(m.values, 0x1000) && !find(m.values, 0x1013) &&
        !find(m.values, 0x1009)) {
        // MS-OXORMMS 3.1.4.1.2/2.2.4.5: retain the original protected
        // wrapper's encoded first attachment. No synthetic plaintext body.
        Part wrapper;
        wrapper.mime = "multipart/mixed";
        if (m.attachments.size() != 1) {
            fail("eml_export.protected_container");
            return wrapper;
        }
        const auto& a = m.attachments.front();
        auto payload = find(a.values, 0x3701);
        auto mime = heading(a.values, 0x370e), name = heading(a.values, 0x3707);
        if (!a.pc_read || !a.payload_read || a.object_form || a.embedded_read ||
            number(a.values, 0x3705, 3, 4) != 1 || !payload || !payload->readable ||
            payload->absent || payload->prop_type != 0x102 || payload->byte_count() <= 8 ||
            lower(mime) != "application/x-microsoft-rpmsg-message" ||
            lower(name) != "message.rpmsg" || !heading(a.values, 0x3713).empty()) {
            fail("eml_export.protected_container");
            return wrapper;
        }
        if (!payload_budget.add(payload->byte_count())) {
            fail("eml_export.value_limit");
            return wrapper;
        }
        constexpr std::array<uint8_t, 8> signature{0x76, 0xe8, 4, 0x60, 0xc4, 0x11, 0xe3, 0x86};
        std::array<uint8_t, 8> prefix{};
        if (payload->source) {
            auto read = payload->source->read_at(0, prefix.data(), prefix.size());
            if (!read.ok()) {
                error = read.error();
                return wrapper;
            }
        } else
            std::copy_n(payload->bytes.data(), prefix.size(), prefix.data());
        if (prefix != signature) {
            fail("eml_export.protected_container");
            return wrapper;
        }
        Part attachment;
        attachment.mime = mime;
        attachment.name = name;
        attachment.payload = payload;
        attachment.cid = heading(a.values, 0x3712);
        if (!attachment.cid.empty() && !address(attachment.cid)) {
            attachment.original_cid = attachment.cid;
            attachment.cid = "openmailstudio-1@cid.invalid";
        }
        wrapper.children.push_back(std::move(attachment));
        return wrapper;
    }
    Part main = body(m);
    if (error)
        return main;
    if (m.attachments.size() > 1024)
        fail("eml_export.attachment_limit");
    std::vector<Part> files, inline_files;
    std::map<std::string, std::string> cids;
    std::set<std::string> reserved_cids;
    std::map<std::string, size_t> cid_counts;
    for (const auto& a : m.attachments) {
        auto cid = heading(a.values, 0x3712);
        if (!cid.empty()) {
            reserved_cids.insert(cid);
            ++cid_counts[cid];
        }
    }
    unsigned cid_token = 0;
    auto finish_attachment = [&](Part p, const SubsetAttachment& a) {
        p.cid = heading(a.values, 0x3712);
        p.location = heading(a.values, 0x3713);
        // RFC 3987 3.1 maps non-ASCII IRI octets to a URI; RFC 2557 4
        // permits a relative Content-Location. Retain the original as provenance.
        std::string uri;
        constexpr char hex[] = "0123456789ABCDEF";
        for (unsigned char c : p.location) {
            if (c <= 32 || c >= 127 ||
                std::string_view("\"<>\\^`{|}").find(c) != std::string_view::npos) {
                uri += '%';
                uri += hex[c >> 4];
                uri += hex[c & 15];
            } else
                uri += char(c);
        }
        if (uri != p.location)
            p.original_location = p.location;
        p.location = std::move(uri);
        if (p.location.size() > 900)
            fail("eml_export.content_location");
        if (!p.cid.empty()) {
            if (p.cid.size() > kExportHeaderBytes) {
                fail("eml_export.cid");
                return false;
            }
            auto original = p.cid;
            if (!address(p.cid) || cid_counts[original] > 1) {
                do {
                    p.cid = "openmailstudio-" + std::to_string(++cid_token) + "@cid.invalid";
                } while (reserved_cids.count(p.cid));
                reserved_cids.insert(p.cid);
                p.original_cid = original;
            }
            // Preserve duplicates individually; reject ambiguous IDs only if referenced.
            cids.emplace(original, cid_counts[original] > 1 ? std::string{} : p.cid);
            inline_files.push_back(std::move(p));
        } else
            files.push_back(std::move(p));
        return !error;
    };
    for (const auto& a : m.attachments) {
        if (number(a.values, 0x3705, 3, 4) == 6) {
            if (!a.pc_read || !a.object_form || !a.object_data_read || !a.payload_read ||
                a.embedded_read) {
                fail("eml_export.attachment_missing");
                break;
            }
            if (!payload_budget.add(object_payload_size(a))) {
                fail("eml_export.content_limit");
                break;
            }
            Part p;
            p.mime = "application/octet-stream";
            p.object_payload = &a;
            p.name = attachment_name(a);
            if (p.name.empty())
                p.name = "object.ole";
            if (!finish_attachment(std::move(p), a))
                break;
            notices.insert("eml_export.ole_attachment");
            continue;
        }
        if (number(a.values, 0x3705, 0x0003, 4) == 5) {
            if (depth >= kExportEmbeddedDepth) {
                fail("eml_export.content_limit");
                break;
            }
            if (!a.pc_read || !a.embedded_read || !a.embedded.pc_read ||
                !a.embedded.subnodes_complete) {
                fail("eml_export.embedded_missing");
                break;
            }
            Part p;
            p.mime = "message/rfc822";
            p.name = attachment_name(a);
            if (p.name.empty())
                p.name = "message.eml";
            else if (!lower(p.name).ends_with(".eml"))
                // Method 5 becomes RFC 822 here, even if its source name ends in .msg.
                p.name += ".eml";
            Build child(payload_budget);
            child.cancel = cancel;
            child.resolved_addresses = resolved_addresses;
            child.encapsulated = true;
            p.message_headers = child.headers(a.embedded);
            if (!child.error)
                p.children.push_back(child.message(a.embedded, depth + 1));
            if (child.error) {
                error = child.error;
                break;
            }
            for (const auto& notice : child.notices) {
                notices.insert(notice);
                p.message_headers += "X-OPENMAILSTUDIO-Export-Notice: " + notice + "\r\n";
            }
            if (!finish_attachment(std::move(p), a))
                break;
            continue;
        }
        if (number(a.values, 0x3705, 0x0003, 4) != 1 || a.object_form || a.embedded_read ||
            a.object_data_read) {
            fail("eml_export.attachment_method");
            break;
        }
        auto v = find(a.values, 0x3701);
        if (!binary_attachment_read(a, v)) {
            fail("eml_export.attachment_missing");
            break;
        }
        if (!payload_budget.add(v->byte_count())) {
            fail("eml_export.content_limit");
            break;
        }
        Part p;
        p.payload = v;
        p.name = attachment_name(a);
        if (p.name.empty()) {
            fail("eml_export.attachment_name");
            break;
        }
        p.mime = attachment_heading(a, 0x370e);
        auto slash = p.mime.find('/');
        if (p.mime.empty())
            p.mime = "application/octet-stream";
        else if (lower(p.mime) == "message/rfc822") {
            p.mime = "message/rfc822";
            auto rc = wire_message(*v, cancel, nullptr);
            if (!rc.ok()) {
                error = rc.error();
                break;
            }
        } else if (slash == p.mime.npos || !mime_token(p.mime.substr(0, slash)) ||
                   !mime_token(p.mime.substr(slash + 1)) ||
                   lower(p.mime).starts_with("multipart/") ||
                   lower(p.mime).starts_with("message/")) {
            fail("eml_export.attachment_mime");
            break;
        }
        if (!finish_attachment(std::move(p), a))
            break;
    }
    if (error)
        return main;
    Part* html = &main;
    if (main.mime == "multipart/alternative")
        html = &main.children.back();
    std::set<std::string> referenced;
    if (html->mime.starts_with("text/html")) {
        std::set<std::string> missing;
        auto linked = eml_html::cid_links(html->text, cids, &missing, &referenced);
        if (!linked.ok())
            error = linked.error();
        else
            html->text = linked.take();
        if (!missing.empty())
            notices.insert("eml_export.source_resource_missing");
    }
    // A Content-ID alone does not make a file a body resource. Follow actual
    // HTML references; retain ordinary CID-bearing files in multipart/mixed.
    auto source_cid = [](const Part& p) -> const std::string& {
        return p.original_cid.empty() ? p.cid : p.original_cid;
    };
    auto family = [](const std::string& id) -> std::string_view {
        auto at = id.find_last_not_of("0123456789");
        return at != id.npos && at >= 3 && id.size() - at - 1 >= 3
                   ? std::string_view(id).substr(0, at + 1)
                   : std::string_view{};
    };
    std::map<size_t, std::vector<uint8_t>> raster;
    size_t comparison_budget = 2 * 1024 * 1024;
    for (auto& p : inline_files) {
        if (!p.payload || p.payload->byte_count() < 8 || p.mime != "application/octet-stream")
            continue;
        std::array<uint8_t, 8> prefix{};
        if (p.payload->source) {
            auto read = p.payload->source->read_at(0, prefix.data(), prefix.size());
            if (!read.ok()) {
                error = read.error();
                return main;
            }
        } else
            std::copy_n(p.payload->bytes.data(), prefix.size(), prefix.data());
        // PNG registered signature; the payload itself is copied unchanged.
        if (prefix == std::array<uint8_t, 8>{137, 80, 78, 71, 13, 10, 26, 10}) {
            p.original_mime = p.mime;
            p.mime = "image/png";
        }
    }
    auto bytes_for = [&](size_t i) -> const std::vector<uint8_t>& {
        auto [it, fresh] = raster.try_emplace(i);
        const auto* value = inline_files[i].payload;
        if (fresh && value && value->byte_count() <= 256 * 1024 &&
            value->byte_count() <= comparison_budget) {
            comparison_budget -= size_t(value->byte_count());
            it->second = load(*value, 256 * 1024);
        }
        return it->second;
    };
    std::set<size_t> aliases;
    for (size_t i = 0; i < inline_files.size(); ++i) {
        const auto& p = inline_files[i];
        if (referenced.contains(source_cid(p)) || p.mime != "image/png" || !p.payload ||
            !p.location.empty())
            continue;
        auto group = family(source_cid(p));
        if (group.empty())
            continue;
        for (size_t j = 0; j < inline_files.size(); ++j) {
            auto& target = inline_files[j];
            if (!referenced.contains(source_cid(target)) || target.mime != "image/png" ||
                !target.location.empty() || !target.payload ||
                group != family(source_cid(target)) ||
                p.payload->byte_count() != target.payload->byte_count())
                continue;
            if (cancel && cancel()) {
                fail("browse.canceled");
                return main;
            }
            const auto& a = bytes_for(i);
            const auto& b = bytes_for(j);
            if (!a.empty() && a == b) {
                target.aliases.push_back(
                    "{\"name\":" + json_string(p.name) + ",\"cid\":" + json_string(source_cid(p)) +
                    ",\"exported_cid\":" + json_string(p.cid) + ",\"content_type\":" +
                    json_string(p.original_mime.empty() ? p.mime : p.original_mime) +
                    ",\"content_location\":" +
                    json_string(p.original_location.empty() ? p.location : p.original_location) +
                    "}");
                aliases.insert(i);
                break;
            }
        }
    }
    std::vector<Part> resources;
    for (size_t i = 0; i < inline_files.size(); ++i) {
        if (aliases.contains(i))
            continue;
        auto& p = inline_files[i];
        if (referenced.contains(source_cid(p)))
            resources.push_back(std::move(p));
        else
            files.push_back(std::move(p));
    }
    inline_files = std::move(resources);
    if (error)
        return main;
    if (!inline_files.empty()) {
        // CID context applies to HTML, not the independent plain alternative.
        auto related = [&](Part html) {
            Part result;
            result.mime = "multipart/related";
            result.children.push_back(std::move(html));
            for (auto& p : inline_files) {
                p.related = true;
                result.children.push_back(std::move(p));
            }
            return result;
        };
        if (main.mime == "multipart/alternative")
            main.children.back() = related(std::move(main.children.back()));
        else if (main.mime.starts_with("text/html"))
            main = related(std::move(main));
        else {
            // Content-ID can also identify an ordinary attachment (RFC 2045 7).
            // Without an HTML root, preserve it in mixed rather than inventing a
            // related root or refusing the otherwise complete plain-text message.
            for (auto& p : inline_files)
                files.push_back(std::move(p));
        }
    }
    if (meeting_request || meeting_cancel) {
        auto invitation = calendar(m);
        if (error)
            return main;
        // RFC 6047 2.4: the executable calendar follows its human-readable
        // alternatives; related images remain scoped to the HTML alternative.
        if (main.mime == "multipart/alternative")
            main.children.push_back(std::move(invitation));
        else {
            Part alternative;
            alternative.mime = "multipart/alternative";
            alternative.children.push_back(std::move(main));
            alternative.children.push_back(std::move(invitation));
            main = std::move(alternative);
        }
    }
    if (delivery_report) {
        // RFC 3462/3464; MS-OXCMAIL 2.1.3.6.1 and 2.2.3.7.1.3.
        // The original message remains the optional third part.
        Part report, status;
        report.mime = "multipart/report; report-type=delivery-status";
        status.mime = "message/delivery-status";
        auto append_mta = [&](std::string_view field, const std::string& value) {
            const std::string_view prefix = value.find(';') == value.npos ? "dns; " : "";
            if (value.empty() || field.size() + prefix.size() + value.size() > 998 ||
                !clean(value) ||
                std::any_of(value.begin(), value.end(), [](unsigned char c) { return c >= 127; })) {
                fail("eml_export.delivery_report");
                return;
            }
            status.text.append(field).append(prefix).append(value).append("\r\n");
        };
        append_mta("Reporting-MTA: ", heading(m.values, 0x6820));
        if (m.recipients.empty())
            fail("eml_export.delivery_report");
        for (const auto& recipient : m.recipients) {
            auto addr = heading(recipient.values, 0x39fe);
            if (addr.empty() && lower(heading(recipient.values, 0x3002)) == "smtp")
                addr = heading(recipient.values, 0x3003);
            auto code = number(recipient.values, 0xc20, 3, 4);
            if (!address(addr) || code < 500 || code > 599)
                fail("eml_export.delivery_report");
            status.text += "\r\nFinal-Recipient: rfc822; " + addr +
                           "\r\nAction: failed\r\nStatus: " + std::to_string(code / 100) + "." +
                           std::to_string(code / 10 % 10) + "." + std::to_string(code % 10) +
                           "\r\n";
            for (auto [tag, field] : {std::pair{uint16_t(0xc1b), "X-OPENMAILSTUDIO-Supplementary-Info"},
                                      {uint16_t(0x1001), "X-OPENMAILSTUDIO-Report-Text"},
                                      {uint16_t(0x3001), "X-OPENMAILSTUDIO-Display-Name"}}) {
                auto original = text(recipient.values, tag);
                // Multiline diagnostic text is source metadata, not header framing.
                if (!original.empty())
                    status.text +=
                        std::string(field) + ": " + words(json_string(original)) + "\r\n";
            }
            auto remote = heading(recipient.values, 0xc21);
            if (!remote.empty())
                append_mta("Remote-MTA: ", remote);
            for (uint16_t tag : std::array<uint16_t, 2>{0x0c04, 0x0c05}) {
                if (auto v = find(recipient.values, tag); v && !v->absent)
                    status.text += std::string(tag == 0x0c04 ? "X-OPENMAILSTUDIO-NDR-Reason: "
                                                             : "X-OPENMAILSTUDIO-NDR-Diagnostic: ") +
                                   std::to_string(int32_t(number(recipient.values, tag, 3, 4))) +
                                   "\r\n";
            }
            if (status.text.size() > 1024 * 1024)
                fail("eml_export.header_limit");
        }
        if (files.size() > 1 || (!files.empty() && files.front().mime != "message/rfc822"))
            fail("eml_export.delivery_report");
        report.children.push_back(std::move(main));
        report.children.push_back(std::move(status));
        for (auto& file : files)
            report.children.push_back(std::move(file));
        return report;
    }
    if (!files.empty()) {
        Part result;
        result.mime = "multipart/mixed";
        result.children.push_back(std::move(main));
        for (auto& p : files)
            result.children.push_back(std::move(p));
        main = std::move(result);
    }
    return main;
}
} // namespace openmailstudio::msg::eml_detail
