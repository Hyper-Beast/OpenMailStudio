#include "recovery_embedded.h"

#include <algorithm>
#include <set>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/tc.h"
#include "openmailstudio/msg/pst_consistency.h"

#include "attachment_metadata.h"

namespace openmailstudio::msg {
namespace {
using writer::RecoveredSubnode;
using Ref = ltp::SubnodeRef;
using Children = std::map<uint32_t, Ref>;
constexpr auto profile = ndb::FileProfile::kPst;
constexpr uint32_t attachments = 0x671, recipients = 0x692;

// Only retain compact heaps whose allocations are all accounted for. A
// readable message may still contain stale allocations from an earlier edit.
class LiveHeap final : public ltp::HeapSource {
  public:
    explicit LiveHeap(ltp::NodeHeap& heap) : node(heap) {}
    util::Result<util::ByteView> heap(uint32_t hid) override {
        auto bytes = node.source->heap(hid);
        if (bytes.ok())
            used.insert(hid);
        return bytes;
    }
    bool save(RecoveredSubnode& out) const {
        size_t allocated = 0;
        auto add = [&](const ltp::HnPageMap& map, util::ByteView b) {
            const auto end = b.u16(0);
            if (map.c_free || map.offsets.empty() || !end.ok() ||
                map.offsets.front() != ltp::hn_block_header_size(out.blocks.size()) ||
                map.offsets.back() > end.value() || end.value() - map.offsets.back() > 1 ||
                end.value() + 4 + map.offsets.size() * 2 != b.size())
                return false;
            allocated += map.c_alloc;
            out.blocks.push_back({{b.data(), b.data() + b.size()}});
            return true;
        };
        if (node.multi_block) {
            for (const auto& part : node.fragments)
                if (!part.page_map_ok || !add(part.page_map, part.block.heap_node()))
                    return false;
        } else if (!add(node.page_map, node.block.heap_node()))
            return false;
        return allocated == used.size();
    }

  private:
    ltp::NodeHeap& node;
    std::set<uint32_t> used;
};

bool clean(const ltp::BthStats& bth) {
    return !bth.stopped_early && !bth.skipped_records && !bth.trailing_bytes;
}

uint64_t size_of(const RecoveredSubnode& node) {
    uint64_t total = 0;
    for (const auto& block : node.blocks)
        total += block.size();
    for (const auto& child : node.children)
        total += size_of(child);
    return total;
}

// Revisit only the local graph of a fully decoded method-5 attachment on
// the same pinned source. Any uncertainty falls back to semantic rebuilding.
struct Capture {
    ltp::BlockSource& blocks;
    ndb::FailureLog& failures;
    const BrowseCancel& cancel;
    util::ByteBudget budget{kExportMetadataBytes};
    ltp::LtpHeapCounters heaps;
    ltp::DataTreeCounters trees;
    std::map<std::string, uint64_t> errors;

    bool children(uint64_t bid, Children& refs) {
        if (!bid)
            return true;
        ltp::SubnodeStats stats;
        auto entries = ltp::walk_subnode_entries(bid, blocks, stats, failures);
        if (!entries.ok() || stats.stopped_early || stats.entries_skipped)
            return false;
        const auto bytes = entries.value().size() * (sizeof(Ref) * 2 + sizeof(RecoveredSubnode));
        if (!budget.reserve(bytes, "recovery.embedded_refs").ok())
            return false;
        for (const auto& ref : entries.value()) {
            const auto id = static_cast<uint32_t>(ltp::subnode_nid_key(ref.nid));
            if (!ref.bid_data || !refs.emplace(id, ref).second)
                return false;
        }
        return true;
    }

    bool open(const Ref& ref, ltp::NodeHeap& heap, uint8_t type) {
        return !(cancel && cancel()) && !budget.error() &&
               ltp::open_node(blocks, profile, ref.nid, ref.bid_data, heap, heaps, trees, errors,
                              nullptr, failures, &budget) == ltp::NodeOpen::kOk &&
               heap.page_map_ok && heap.source && heap.header.b_client_sig == type;
    }

    // A PC's external values have already been read, validated and spooled by
    // extract_item. Keep their local NIDs without duplicating large payloads.
    bool value(uint32_t id, const SubsetValue& v, Children& refs, RecoveredSubnode& parent) {
        auto found = refs.find(id);
        if (found == refs.end() || ltp::nid_type(id) != ltp::kNidTypeLtp || found->second.bid_sub ||
            !v.readable || v.absent || !v.byte_count())
            return false;
        refs.erase(found);
        auto& node = parent.children.emplace_back();
        node.nid = id;
        for (uint64_t i = 0; i < v.byte_count();) {
            auto n =
                static_cast<uint16_t>(std::min<uint64_t>(ndb::kPstBlockMaxCb, v.byte_count() - i));
            const auto cost = sizeof(writer::StoreBlock) * 2 + (v.source ? 0 : n);
            if (!budget.reserve(cost, "recovery.embedded_value").ok())
                return false;
            if (v.source)
                node.blocks.push_back({{}, v.source, i, n});
            else
                node.blocks.push_back({{v.bytes.data() + i, v.bytes.data() + i + n}});
            i += n;
        }
        return true;
    }

