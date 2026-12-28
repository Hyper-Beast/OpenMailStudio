#pragma once

#include <map>
#include <set>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/tc.h"
#include "openmailstudio/msg/browse.h"

namespace openmailstudio::msg {
using AttachmentRows = std::map<uint32_t, std::vector<SubsetValue>>;

// MS-PST 2.4.6.1.3, 2.3.4.3-4. Read only the three description columns.
// First copy local HNIDs, then resolve them after the matrix stream has
// finished. A nested read could invalidate the current row buffer.
template <class Read>
util::Result<AttachmentRows>
read_attachment_rows(const ltp::SubnodeRef& ref, ndb::FileProfile profile, ltp::BlockSource& blocks,
                     ndb::FailureLog& failures, const BrowseCancel& cancel, Read read) {
    const auto bad = util::make_error(util::ErrorKind::kBadField, "browse.attachment_table", 0);
    ltp::NodeHeap heap;
    ltp::LtpHeapCounters heaps;
    ltp::DataTreeCounters trees;
    std::map<std::string, uint64_t> errors;
    util::ByteBudget budget(kBrowseNodeBudget);
    if (ltp::open_node(blocks, profile, ref.nid, ref.bid_data, heap, heaps, trees, errors, nullptr,
                       failures, &budget) != ltp::NodeOpen::kOk ||
        !heap.source || !heap.page_map_ok || heap.header.b_client_sig != ltp::kClientSigTc)
        return bad;
    auto decoded = ltp::read_tc(heap.header, *heap.source);
    if (!decoded.ok())
        return decoded.error();
    const auto& tc = decoded.value();
    std::map<uint32_t, uint32_t> slots;
    std::set<uint32_t> ids;
    ltp::BthStats stats;
    auto index = ltp::walk_tc_row_index(
        tc, profile, *heap.source,
        [&](const ltp::TcRowId& row) {
            return !(cancel && cancel()) && slots.size() < viewer_limits::attachments &&
                   ltp::nid_type(row.row_id) == ltp::kNidTypeAttachment &&
                   ids.insert(row.row_id).second && slots.emplace(row.row_index, row.row_id).second;
        },
        stats, failures);
    if (!index.ok() || stats.stopped_early || stats.skipped_records || stats.trailing_bytes ||
        failures.total())
        return bad;
    if (slots.empty())
        return AttachmentRows{};
    const auto width = ltp::tc_row_size(tc.info);
    const auto capacity = ltp::tc_rows_per_block(ndb::block_max_size(profile), width,
                                                 ndb::block_trailer_size(profile));
    if (!capacity || !tc.info.hnid_rows)
        return bad;
    std::map<uint32_t, std::vector<ltp::PcRecord>> records;
    ltp::SubnodeStats sub;
    ltp::NodeValueSource cells(*heap.source, ref.bid_sub, profile, blocks, sub, trees, failures);
    uint64_t base = 0;
    auto next = slots.begin();
    auto matrix = cells.stream(tc.info.hnid_rows, [&](util::ByteView bytes) -> util::Status {
        if (!budget.reserve(bytes.size(), "browse.attachment_matrix").ok())
            return bad;
        while (next != slots.end() && next->first < base + capacity) {
            const auto [slot, id] = *next++;
            auto row = bytes.sub((slot - base) * width, width);
            if (!row.ok() || (cancel && cancel()))
                return bad;
            bool matched = false;
            auto& fields = records[id];
            for (const auto& col : tc.columns) {
                if (col.tag != 0x67f20003 && col.tag != 0x3704001f && col.tag != 0x3707001f &&
                    col.tag != 0x370e001f)
                    continue;
                auto cell = ltp::tc_column_cell(tc, col, row.value());
                if (!cell.ok())
                    return bad;
                if (!cell.value().exists)
                    continue;
                const auto value = cell.value().value;
                if (value.size() != 4)
                    return bad;
                if (col.tag == 0x67f20003) {
                    if (matched || value.u32(0).value() != id)
                        return bad;
                    matched = true;
                    continue;
                }
                auto& field = fields.emplace_back();
                field.prop_id = static_cast<uint16_t>(col.tag >> 16);
                field.prop_type = 0x001f;
                field.value_hnid = value.u32(0).value();
                field.value_absent = !field.value_hnid;
            }
            if (!matched || fields.size() > 3)
                return bad;
        }
        base += capacity;
        return {};
    });
    if (!matrix.ok() || next != slots.end() || failures.total())
        return bad;
    AttachmentRows rows;
    for (const auto& [id, fields] : records) {
        auto& values = rows[id];
        for (const auto& field : fields) {
            auto result = read(field, cells);
            if (!result.ok())
                return result.error();
            auto& v = values.emplace_back();
            v.prop_id = field.prop_id;
            v.prop_type = field.prop_type;
            v.tag = (uint32_t{field.prop_id} << 16) | field.prop_type;
            v.absent = field.value_absent;
            v.readable = !v.absent;
            v.bytes = std::move(result.take().bytes);
        }
    }
    for (const auto& f : failures.failures())
        if (f.field != "browse.range_end")
            return bad;
    return rows;
}
} // namespace openmailstudio::msg
