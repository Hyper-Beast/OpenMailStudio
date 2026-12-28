#include "openmailstudio/msg/message_export.h"

#include <algorithm>

#include "openmailstudio/ltp/node_open.h"

#include "export_content_budget.h"
#include "item_name_map.h"

namespace openmailstudio::msg {
namespace {
util::DataError refused(const char* field) {
    return util::make_error(util::ErrorKind::kUnsupported, field, 0);
}
// NameID's ValueSource::value is otherwise unbounded. Limit before allocating a stream.
class NameValues final : public ltp::ValueSource {
    ltp::ValueSource& source;
    std::vector<uint8_t> bytes;

  public:
    explicit NameValues(ltp::ValueSource& s) : source(s) {}
    util::Result<util::ByteView> value(uint32_t hnid) override {
        bytes.clear();
        auto read = source.stream(hnid, [&](util::ByteView part) -> util::Status {
            if (part.size() > 8 * 1024 * 1024 - bytes.size())
                return refused("export.name_limit");
            if (!part.empty())
                bytes.insert(bytes.end(), part.data(), part.data() + part.size());
            return {};
        });
        if (!read.ok())
            return read.error();
        return util::ByteView(bytes.data(), bytes.size());
    }
};
} // namespace
util::Status load_item_name_map(ltp::LtpReadReport& index, ltp::BlockSource& blocks) {
    if (index.npm_read)
        return {};
    auto ref = index.nodes.node(ltp::kNidNameToIdMap);
    // An absent map leaves identities explicitly unresolved in the raw view.
    if (!ref.ok())
        return {};
    ndb::FailureLog failures(1);
    ltp::NodeHeap heap;
    ltp::LtpHeapCounters counters;
    ltp::DataTreeCounters trees;
    ltp::SubnodeStats subnodes;
    std::map<std::string, uint64_t> errors;
    util::ByteBudget budget(16 * 1024 * 1024);
    if (ltp::open_node(blocks, index.profile, ref.value().nid, ref.value().bid_data, heap, counters,
                       trees, errors, nullptr, failures, &budget) != ltp::NodeOpen::kOk ||
        !heap.page_map_ok || heap.header.b_client_sig != ltp::kClientSigPc)
        return refused("export.name_map");
    ltp::NodeValueSource source(*heap.source, ref.value().bid_sub, index.profile, blocks, subnodes,
                                trees, failures);
    std::vector<ltp::PcRecord> records;
    ltp::BthStats stats;
    auto pc = ltp::read_pc(
        heap.header, index.profile, *heap.source,
        [&](const auto& r) {
            if (!budget.reserve(4 * sizeof(r), "export.name_limit").ok())
                return false;
            records.push_back(r);
            return true;
        },
        stats, failures);
    if (!pc.ok())
        return pc;
    if (budget.error())
        return *budget.error();
    NameValues bounded(source);
    ltp::NameIdStats name_stats;
    // The single-item PST reader can traverse an empty length DWORD followed by
    // Outlook-appended names. Keep the converter's existing whole-map census.
    const bool pst = index.profile == ndb::FileProfile::kPst &&
                     index.header.w_magic_client == std::array<uint8_t, 2>{'S', 'M'};
    auto map = ltp::read_name_id_map(records, bounded, name_stats, failures, &budget, pst);
    if (!map.ok())
        return map.error();
    if (failures.total())
        return refused("export.name_map");
    index.name_id_map = map.take();
    index.npm_read = true;
    return {};
}
util::Result<MessageExportView> read_export_view(ltp::LtpReadReport& index,
                                                 ltp::BlockSource& blocks, uint32_t nid,
                                                 util::ValueSpool& spool, ExportCancel cancel) {
    if (cancel && cancel())
        return refused("browse.canceled");
    if (ltp::nid_type(nid) != ltp::kNidTypeNormalMessage)
        return refused("export.normal_message");
    auto named = load_item_name_map(index, blocks);
    if (!named.ok())
        return named.error();
    SubsetOptions options;
    options.spool = &spool;
    options.workspace_budget = kExportMetadataBytes;
    options.max_notes = 1;
    options.max_embedded_depth = kExportEmbeddedDepth;
    auto extracted = extract_item(index, blocks, nid, options);
    if (cancel && cancel())
        return refused("browse.canceled");
    if (!extracted.ok())
        return extracted.error();
    auto raw = extracted.take();
    if (raw.fatal_io)
        return *raw.fatal_io;
    if (raw.workspace_error)
        return *raw.workspace_error;
    if (spool.io_error())
        return *spool.io_error();
    if (raw.messages.size() != 1 || raw.capped || raw.messages_without_pc ||
        raw.recipient_table_failures || raw.attachment_table_failures ||
        raw.attachment_pc_failures || raw.subnode_walk_failures || raw.subnode_walks_incomplete ||
        raw.row_index_walks_incomplete || raw.matrix_short_blocks || raw.rows_without_cells ||
        !raw.messages[0].subnodes_complete)
        return refused("export.incomplete_structure");
    ExportContentBudget budget;
    if (!budget.add_message(raw.messages[0]))
        return refused("export.content_limit");
    MessageExportView view{std::move(raw)};
    view.logical_bytes = budget.used();
    return view;
}

bool ExportContentBudget::add_message(const SubsetMessage& message, unsigned depth) {
    if (depth > kExportEmbeddedDepth)
        return false;
    auto add_values = [&](const auto& values) {
        for (const auto& value : values)
            if (!add(value.byte_count()))
                return false;
        return true;
    };
    if (!add_values(message.values))
        return false;
    for (const auto& row : message.recipients)
        if (!add_values(row.values))
            return false;
    for (const auto& a : message.attachments) {
        // Object-form data lives outside the attachment property list.
        if (a.object_data_read && !add(object_payload_size(a)))
            return false;
        if (!add_values(a.values) || !add_values(a.row_values) ||
            (a.embedded_read && !add_message(a.embedded, depth + 1)))
            return false;
    }
    return true;
}
} // namespace openmailstudio::msg