    bool pc(const Ref& ref, const std::vector<SubsetValue>& values, Children& refs,
            RecoveredSubnode& out) {
        ltp::NodeHeap node;
        if (!open(ref, node, ltp::kClientSigPc) || !children(ref.bid_sub, refs))
            return false;
        LiveHeap live(node);
        ltp::BthStats stats;
        size_t i = 0;
        auto status = ltp::read_pc(
            node.header, profile, live,
            [&](const ltp::PcRecord& r) {
                if (i >= values.size())
                    return false;
                const auto& v = values[i++];
                // EntryIDs and parent/store identifiers cannot follow an item
                // into a different store. Recipient address-book IDs are in TCs.
                if (v.prop_id != r.prop_id || v.prop_type != r.prop_type || v.writer_assigned ||
                    v.prop_id == 0x0e09 || (v.prop_id >= 0x0ff6 && v.prop_id <= 0x0ffb) ||
                    v.prop_id == 0x67f2 || v.prop_id == 0x67f3)
                    return false;
                if (r.value_in_subnode)
                    return value(r.value_hnid, v, refs, out);
                if (!r.value_in_heap)
                    return true;
                auto bytes = live.heap(r.value_hnid);
                return bytes.ok() && bytes.value().size() == (v.object_named ? 8 : v.byte_count());
            },
            stats, failures);
        return status.ok() && clean(stats) && i == values.size() && live.save(out);
    }

    // Keep only self-contained tables, with every physical row in the index.
    // External matrices or unused row slots need the normal row writer.
    bool table(Children& refs, uint32_t id, size_t count, RecoveredSubnode& parent) {
        auto found = refs.find(id);
        if (found == refs.end() || found->second.bid_sub)
            return false;
        ltp::NodeHeap node;
        if (!open(found->second, node, ltp::kClientSigTc))
            return false;
        refs.erase(found);
        LiveHeap live(node);
        auto read = ltp::read_tc(node.header, live);
        if (!read.ok())
            return false;
        const auto& tc = read.value();
        const auto width = ltp::tc_row_size(tc.info);
        std::set<uint32_t> indices;
        ltp::BthStats stats;
        auto walk = ltp::walk_tc_row_index(
            tc, profile, live,
            [&](const ltp::TcRowId& row) {
                return row.row_index < count && indices.insert(row.row_index).second;
            },
            stats, failures);
        if (!walk.ok() || !clean(stats) || indices.size() != count || (!count && tc.info.hnid_rows))
            return false;
        if (count) {
            auto matrix = live.heap(tc.info.hnid_rows);
            if (!matrix.ok() || !width || matrix.value().size() != count * width)
                return false;
            for (size_t i = 0; i < count; ++i) {
                auto row = matrix.value().sub(i * width, width);
                if (!row.ok())
                    return false;
                for (const auto& col : tc.columns) {
                    if (ltp::prop_type_is_tc_inline(ltp::tc_prop_type_of_tag(col.tag)))
                        continue;
                    auto cell = ltp::tc_column_cell(tc, col, row.value());
                    if (!cell.ok())
                        return false;
                    if (!cell.value().exists)
                        continue;
                    auto hid = cell.value().value.u32(0);
                    if (!hid.ok() || (hid.value() && !live.heap(hid.value()).ok()))
                        return false;
                }
            }
        }
        auto& out = parent.children.emplace_back();
        out.nid = id;
        return live.save(out);
    }

    static void order(RecoveredSubnode& node) {
        std::sort(node.children.begin(), node.children.end(),
                  [](const auto& a, const auto& b) { return a.nid < b.nid; });
    }

    bool message_data(const Ref& ref, const SubsetMessage& item, Children& sub,
                      RecoveredSubnode& out) {
        out.nid = static_cast<uint32_t>(ltp::subnode_nid_key(ref.nid));
        return pc(ref, item.values, sub, out) &&
               (!item.recipient_table || table(sub, recipients, item.recipients.size(), out)) &&
               (!item.attachment_table || table(sub, attachments, item.attachments.size(), out)) &&
               sub.size() == item.attachments.size();
    }

    static bool consistent(const SubsetMessage& item, uint64_t bytes) {
        const auto* size = attachment_property(item.values, 0x0e08);
        const auto* flags = attachment_property(item.values, 0x0e07);
        const auto* has = attachment_property(item.values, 0x0e1b);
        const bool attached = !item.attachments.empty();
        return size && size->prop_type == 3 && size->declared_bytes == bytes && flags &&
               flags->prop_type == 3 && !(flags->declared_bytes & 0x40) &&
               bool(flags->declared_bytes & 0x10) == attached &&
               (!has ||
                (has->prop_type == 11 && !has->bytes.empty() && bool(has->bytes[0]) == attached));
    }

