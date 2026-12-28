#include "msg_contents_revision.h"

#include <algorithm>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/tc.h"

namespace openmailstudio::msg {
namespace {
using Values = std::vector<SubsetValue>;
using util::ByteView;
util::DataError bad(const char* field, uint64_t at) {
    return util::make_error(util::ErrorKind::kBadField, field, at);
}

// The row index can reference any page of the folder's HN. Validate the whole
// data tree first, but retain only its BID list and the page currently used.
// MS-PST 2.3.1.1 / 2.3.1.6.2: hidBlockIndex is the ordinal, not a physical BID.
class ContentsHeap final : public ltp::HeapSource {
  public:
    ContentsHeap(ltp::BlockSource& blocks, ndb::FileProfile profile, const ExportCancel& cancel)
        : blocks_(blocks), profile_(profile), cancel_(cancel) {}

    util::Result<ltp::HnHeader> open(uint64_t root, ltp::DataTreeCounters& trees,
                                     ndb::FailureLog& failures) {
        ltp::HnHeader header;
        auto result =
            ltp::stream_data_tree_leaves(blocks_, root, profile_, trees, failures,
                                         [&](uint64_t bid, ByteView bytes) -> util::Status {
                                             auto charged = charge(bytes);
                                             if (!charged.ok())
                                                 return charged;
                                             const auto ordinal = bids_.size();
                                             if (!ordinal) {
                                                 auto h = ltp::decode_hn_header(bytes);
                                                 if (!h.ok())
                                                     return h.error();
                                                 header = h.value();
                                             }
                                             auto map = page_map(bytes, ordinal);
                                             if (!map.ok())
                                                 return map.error();
                                             if (!ordinal)
                                                 retain(ordinal, bytes, map.take());
                                             bids_.push_back(bid);
                                             return {};
                                         });
        if (!result.ok())
            return result.error();
        if (bids_.empty() || failures.total())
            return bad("candidate.contents_heap", base_);
        return header;
    }

    util::Result<ByteView> heap(uint32_t hid) override {
        const auto ordinal = ltp::hid_block_index(hid, profile_);
        if (ordinal >= bids_.size())
            return bad("candidate.contents_page", base_);
        if (ordinal != cached_) {
            auto raw = blocks_.block(bids_[ordinal]);
            if (!raw.ok())
                return raw.error();
            if (raw.value().internal)
                return bad("candidate.contents_leaf", raw.value().view.base());
            auto block = ltp::read_hn_block(raw.value().view, raw.value());
            if (!block.ok())
                return block.error();
            const auto bytes = block.value().heap_node();
            auto charged = charge(bytes);
            if (!charged.ok())
                return charged.error();
            auto map = page_map(bytes, ordinal);
            if (!map.ok())
                return map.error();
            retain(ordinal, bytes, map.take());
        }
        return ltp::hn_heap_item(map_, ByteView(page_.data(), page_.size(), base_), hid, profile_);
    }

