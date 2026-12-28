#include "browse_impl.h"

namespace openmailstudio::msg {
Result<search_decode::Packet>
BrowseSession::Impl::acquire_body(uint32_t nid, size_t cap, BrowseCancel cancel, bool diagnose) {
    std::optional<ltp::PcRecord> plain, html, rtf, message_class;
    bool body_tag = false, has_attachments = false, has_transport_headers = false;
    uint32_t internet_cp = 0, message_cp = 0;
    search_decode::Packet packet;
    auto status = properties(
        nid,
        [diagnose](const auto& r) {
            return r.prop_id == 0x3fde || r.prop_id == 0x3ffd || r.prop_id == 0x001a ||
                   (diagnose && (r.prop_id == 0x0e07 || r.prop_id == 0x007d)) ||
                   r.prop_id == 0x1000 || r.prop_id == 0x1013 || r.prop_id == 0x1009;
        },
        [&](const auto& r, ltp::ValueSource&) -> Status {
            body_tag |= r.prop_id == 0x1000 || r.prop_id == 0x1013 || r.prop_id == 0x1009;
            if (r.prop_id == 0x001a && (r.prop_type == 0x001e || r.prop_type == 0x001f))
                message_class = r;
            else if (r.prop_id == 0x0e07 && r.prop_type == 3)
                has_attachments = (r.value_hnid & 0x10) != 0;
            else if (r.prop_id == 0x007d)
                has_transport_headers = !r.value_absent;
            else if (r.prop_id == 0x3fde || r.prop_id == 0x3ffd) {
                if (r.prop_type != 3)
                    return failure("body.codepage_property");
                (r.prop_id == 0x3fde ? internet_cp : message_cp) = r.value_hnid;
            } else if (r.prop_id == 0x1000 && (r.prop_type == 0x001e || r.prop_type == 0x001f))
                plain = r;
            else if (r.prop_id == 0x1013 &&
                     (r.prop_type == 0x0102 || r.prop_type == 0x001e || r.prop_type == 0x001f))
                html = r;
            else if (r.prop_id == 0x1009 && r.prop_type == 0x0102)
                rtf = r;
            return {};
        },
        cancel,
        [&](ltp::ValueSource& values) -> Status {
            const auto& chosen = plain ? plain : html ? html : rtf;
            if (!chosen) {
                if (body_tag)
                    return util::make_error(ErrorKind::kUnsupported, "body.property_type", 0, nid);
                // Only read the class value when no canonical body tag exists.
                // A contact or distribution list may have no notes; that's a complete
                // negative for its body. A mail with no body remains indeterminate.
                std::string kind = "unknown";
                if (message_class) {
                    auto raw = read_value(*message_class, values, 0, 512, cancel);
                    if (!raw.ok())
                        return raw.error();
                    if (!raw.value().more) {
                        auto name = text_value(raw.value().bytes, message_class->prop_type, false);
                        if (name.ok()) {
                            auto s = name.take();
                            for (char& ch : s)
                                if (ch >= 'A' && ch <= 'Z')
                                    ch += 'a' - 'A';
                            kind = s == "ipm.contact"    ? "contact"
                                   : s == "ipm.distlist" ? "distribution_list"
                                   : s == "ipm.note"     ? "note"
                                                         : "other";
                        }
                    }
                }
                if (diagnose) {
                    search_finding("search.absent.class." + kind);
                    if (kind == "note" && has_attachments)
                        search_finding("search.absent.note_has_attach_flag");
                    if (kind == "note" && has_transport_headers)
                        search_finding("search.absent.note_transport_headers");
                }
                if (kind == "contact" || kind == "distribution_list") {
                    return {};
                }
                return util::make_error(ErrorKind::kUnsupported, "body.not_cached", 0, nid);
            }
            auto collect = [&](const ltp::PcRecord& r) {
                auto& part = packet.parts.emplace_back();
                part.kind = r.prop_id == 0x1000   ? BodyKind::plain
                            : r.prop_id == 0x1013 ? BodyKind::html
                                                  : BodyKind::rtf;
                part.cp = r.prop_id == 0x1013 && internet_cp ? internet_cp : message_cp;
                part.unicode = r.prop_type == 0x001f;
                ++metrics.body_reads;
                auto bytes = read_value(r, values, 0, cap, cancel);
                if (!bytes.ok()) {
                    part.error = bytes.error();
                    return;
                }
                auto data = bytes.take();
                part.more = data.more;
                part.bytes = std::move(data.bytes);
            };
            collect(*chosen);
            if (diagnose && plain && (html || rtf) && !canceled(cancel))
                collect(html ? *html : *rtf);
            if (canceled(cancel))
                return failure("browse.canceled");
            // Preserve the precise source error in preference to a secondary validation
            // finding.
            if (packet.parts.size() == 1 && packet.parts.front().error)
                return *packet.parts.front().error;
            return {};
        });
    if (!status.ok())
        return status.error();
    return packet;
}

Result<BodyText> BrowseSession::Impl::read_body(uint32_t nid, size_t cap, BrowseCancel cancel,
                                                bool diagnose, bool contact) {
    auto packet = acquire_body(nid, cap, cancel, diagnose);
    if (!packet.ok())
        return packet.error();
    if (!diagnose && !packet.value().parts.empty()) {
        const auto& part = packet.value().parts.front();
        if (contact && part.kind == BodyKind::rtf && !part.error)
            return extract_body_text(part.kind, {part.bytes.data(), part.bytes.size()}, part.cp,
                                     part.more, cancel, false, true);
        if (part.kind == BodyKind::plain && !part.more && !part.error) {
            auto s = decode_source_string(part.bytes, 0x1000, part.unicode ? 0x001f : 0x001e,
                                          part.cp, cap);
            if (!s.ok())
                return s.error();
            BodyText body;
            body.kind = "plain";
            body.text = s.take();
            return body;
        }
    }
    SearchTimer timer(diagnose ? &metrics.search_decode_us : nullptr);
    return packet.value().decode(diagnose, cancel);
}

Result<const BodyText*> BrowseSession::Impl::search_text(uint32_t nid, BrowseCancel cancel,
                                                         BodyText& scratch) {
    if (auto it = body_cache.find(nid); it != body_cache.end()) {
        ++metrics.body_cache_hits;
        return &it->second;
    }
    SearchTimer timer(&metrics.search_body_us);
    auto decoded = read_body(nid, kBodyInputBytes, cancel, true);
    if (!decoded.ok())
        return decoded.error();
    scratch = decoded.take();
    return &keep_text(nid, scratch);
}

const BodyText& BrowseSession::Impl::keep_text(uint32_t nid, BodyText& scratch) {
    const auto room = std::min<uint64_t>(256 * 1024, 48u * 1024 * 1024 - metrics.body_cache_bytes);
    if (scratch.text.size() + scratch.possible.size() + sizeof(BodyText) + 128 > room)
        return scratch;
    // Parsers grow strings geometrically. Cache the projections themselves,
    // not large unused tails that would evict later messages from the budget.
    for (auto* s : {&scratch.text, &scratch.possible})
        if (s->capacity() - s->size() > 64)
            s->shrink_to_fit();
    const size_t charge = sizeof(BodyText) + 128 + scratch.text.capacity() +
                          scratch.possible.capacity() + scratch.kind.capacity();
    // No disk index. Keep both projections and their coverage flags, never a cached
    // negative for a parse error. Leave room for short messages when a huge one arrives.
    if ((!scratch.text.empty() || !scratch.possible.empty()) && charge <= 256 * 1024 &&
        charge <= 48u * 1024 * 1024 - metrics.body_cache_bytes) {
        auto it = body_cache.emplace(nid, std::move(scratch)).first;
        metrics.body_cache_bytes += charge;
        return it->second;
    }
    return scratch;
}

Result<BodyText> BrowseSession::body(uint32_t nid, size_t input_limit, BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    if (!input_limit || input_limit > kBodyInputBytes)
        return failure("body.input_limit", input_limit);
    const auto type = ltp::nid_type(nid);
    if (type != ltp::kNidTypeNormalMessage && type != ltp::kNidTypeAssocMessage)
        return failure("browse.not_message", nid);
    return impl_->read_body(nid, input_limit, std::move(cancel));
}
Result<MailDocument> BrowseSession::document(uint32_t nid, size_t input_limit, BrowseCancel cancel,
                                             bool allow_plain) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    if (!input_limit || input_limit > kBodyInputBytes)
        return failure("preview.document_limit", input_limit);
    auto type = ltp::nid_type(nid);
    if (type != ltp::kNidTypeNormalMessage && type != ltp::kNidTypeAssocMessage)
        return failure("browse.not_message", nid);
    return impl_->read_document(nid, input_limit, std::move(cancel), allow_plain);
}
Result<MailDocument> BrowseSession::Impl::read_document(uint32_t nid, size_t input_limit,
                                                        BrowseCancel cancel, bool allow_plain) {
    uint32_t internet_cp = 0, message_cp = 0;
    std::map<uint16_t, uint16_t> forms;
    auto metadata = properties(
        nid,
        [&](const ltp::PcRecord& r) {
            if (!r.value_absent && (r.prop_id == 0x1013 || r.prop_id == 0x1009 ||
                                    (allow_plain && r.prop_id == 0x1000)))
                forms[r.prop_id] = r.prop_type;
            return r.prop_id == 0x3fde || r.prop_id == 0x3ffd;
        },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            auto raw = read_value(r, values, 0, 4, cancel);
            if (!raw.ok())
                return raw.error();
            if (r.prop_type != 3 || raw.value().bytes.size() != 4)
                return failure("body.codepage_property");
            auto cp = util::ByteView(raw.value().bytes.data(), 4).u32(0).value();
            (r.prop_id == 0x3fde ? internet_cp : message_cp) = cp;
            return {};
        },
        cancel);
    if (!metadata.ok())
        return metadata.error();
    // Formatted reading prefers original HTML even when a plain-text alternative exists.
    // These canonical body tags reuse the references for read_body; original values stay intact.
    auto property = forms.count(0x1013)   ? uint16_t(0x1013)
                    : forms.count(0x1009) ? uint16_t(0x1009)
                                          : uint16_t(0x1000);
    if (!forms.count(property))
        return util::make_error(ErrorKind::kUnsupported, "preview.no_rich_body", 0);
    MailDocument document;
    document.kind = property == 0x1013 ? "html" : property == 0x1009 ? "rtf" : "plain";
    auto read = properties(
        nid, [&](const ltp::PcRecord& r) { return r.prop_id == property; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            ++metrics.body_reads;
            auto raw = read_value(r, values, 0, input_limit, cancel);
            if (!raw.ok())
                return raw.error();
            if (raw.value().more)
                return failure("preview.document_limit", input_limit);
            const auto& bytes = raw.value().bytes;
            util::ByteView view(bytes.data(), bytes.size());
            if (property == 0x1009) {
                if (r.prop_type != 0x0102)
                    return failure("body.type");
                auto unpacked = decompress_rtf(view, cancel);
                if (!unpacked.ok())
                    return unpacked.error();
                document.bytes = unpacked.take();
                // Like EML's RTF alternative, use the message codepage; InternetCodepage
                // is for binary HTML. RTF's own font/encoding controls still take precedence.
                document.codepage = message_cp;
            } else {
                auto decode = [&]() -> Result<std::string> {
                    if (property != 0x1013 || r.prop_type != 0x0102)
                        return decode_source_string(bytes, property, r.prop_type, message_cp,
                                                    input_limit);
                    std::span<const uint8_t> payload(bytes);
                    uint32_t cp = internet_cp ? internet_cp : message_cp;
                    consume_html_bom(payload, cp);
                    // Match the EML writer, including strict UTF-8 when both stored
                    // codepages and the BOM are absent. An in-band declaration is
                    // only a recovery route after the source decoder rejects the bytes.
                    auto decoded = decode_source_bytes(payload, cp);
                    if (decoded.ok() || cp)
                        return decoded;
                    auto recovered = decode_html_source(view);
                    document.html_encoding_fallback = recovered.ok();
                    return recovered;
                };
                auto decoded = decode();
                if (!decoded.ok())
                    return decoded.error();
                document.bytes.assign(decoded.value().begin(), decoded.value().end());
            }
            if (document.bytes.size() > input_limit)
                return failure("preview.document_limit", document.bytes.size());
            return {};
        },
        cancel);
    if (!read.ok())
        return read.error();
    return document;
}
} // namespace openmailstudio::msg
