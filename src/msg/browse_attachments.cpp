#include "browse_impl.h"
#include "attachment_bytes.h"
#include "attachment_metadata.h"
#include "attachment_rows.h"

namespace openmailstudio::msg {
Status BrowseSession::Impl::classify_images(uint32_t message, BrowseItem& item,
                                            std::vector<CidPart>& parts, BrowseCancel cancel) {
    if (auto hit = inline_cache.find(message); hit != inline_cache.end()) {
        for (auto& a : item.attachments)
            a.hidden |= hit->second.contains(a.nid);
        return {};
    }
    auto doc = read_document(message, kBodyInputBytes, cancel);
    if (!doc.ok())
        return canceled(cancel) ? Status(failure("browse.canceled")) : Status{};
    auto raster = [&](size_t i, size_t cap) {
        std::vector<uint8_t> result;
        auto st = properties(
            parts[i].ref,
            [](const auto& r) { return r.prop_id == 0x3701 && r.prop_type == 0x0102; },
            [&](const auto& r, ltp::ValueSource& v) -> Status {
                ++metrics.attachment_payload_reads;
                auto bytes = read_value(r, v, 0, cap, cancel);
                if (bytes.ok() && !bytes.value().more)
                    result = bytes.take().bytes;
                return {};
            },
            cancel);
        if (!st.ok())
            result.clear();
        return result;
    };
    auto hidden = inline_image_ids(doc.value(), item, parts, cancel, raster);
    if (canceled(cancel))
        return failure("browse.canceled");
    if (!hidden)
        return {};
    if (inline_cache.size() < 4096)
        inline_cache.emplace(message, *hidden);
    for (auto& a : item.attachments)
        a.hidden |= hidden->contains(a.nid);
    return {};
}

// MS-PST 2.4.6. Only the object descriptor and the child's subject metadata
// are needed to recover a lossy display name. Never resolve a binary payload.
std::string BrowseSession::Impl::embedded_title(const ltp::SubnodeRef& entry, Blocks& blocks,
                                                BrowseCancel cancel) {
    uint32_t object = 0;
    auto descriptor = properties(
        {entry.nid, entry.bid_data, entry.bid_sub, 0},
        [](const ltp::PcRecord& r) { return r.prop_id == 0x3701 && r.prop_type == 0x000d; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            auto v = read_value(r, values, 0, 8, cancel);
            if (v.ok() && !v.value().more && v.value().bytes.size() == 8)
                object = util::ByteView(v.value().bytes.data(), 8).u32(0).value();
            return {};
        },
        cancel);
    if (!descriptor.ok() || ltp::nid_type(object) != ltp::kNidTypeNormalMessage)
        return {};
    ltp::SubnodeStats stats;
    ndb::FailureLog failures(8);
    auto child = ltp::find_subnode(entry.bid_sub, object, blocks, stats, failures);
    if (!child.ok())
        return {};
    uint32_t cp = 0;
    uint16_t type = 0;
    BrowseResource title;
    auto read = properties(
        {object, child.value().bid_data, child.value().bid_sub, 0},
        [&](const ltp::PcRecord& r) {
            if (r.prop_id == 0x3ffd && r.prop_type == 3)
                cp = r.value_hnid;
            return r.prop_id == 0x0037 && !r.value_absent &&
                   (r.prop_type == 0x001f || r.prop_type == 0x001e);
        },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            auto v = read_value(r, values, 0, kBrowseHeaderBytes, cancel);
            if (!v.ok())
                return v.error();
            title = v.take();
            type = r.prop_type;
            return {};
        },
        cancel);
    if (!read.ok() || !type || title.more)
        return {};
    auto text = decode_source_string(title.bytes, 0x0037, type, cp, kBrowseHeaderBytes);
    return text.ok() ? text.take() : std::string{};
}