  private:
    util::Status charge(ByteView bytes) {
        if (cancel_ && cancel_())
            return bad("browse.canceled", bytes.base());
        if (bytes.size() > kExportContentBytes - decoded_)
            return util::make_error(util::ErrorKind::kUnsupported, "candidate.contents_read_limit",
                                    bytes.base());
        decoded_ += bytes.size();
        return {};
    }
    static util::Result<ltp::HnPageMap> page_map(ByteView bytes, size_t ordinal) {
        auto at = bytes.u16(ltp::kHnIbHnpmOffset);
        if (!at.ok())
            return at.error();
        if (at.value() < ltp::hn_block_header_size(ordinal))
            return bad("HNHDR.ibHnpm", bytes.base());
        return ltp::decode_hn_page_map(bytes, at.value());
    }
    void retain(size_t index, ByteView bytes, ltp::HnPageMap map) {
        page_.assign(bytes.data(), bytes.data() + bytes.size());
        base_ = bytes.base();
        cached_ = index;
        map_ = std::move(map);
    }
    ltp::BlockSource& blocks_;
    ndb::FileProfile profile_;
    const ExportCancel& cancel_;
    std::vector<uint64_t> bids_;
    std::vector<uint8_t> page_;
    ltp::HnPageMap map_;
    uint64_t base_ = 0, decoded_ = 0;
    size_t cached_ = 0;
};
} // namespace

std::array<uint16_t, 2> msg_account_name_ids(const ltp::LtpReadReport& index) {
    std::array<uint16_t, 2> ids{};
    if (!index.npm_read || index.npm.stopped_early || index.npm.records_skipped ||
        index.npm.guid_refs_out_of_range)
        return {};
    for (const auto& n : index.name_id_map.entries) {
        // The NPM reader sets name_resolved only for String Stream lookups;
        // a numeric LID is already present in the Entry Stream itself.
        if (n.name_is_string || !n.guid_resolved ||
            !std::equal(n.guid.begin(), n.guid.end(), kMsgPsetCommon.begin(),
                        kMsgPsetCommon.end()) ||
            (n.numeric_name != 0x8580 && n.numeric_name != 0x8581))
            continue;
        auto& slot = ids[n.numeric_name - 0x8580];
        if (slot || n.npid < 0x8000 || n.npid == 0xffff)
            return {};
        slot = n.npid;
    }
    for (auto id : ids)
        if (id && std::count_if(index.name_id_map.entries.begin(), index.name_id_map.entries.end(),
                                [id](const auto& entry) { return entry.npid == id; }) != 1)
            return {};
    return ids;
}

uint16_t msg_correlator_name_id(const ltp::LtpReadReport& index) {
    const auto& stats = index.npm;
    if (!index.npm_read || stats.stopped_early || stats.records_skipped || stats.names_unresolved ||
        stats.guid_refs_out_of_range || stats.ragged_streams || stats.guid_stream_ragged_bytes ||
        stats.string_names_past_end)
        return 0;
    uint16_t id = 0;
    const auto& entries = index.name_id_map.entries;
    for (const auto& n : entries) {
        if (!n.name_is_string || !n.name_resolved || !n.guid_resolved ||
            n.name != kMsgCorrelatorName ||
            !std::equal(n.guid.begin(), n.guid.end(), kMsgPsetCommon.begin(), kMsgPsetCommon.end()))
            continue;
        if (id || n.npid < 0x8000 || n.npid == 0xffff)
            return 0;
        id = n.npid;
    }
    if (id && std::count_if(entries.begin(), entries.end(),
                            [id](const auto& n) { return n.npid == id; }) != 1)
        return 0;
    return id;
}

util::Result<Values> msg_contents_revision(const ltp::LtpReadReport& index,
                                           ltp::BlockSource& blocks, const SubsetMessage& message,
                                           const ExportCancel& cancel) {
    // [MS-PST] 2.4.4.5.2: the normal contents row's dwRowID is the message NID.
    auto ref = index.nodes.node(message.nid);
    if (!ref.ok())
        return ref.error();
    auto table = index.nodes.sibling(ref.value().nid_parent, ltp::kNidTypeContentsTable);
    if (!table.ok())
        return table.error();
    ndb::FailureLog failures(1);
    ltp::DataTreeCounters trees;
    ltp::SubnodeStats subs;
    ContentsHeap heap(blocks, index.profile, cancel);
    auto header = heap.open(table.value().bid_data, trees, failures);
    if (!header.ok())
        return header.error();
    auto parsed = ltp::read_tc(header.value(), heap);
    if (!parsed.ok())
        return parsed.error();
    const auto& tc = parsed.value();
    // [MS-OXCFXICS] PidTagChangeKey and PidTagPredecessorChangeList are binary.
    std::vector<ltp::TcColumn> revisions;
    for (const auto& col : tc.columns) {
        if (col.tag >> 16 != 0x65e2 && col.tag >> 16 != 0x65e3)
            continue;
        if (uint16_t(col.tag) != 0x0102 || col.cb_data != 4)
            return bad("candidate.revision_column", tc.header_offset);
        revisions.push_back(col);
    }
    if (revisions.empty())
        return Values{};
    std::optional<uint32_t> target;
    bool duplicate = false;
    ltp::BthStats walk;
    auto rc = ltp::walk_tc_row_index(
        tc, index.profile, heap,
        [&](const ltp::TcRowId& row) {
            if (cancel && cancel())
                return false;
            if (row.row_id == message.nid) {
                if (target) {
                    duplicate = true;
                    return false;
                }
                target = row.row_index;
            }
            return true;
        },
        walk, failures);
    if (!rc.ok())
        return rc.error();
    if (cancel && cancel())
        return bad("browse.canceled", tc.header_offset);
    if (duplicate || walk.stopped_early || walk.skipped_records || walk.trailing_bytes ||
        failures.total())
        return bad("candidate.contents_row_index", tc.header_offset);
    if (!target)
        return Values{}; // Cached NBT item with no contents row; invent nothing.

    const auto width = ltp::tc_row_size(tc.info),
               block_size = uint64_t(ndb::block_max_cb(index.profile));
    if (!width || width > block_size || !tc.info.hnid_rows)
        return bad("candidate.contents_matrix", tc.header_offset);
    const auto per_block = block_size / width;
    std::vector<uint8_t> row;
    uint64_t seen = 0, previous = 0, total = 0;
    ltp::NodeValueSource source(heap, table.value().bid_sub, index.profile, blocks, subs, trees,
                                failures);
    // [MS-PST] 2.3.4.4: rows never straddle blocks. Retain only the selected row.
    auto matrix = source.stream(tc.info.hnid_rows, [&](ByteView part) -> util::Status {
        if (cancel && cancel())
            return bad("browse.canceled", part.base());
        if (part.size() > (64u << 20) - total)
            return util::make_error(util::ErrorKind::kUnsupported, "candidate.contents_limit",
                                    part.base());
        total += part.size();
        if (part.size() > block_size || (seen && previous != block_size))
            return bad("candidate.contents_block", part.base());
        if (seen == *target / per_block) {
            auto at = (*target % per_block) * width;
            if (!part.in_range(at, width))
                return bad("candidate.contents_row", part.base());
            row.assign(part.data() + at, part.data() + at + width);
        }
        ++seen;
        previous = part.size();
        return {};
    });
    if (!matrix.ok())
        return matrix.error();
    const ByteView bytes(row.data(), row.size());
    auto id = std::find_if(tc.columns.begin(), tc.columns.end(),
                           [](auto& col) { return col.tag == 0x67f20003; });
    if (id == tc.columns.end() || id->ib_data || id->i_bit || id->cb_data != 4)
        return bad("candidate.contents_rowid_column", tc.header_offset);
    auto identifier = ltp::tc_column_cell(tc, *id, bytes);
    if (!identifier.ok())
        return identifier.error();
    if (!identifier.value().exists || identifier.value().value.u32(0).value() != message.nid)
        return bad("candidate.contents_rowid", tc.header_offset);

    Values extra;
    for (const auto& col : revisions) {
        auto cell = ltp::tc_column_cell(tc, col, bytes); // [MS-PST] 2.3.4.4.3: CEB before HNID.
        if (!cell.ok())
            return cell.error();
        if (!cell.value().exists)
            continue;
        const auto ptr = cell.value().value.u32(0).value();
        if (!ptr)
            return bad("candidate.revision_empty", tc.header_offset);
        SubsetValue v;
        v.tag = col.tag;
        v.prop_id = uint16_t(col.tag >> 16);
        v.prop_type = uint16_t(col.tag);
        v.readable = true;
        auto value = source.stream(ptr, [&](ByteView part) -> util::Status {
            if (part.size() > (64u << 10) - v.bytes.size())
                return util::make_error(util::ErrorKind::kUnsupported, "candidate.revision_limit",
                                        part.base());
            if (!part.empty())
                v.bytes.insert(v.bytes.end(), part.data(), part.data() + part.size());
            return {};
        });
        if (!value.ok())
            return value.error();
        if (v.bytes.empty())
            return bad("candidate.revision_empty", tc.header_offset);
        auto pc = std::find_if(message.values.begin(), message.values.end(),
                               [&](auto& x) { return x.prop_id == v.prop_id; });
        if (pc == message.values.end()) {
            extra.push_back(std::move(v));
            continue;
        }
        // A stale or conflicting table must not overwrite, or silently supplement, a different PC.
        if (pc->tag != v.tag || pc->absent || !pc->readable || pc->byte_count() != v.bytes.size())
            return bad("candidate.revision_conflict", tc.header_offset);
        if (pc->source) {
            std::vector<uint8_t> check(v.bytes.size());
            auto got = pc->source->read_at(0, check.data(), check.size());
            if (!got.ok())
                return got.error();
            if (check != v.bytes)
                return bad("candidate.revision_conflict", tc.header_offset);
        } else if (pc->bytes != v.bytes)
            return bad("candidate.revision_conflict", tc.header_offset);
    }
    if (failures.total())
        return bad("candidate.contents_findings", tc.header_offset);
    return extra;
}
} // namespace openmailstudio::msg