    // Unlike strict repair, deep recovery may retain a complete source
    // message without synthesizing a missing status or a store EntryID.
    // Do not transplant any parent if even one attachment needed rebuilding.
    bool parent(const Ref& ref, const SubsetMessage& item,
                const writer::RecoveredAttachments& parts, RecoveredSubnode& out) {
        if (parts.objects.empty() || parts.objects.size() != item.attachments.size() ||
            ltp::nid_type(ref.nid) != ltp::kNidTypeNormalMessage || !item.attachment_table)
            return false;
        const auto* cls = attachment_property(item.values, 0x001a);
        const auto* created = attachment_property(item.values, 0x3007);
        const auto* modified = attachment_property(item.values, 0x3008);
        const auto* search = attachment_property(item.values, 0x300b);
        const auto* status = attachment_property(item.values, 0x0e17);
        if (!cls || (cls->prop_type != 0x1f && cls->prop_type != 0x1e) || !cls->byte_count() ||
            !created || created->prop_type != 0x40 || created->byte_count() != 8 || !modified ||
            modified->prop_type != 0x40 || modified->byte_count() != 8 || !search ||
            search->prop_type != 0x102 || !search->byte_count() ||
            (status && status->prop_type != 3))
            return false;
        Children sub;
        if (!message_data(ref, item, sub, out))
            return false;
        uint64_t bytes = size_of(out);
        for (const auto& [id, part] : parts.objects) {
            if (!sub.erase(id))
                return false;
            bytes += size_of(part);
        }
        return sub.empty() && consistent(item, bytes);
    }

    bool attachment(const Ref& ref, const SubsetAttachment& part, RecoveredSubnode& out) {
        Children refs;
        out.nid = part.row_id;
        const auto* position = attachment_property(part.values, 0x370b);
        const auto* size = attachment_property(part.values, 0x0e20);
        if (part.object_data_read || !position || position->prop_type != 3 || !size ||
            size->prop_type != 3 || !pc(ref, part.values, refs, out))
            return false;
        if (!part.embedded_read) {
            order(out);
            return refs.empty();
        }
        const auto& item = part.embedded;
        const auto found = refs.find(part.object_nid);
        if (refs.size() != 1 || found == refs.end() || part.embedded_nid != part.object_nid)
            return false;
        auto& embedded = out.children.emplace_back();
        Children sub;
        if (!message_data(found->second, item, sub, embedded))
            return false;
        for (const auto& child : item.attachments) {
            const auto it = sub.find(child.row_id);
            if (it == sub.end() || !attachment(it->second, child, embedded.children.emplace_back()))
                return false;
        }
        const auto bytes = size_of(embedded);
        if (bytes != part.object_ul_size || !consistent(item, bytes))
            return false;
        order(embedded);
        order(out);
        return true;
    }
};
} // namespace

util::Status preserve_embedded(const ltp::LtpReadReport& index, ltp::BlockSource& blocks,
                               ndb::FailureLog& failures, const SubsetMessage& item,
                               writer::RecoveredAttachments& result, const BrowseCancel& cancel,
                               bool preserve_parent) {
    // recovery_registry_names emits in source map order. Never copy a heap
    // whose NPID would resolve to another property in the rebuilt registry.
    const auto& names = index.name_id_map.entries;
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i].npid != ltp::kNpidBase + i)
            return {};
    auto source = index.nodes.node(item.nid);
    if (!source.ok())
        return {};
    Capture capture{blocks, failures, cancel};
    Children refs;
    if (!capture.children(source.value().bid_sub, refs) || failures.total())
        return {};
    for (const auto& part : item.attachments) {
        if (cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        if (!part.embedded_read)
            continue;
        auto meta = verify_attachment_metadata(item, part);
        if (!meta.ok()) {
            if (meta.error().kind == util::ErrorKind::kIo)
                return meta.error();
            continue;
        }
        const auto before = failures.total();
        RecoveredSubnode copy;
        const auto it = refs.find(part.row_id);
        if (it != refs.end() && capture.attachment(it->second, part, copy) &&
            failures.total() == before)
            result.objects.emplace(part.row_id, std::move(copy));
    }
    if (preserve_parent && !failures.total()) {
        const auto& node = source.value();
        RecoveredSubnode parent;
        if (capture.parent({node.nid, node.bid_data, node.bid_sub}, item, result, parent) &&
            !failures.total()) {
            for (auto& entry : result.objects)
                parent.children.push_back(std::move(entry.second));
            result.objects.clear();
            Capture::order(parent);
            result.whole = std::move(parent);
        }
    }
    if (cancel && cancel())
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    return {};
}
} // namespace openmailstudio::msg
