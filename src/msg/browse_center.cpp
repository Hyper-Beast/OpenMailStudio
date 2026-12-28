#include "browse_impl.h"
#include "attachment_bytes.h"
#include "attachment_rows.h"
#include "eml_address_resolution.h"
#include "item_name_map.h"

namespace openmailstudio::msg {
Result<util::SharedBytes> BrowseSession::attachment_file(uint32_t nid, uint32_t child,
                                                         BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    return load_attachment(nid, child, cancel, false);
}
Result<util::SharedBytes> BrowseSession::center_content(const CenterEntry& entry,
                                                        BrowseCancel cancel) {
    if (impl_->preview || impl_->recovered || !entry.supported())
        return failure("browse.unavailable");
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    auto message = impl_->index.nodes.node(entry.message);
    if (!message.ok() || message.value().nid_parent != entry.folder ||
        ltp::nid_type(entry.message) != ltp::kNidTypeNormalMessage)
        return failure("browse.not_attachment");
    return load_attachment(entry.message, entry.file.nid, cancel, true);
}
Result<MessageExportView> BrowseSession::center_embedded(const CenterEntry& entry,
                                                         util::ValueSpool& spool,
                                                         BrowseCancel cancel) {
    if (entry.file.method != 5 || impl_->preview || impl_->recovered || !entry.supported())
        return failure("browse.unavailable");
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    auto outer = impl_->index.nodes.node(entry.message);
    if (!outer.ok() || outer.value().nid_parent != entry.folder ||
        ltp::nid_type(entry.message) != ltp::kNidTypeNormalMessage ||
        ltp::nid_type(entry.file.nid) != 5)
        return failure("browse.not_attachment");
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Impl::Blocks blocks(*impl_, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto child = ltp::find_subnode(outer.value().bid_sub, entry.file.nid, blocks, stats, failures);
    if (!child.ok())
        return child.error();
    uint32_t object = 0, method = 0;
    auto read = impl_->properties(
        {entry.file.nid, child.value().bid_data, child.value().bid_sub, 0},
        [](const auto& r) { return r.prop_id == 0x3701 || r.prop_id == 0x3705; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            const bool payload = r.prop_id == 0x3701;
            if (r.prop_type != (payload ? 0x000d : 0x0003))
                return failure("browse.not_attachment");
            auto value = impl_->read_value(r, values, 0, 8, cancel);
            if (!value.ok())
                return value.error();
            auto& v = value.value().bytes;
            if (value.value().more || v.size() != (payload ? 8u : 4u))
                return failure("browse.not_attachment");
            (payload ? object : method) = util::ByteView(v.data(), v.size()).u32(0).value();
            return {};
        },
        cancel);
    if (!read.ok())
        return read.error();
    if (method != 5 || ltp::nid_type(object) != ltp::kNidTypeNormalMessage)
        return failure("browse.not_attachment");
    auto target = ltp::find_subnode(child.value().bid_sub, object, blocks, stats, failures);
    if (!target.ok())
        return target.error();
    auto named = load_item_name_map(impl_->index, blocks);
    if (!named.ok())
        return named.error();
    // Project just the child into a private two-node census. Local NIDs may collide with
    // real NBT entries. Reading the parent export would also spool unauthorized siblings.
    ltp::LtpReadReport local;
    local.profile = impl_->index.profile;
    local.header = impl_->index.header;
    local.nodes.add({entry.folder, 0, 0, 0});
    local.nodes.add({object, target.value().bid_data, target.value().bid_sub, entry.folder});
    local.npm_read = true;
    struct BorrowNames {
        ltp::NameIdMap& a;
        ltp::NameIdMap& b;
        ~BorrowNames() { std::swap(a, b); }
    } names{local.name_id_map, impl_->index.name_id_map};
    std::swap(names.a, names.b);
    ++impl_->metrics.attachment_payload_reads;
    auto view = read_export_view(local, blocks, object, spool, cancel);
    if (!view.ok())
        return view.error();
    if (view.value().logical_bytes > kBrowseAttachmentBytes)
        return failure("browse.attachment_limit");
    auto extracted = view.take();
    extracted.embedded_export = true;
    extracted.msg_source_ost = local.header.w_magic_client == std::array<uint8_t, 2>{'S', 'O'};
    return extracted;
}
void BrowseSession::center_release() {
    impl_->scan = {};
    impl_->scan.invalidated = true;
}
Result<CenterEntry> BrowseSession::reader_embedded(uint32_t message, uint32_t part,
                                                    BrowseCancel cancel) {
    auto node = impl_->index.nodes.node(message);
    if (!node.ok() || impl_->preview || impl_->recovered)
        return failure("browse.not_attachment");
    auto entry = center_entry(node.value().nid_parent, message, part, cancel);
    if (entry.ok() && entry.value().file.method != 5)
        return failure("browse.not_attachment");
    return entry;
}
// Resolve a single previously verified workspace reference. Use the center's
// metadata projection, without loading the body or enumerating the mailbox.
Result<CenterEntry> BrowseSession::center_entry(uint32_t folder, uint32_t message, uint32_t part,
                                                BrowseCancel cancel) {
    if (impl_->preview || impl_->recovered || !folder || !message || !part)
        return failure("browse.not_available");
    auto stable = check_item(message);
    if (!stable.ok())
        return stable.error();
    auto node = impl_->index.nodes.node(message);
    if (!node.ok() || node.value().nid_parent != folder ||
        ltp::nid_type(message) != ltp::kNidTypeNormalMessage)
        return failure("browse.not_attachment");
    auto meta = impl_->read_item(message, false, cancel, nullptr, 0, nullptr, 0, false, true);
    if (!meta.ok())
        return meta.error();
    auto m = meta.take();
    if (m.state != "ok" || m.item_kind == "contact" || m.item_kind == "group" ||
        m.item_kind == "appointment")
        return failure("browse.not_attachment");
    for (auto& a : m.attachments)
        if (a.nid == part) {
            CenterEntry e{folder,   message,          m.date,   std::move(a),
                          m.sender, m.sender_address, m.subject};
            if (e.supported())
                return e;
            break;
        }
    return failure("browse.not_attachment");
}
Result<CenterPage> BrowseSession::center_step(bool reset, BrowseCancel cancel) {
    if (impl_->preview || impl_->recovered)
        return failure("browse.not_available");
    auto& scan = impl_->scan;
    if (reset)
        scan = {};
    else if (scan.invalidated)
        return failure("center.stale");
    // A canceled step discards its page after advancing the scan. Never resume
    // from that cursor or access the released sort order. Keep prior selections.
    auto interrupted = [&] {
        center_release();
        return failure("browse.canceled");
    };
    CenterPage out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(45);
    for (unsigned n = 0; n < 128 && out.files.size() < 64 && scan.folder < impl_->folders.size();
         ++n) {
        if (canceled(cancel))
            return interrupted();
        if (n && std::chrono::steady_clock::now() >= deadline)
            break;
        const auto folder = impl_->folders[scan.folder].nid;
        const auto& ids = impl_->items[{folder, false}];
        // Collect paired identities in the existing sort-key walk, without a second mailbox pass.
        if (scan.checked < ids.size()) {
            auto id = ids[scan.checked++];
            auto node = impl_->index.nodes.node(id);
            ListKey key;
            CenterAddresses::Fields fields;
            auto header =
                impl_->read_item(id, false, cancel, &key, 0, nullptr, 0, false, false, &fields);
            if ((!header.ok() && header.error().field == "browse.canceled") || canceled(cancel))
                return interrupted();
            if (!header.ok() || header.value().state != "ok") {
                ++scan.bad;
                ++scan.scanned;
                continue;
            }
            scan.addresses.observe(fields);
            if (node.ok() && !node.value().bid_sub) {
                ++scan.scanned;
                if (key.attachment.value_or(false))
                    ++scan.bad;
                continue;
            }
            scan.order.emplace_back(UINT64_MAX - key.date, id);
            continue;
        }
        if (!scan.ordered) {
            std::sort(scan.order.begin(), scan.order.end());
            scan.ordered = true;
        }
        if (scan.next == scan.order.size()) {
            ++scan.folder;
            scan.checked = scan.next = 0;
            scan.ordered = false;
            scan.order.clear();
            continue;
        }
        auto id = scan.order[scan.next++].second;
        ++scan.scanned;
        auto meta = impl_->read_item(id, false, cancel, nullptr, 0, nullptr, 0, false, true);
        if ((!meta.ok() && meta.error().field == "browse.canceled") || canceled(cancel))
            return interrupted();
        if (!meta.ok() || meta.value().state != "ok") {
            ++scan.bad;
            continue;
        }
        auto m = meta.take();
        if (m.item_kind == "contact" || m.item_kind == "group" || m.item_kind == "appointment")
            continue;
        if (m.attachments_state != "ok" || std::any_of(m.attachments.begin(), m.attachments.end(),
                                                       [](auto& a) { return a.state != "ok"; }))
            ++scan.bad;
        for (auto& a : m.attachments) {
            // Exclude body resources before assigning keys.
            // A declared attachment disposition takes precedence over an image CID.
            if (a.hidden || a.possible_inline)
                continue;
            CenterEntry e{folder, id, m.date, std::move(a), m.sender, m.sender_address, m.subject};
            e.address_slot = m.address_slot;
            if (e.supported())
                ++scan.eligible;
            out.files.push_back(std::move(e));
        }
    }
    out.done = scan.folder == impl_->folders.size();
    if (out.done) {
        out.resolved_addresses = scan.addresses.finish();
        decltype(scan.order){}.swap(scan.order);
    }
    out.scanned = scan.scanned;
    out.unreadable = scan.bad;
    out.eligible = scan.eligible;
    return out;
}
Result<util::SharedBytes> BrowseSession::load_attachment(uint32_t nid, uint32_t child,
                                                         BrowseCancel cancel, bool center) {
    if ((ltp::nid_type(nid) != ltp::kNidTypeNormalMessage &&
         ltp::nid_type(nid) != ltp::kNidTypeAssocMessage) ||
        ltp::nid_type(child) != 5)
        return failure("browse.not_attachment");
    auto message = impl_->index.nodes.node(nid);
    if (!message.ok())
        return message.error();
    // Establish method and visibility from this message before resolving 3701. Never
    // follow a by-reference path, OLE object or embedded message.
    BrowseItem metadata;
    auto listed = impl_->attachment_metadata(message.value(), metadata, cancel, false, 0, center);
    if (!listed.ok())
        return listed.error();
    auto found = std::find_if(metadata.attachments.begin(), metadata.attachments.end(),
                              [child](const auto& f) { return f.nid == child; });
    if (found == metadata.attachments.end() || !found->by_value || found->hidden ||
        (center && found->possible_inline) || found->state == "unavailable")
        return failure("browse.not_attachment");
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Impl::Blocks blocks(*impl_, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto entry = ltp::find_subnode(message.value().bid_sub, child, blocks, stats, failures);
    if (!entry.ok())
        return entry.error();
    Result<util::SharedBytes> result = failure("browse.attachment_missing");
    auto read = impl_->properties(
        {child, entry.value().bid_data, entry.value().bid_sub, 0},
        [](const auto& r) { return r.prop_id == 0x3701; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            if (r.prop_type != 0x0102)
                return failure("browse.not_attachment");
            ++impl_->metrics.attachment_payload_reads;
            std::error_code ec;
            auto temp = std::filesystem::temp_directory_path(ec);
            if (ec)
                return util::make_error(ErrorKind::kIo, "browse.attachment_temp", 0);
            util::ValueSpool spool(temp.wstring());
            auto value = spool.capture([&](const util::ByteConsumer& write) -> Status {
                size_t total = 0;
                auto append = [&](util::ByteView v) -> Status {
                    if (canceled(cancel))
                        return failure("browse.canceled");
                    if (v.size() > kBrowseAttachmentBytes - total)
                        return failure("browse.attachment_limit");
                    total += v.size();
                    return write(v);
                };
                if (r.value_absent)
                    return {};
                if (r.value_inline)
                    return append(r.value);
                auto streamed = values.stream(r.value_hnid, append);
                return streamed.ok() ? Status{} : Status(streamed.error());
            });
            if (!value.ok())
                return value.error();
            auto v = value.take();
            result = v.source ? std::move(v.source) : owned_part(std::move(v.bytes));
            return {};
        },
        // A full-sized file on 8 KiB blocks needs over 19,000 leaf reads alone.
        // Cap work separately for this one explicitly selected, byte-limited stream.
        cancel, Impl::NoFinish{}, {}, 65536);
    if (!read.ok())
        return read.error();
    return result;
}
} // namespace openmailstudio::msg