Status BrowseSession::Impl::attachment_metadata(const ltp::NodeRef& ref, BrowseItem& item,
                                                BrowseCancel cancel, bool visibility_only,
                                                uint32_t message_cp, bool center) {
    if (!ref.bid_sub) {
        if (item.attachment)
            item.attachments_state = "unavailable";
        return {};
    }
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Blocks blocks(*this, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto entries = ltp::walk_subnode_entries(ref.bid_sub, blocks, stats, failures);
    if (canceled(cancel))
        return failure("browse.canceled");
    if (!entries.ok()) {
        item.attachments_state = "unavailable";
        return {};
    }
    if (stats.stopped_early || !failures.failures().empty())
        item.attachments_state = "unavailable";
    std::vector<CidPart> parts;
    const ltp::SubnodeRef* table = nullptr;
    size_t tables = 0;
    std::set<uint32_t> objects;
    for (const auto& entry : entries.value()) {
        const auto id = static_cast<uint32_t>(ltp::subnode_nid_key(entry.nid));
        if (ltp::nid_type(id) == ltp::kNidTypeAttachmentTable) {
            table = &entry;
            ++tables;
        } else if (ltp::nid_type(id) == ltp::kNidTypeAttachment &&
                   objects.size() <= viewer_limits::attachments && !objects.insert(id).second) {
            item.attachments_state = "unavailable";
            return {};
        }
    }
    if (tables > 1)
        item.attachments_state = "unavailable";
    AttachmentRows rows;
    bool tried_rows = false;
    auto load_rows = [&] {
        if (tried_rows || !table || item.attachments_state != "ok" ||
            objects.size() > viewer_limits::attachments)
            return;
        tried_rows = true;
        auto result = read_attachment_rows(
            *table, index.profile, blocks, failures, cancel,
            [&](const ltp::PcRecord& field, ltp::ValueSource& cells) {
                return read_value(field, cells, 0, kBrowseHeaderBytes + 2, cancel);
            });
        if (result.ok()) {
            rows = result.take();
            if (rows.size() == objects.size() &&
                std::all_of(objects.begin(), objects.end(),
                            [&](auto id) { return rows.contains(id); }))
                return;
        }
        item.attachments_state = "unavailable";
    };
    // Ordinary list/filter probes do not need text from the table unless
    // an inline candidate needs classification. Details check even orphan rows.
    if (!visibility_only)
        load_rows();
    if (canceled(cancel))
        return failure("browse.canceled");
    bool needs_refs = false;
    for (const auto& entry : entries.value()) {
        // [MS-PST] 2.4.6: attachment objects are message subnodes of nidType 0x05.
        if (ltp::nid_type(entry.nid) != 0x05)
            continue;
        if (item.attachments.size() == viewer_limits::attachments) {
            item.attachments_state = "truncated";
            break;
        }
        BrowseAttachment attachment;
        attachment.nid = static_cast<uint32_t>(entry.nid);
        auto& part = parts.emplace_back(CidPart{{entry.nid, entry.bid_data, entry.bid_sub, 0}});
        std::string short_name, display_name;
        bool binary = false, object = false, pc_long = false, pc_short = false, pc_mime = false;
        bool positioned = false;
        auto read = properties(
            ltp::NodeRef{entry.nid, entry.bid_data, entry.bid_sub, 0},
            [&](const ltp::PcRecord& r) {
                // Microsoft canonical-property references: PidTagAttachLongFilename (3707),
                // PidTagAttachFilename (3704), PidTagAttachSize (0E20). Never resolve 3701.
                if (r.prop_id == 0x3701) {
                    binary = r.prop_type == 0x0102;
                    object = r.prop_type == 0x000d && !r.value_absent;
                }
                // PidTagRenderingPosition is a signed offset. -1 means outside the body.
                if (r.prop_id == 0x370b && r.prop_type == 3 && !r.value_absent)
                    positioned = r.value_hnid <= INT32_MAX;
                pc_long |= r.prop_id == 0x3707;
                pc_short |= r.prop_id == 0x3704;
                pc_mime |= r.prop_id == 0x370e;
                return (!visibility_only && r.prop_id == 0x3001 &&
                        (r.prop_type == 0x001f || r.prop_type == 0x001e)) ||
                       r.prop_id == 0x3714 || r.prop_id == 0x7FFE || r.prop_id == 0x3712 ||
                       r.prop_id == 0x3716 || r.prop_id == 0x370e || r.prop_id == 0x3705 ||
                       r.prop_id == 0x3707 || r.prop_id == 0x3704 ||
                       (!visibility_only && r.prop_id == 0x0e20);
            },
            [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
                auto bytes = read_value(r, values, 0, kBrowseHeaderBytes, cancel);
                // Optional fallback metadata must not invalidate a usable filename.
                if (r.prop_id == 0x3001 && !canceled(cancel) &&
                    (!bytes.ok() || bytes.value().more))
                    return {};
                if (!bytes.ok())
                    return bytes.error();
                if (bytes.value().more)
                    attachment.state = "truncated";
                const auto& v = bytes.value().bytes;
                if (r.prop_id == 0x7FFE) {
                    if (r.prop_type == 0x000b && !v.empty())
                        attachment.hidden |= v[0] != 0;
                } else if (r.prop_id == 0x3705 || r.prop_id == 0x3714) {
                    if (r.prop_type == 3 && v.size() == 4) {
                        auto n = util::ByteView(v.data(), 4).u32(0).value();
                        if (r.prop_id == 0x3705) {
                            attachment.method = n;
                            attachment.by_value = n == 1;
                        } else
                            attachment.hidden |= (n & 4) != 0; // ATT_MHTML_REF
                    }
                } else if (r.prop_id == 0x3712 || r.prop_id == 0x3716 || r.prop_id == 0x370e) {
                    auto text = text_value(v, r.prop_type, bytes.value().more);
                    if (bytes.value().more || !text.ok()) {
                        part.ambiguous = true;
                        return {};
                    }
                    if (r.prop_id == 0x3712) {
                        auto cid = attachment_cid(text.take());
                        if (cid.ok())
                            part.cid = cid.take();
                        else
                            part.ambiguous = true;
                    } else
                        (r.prop_id == 0x3716 ? part.disposition : part.mime) =
                            MailQuery::folded(text.take());
                } else if (r.prop_id == 0x0E20) {
                    if (r.prop_type != 0x0003 || bytes.value().bytes.size() != 4)
                        return failure("browse.attachment_size");
                    auto size = util::ByteView(bytes.value().bytes.data(), 4).u32(0).value();
                    if (size > INT32_MAX)
                        return failure("browse.attachment_size");
                    attachment.size = size;
                    attachment.size_known = true;
                } else {
                    auto text = bytes.value().more || visibility_only
                                    ? text_value(v, r.prop_type, bytes.value().more)
                                    : decode_source_string(v, r.prop_id, r.prop_type, message_cp,
                                                           kBrowseHeaderBytes);
                    if (r.prop_id == 0x3001) {
                        if (text.ok())
                            display_name = text.take();
                        return {};
                    }
                    if (!text.ok())
                        return text.error();
                    auto s = text.take();
                    limit_attachment_name(s, attachment);
                    (r.prop_id == 0x3707 ? attachment.name : short_name) = std::move(s);
                }
                return {};
            },
            cancel);
        if (!read.ok()) {
            if (read.error().field == "browse.canceled")
                return read;
            attachment.state = "unavailable";
        } else {
            if (!part.cid.empty())
                load_rows();
            if (canceled(cancel))
                return failure("browse.canceled");
            if (auto row = rows.find(attachment.nid); row != rows.end()) {
                auto project = [&](uint16_t id, bool present, std::string& target) {
                    const auto [cell, from_row] = attachment_projection(present, row->second, id);
                    if (!cell)
                        return false;
                    const bool more = cell->bytes.size() > kBrowseHeaderBytes;
                    auto text = text_value(cell->bytes, 0x001f, more);
                    if (!text.ok())
                        return false;
                    auto value = text.take();
                    if (id == 0x370e)
                        value = MailQuery::folded(value);
                    if (!from_row) {
                        if (!more && attachment.state == "ok" && value != target)
                            attachment.metadata_conflict = true;
                        return false;
                    }
                    if (more && id == 0x370e)
                        return false;
                    if (more)
                        attachment.state = "truncated";
                    if (id != 0x370e)
                        limit_attachment_name(value, attachment);
                    target = std::move(value);
                    return true;
                };
                attachment.name_from_row = project(0x3707, pc_long, attachment.name);
                const bool from_short = project(0x3704, pc_short, short_name);
                if (attachment.name.empty())
                    attachment.name_from_row = from_short;
                attachment.mime_from_row = project(0x370e, pc_mime, part.mime);
            }
            if (attachment.by_value && !binary)
                attachment.state = "unavailable";
        }
        if (attachment.name.empty())
            attachment.name = std::move(short_name);
        attachment.positioned_object = attachment.method == 6 && positioned && object &&
                                       entry.bid_sub && attachment.state == "ok" &&
                                       !part.ambiguous &&
                                       (part.disposition.empty() || part.disposition == "inline");
        attachment.hidden |= attachment.positioned_object;
        if (!visibility_only && attachment.method == 5) {
            if (!object || !entry.bid_sub)
                attachment.state = "unavailable";
            auto lossy = [](const std::string& s) {
                return s.empty() || s.find("??") != s.npos || s.find("�") != s.npos;
            };
            // A legacy short filename can contain replacement characters even when
            // the attachment has an intact Unicode display name and a custom title.
            const bool recover = lossy(attachment.name);
            if (attachment.name.empty() || (recover && !lossy(display_name)))
                attachment.name = std::move(display_name);
            if (!attachment.hidden && attachment.state != "unavailable" && lossy(attachment.name)) {
                auto title = embedded_title(entry, blocks, cancel);
                if (canceled(cancel))
                    return failure("browse.canceled");
                if (!lossy(title))
                    attachment.name = std::move(title);
            }
            if (center && attachment.name.empty())
                attachment.name = "message-" + std::to_string(attachment.nid);
            limit_attachment_name(attachment.name, attachment);
            if ((center || (recover && !lossy(attachment.name))) &&
                !MailQuery::folded(attachment.name).ends_with(".msg"))
                attachment.name += ".msg";
        }
        part.image = attachment.by_value && !part.cid.empty() && !part.ambiguous &&
                     attachment.state == "ok" &&
                     inline_image_candidate(attachment.name, part.mime, part.disposition);
        needs_refs |= part.image && !attachment.hidden;
        attachment.possible_inline =
            part.image || (center && !part.disposition.empty() &&
                           inline_image_candidate(attachment.name, part.mime, part.disposition));
        item.attachments.push_back(std::move(attachment));
        if (visibility_only && !item.attachments.back().hidden && !part.image)
            return {};
    }
    if (item.attachment && item.attachments.empty())
        item.attachments_state = "unavailable";
    if (!center && needs_refs && item.attachments_state == "ok" &&
        std::all_of(item.attachments.begin(), item.attachments.end(),
                    [](const auto& a) { return a.state == "ok"; }))
        return classify_images(static_cast<uint32_t>(ref.nid), item, parts, cancel);
    return {};
}

std::optional<bool> BrowseSession::Impl::visible_files(const BrowseItem& item) {
    for (const auto& a : item.attachments)
        if (!a.hidden)
            return true;
    if (item.attachments_state != "ok")
        return std::nullopt;
    return false;
}

// Check only the requested page unless an attachment sort/filter actually needs more.
// The message flag counts inline resources too; it is only a cache-gap hint.
Status BrowseSession::Impl::resolve_attachment(ListKey& row, BrowseCancel cancel) {
    if (row.attachment_resolved)
        return {};
    auto ref = index.nodes.node(row.nid);
    if (!ref.ok())
        return ref.error();
    BrowseItem probe;
    probe.attachment = row.attachment.value_or(false);
    auto status = attachment_metadata(ref.value(), probe, cancel, true);
    if (!status.ok())
        return status;
    row.attachment = visible_files(probe);
    row.attachment_resolved = true;
    return {};
}
} // namespace openmailstudio::msg
