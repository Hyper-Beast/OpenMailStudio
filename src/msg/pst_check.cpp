#include "openmailstudio/msg/pst_check.h"

#include "openmailstudio/msg/pst_consistency.h"
#include "openmailstudio/ndb/probe.h"

#include "recovery_check.h"

namespace openmailstudio::msg {
util::Status check_existing_pst(const util::FileReader& file, const BrowseCancel& cancel,
                                const std::function<void(const char*)>& progress) {
    auto report = [](const auto& result, const char* field) -> util::Status {
        if (!result.ok())
            return result.error();
        const auto& value = result.value();
        if (value.refusal)
            return *value.refusal;
        if (value.clean)
            return {};
        if (value.failures.empty())
            return util::make_error(util::ErrorKind::kBadField, field, 0);
        const auto& first = value.failures.front();
        return util::make_error(util::ErrorKind::kBadField, first.field, first.offset, first.value);
    };
    const char* phase = "blocks";
    auto next = std::chrono::steady_clock::time_point{};
    BrowseCancel checkpoint = [&] {
        const auto now = std::chrono::steady_clock::now();
        if (progress && now >= next) {
            progress(phase);
            next = now + std::chrono::seconds(2);
        }
        return cancel && cancel();
    };
    {
        ndb::ProbeOptions options;
        options.workspace_budget = kBrowseIndexBudget;
        options.bounded_mailbox_counts = true;
        options.verify_pst_allocation = true;
        auto probed = pst_pass(checkpoint, [&] { return ndb::probe_file(file, options); });
        auto status = report(probed, "pst_check.blocks");
        if (!status.ok())
            return status;
    }
    phase = "tables";
    next = {};
    if (checkpoint())
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    ltp::LtpReadOptions options;
    options.index_workspace_budget = kBrowseIndexBudget;
    options.bounded_mailbox_counts = true;
    options.scan_blocks = false;
    options.cancel = checkpoint;
    auto read = ltp::read_ltp(file, options);
    if (checkpoint())
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    auto status = report(read, "pst_check.tables");
    if (!status.ok())
        return status;
    phase = "references";
    next = {};
    // Existing Outlook stores can retain deleted row slots and spare allocation.
    return pst_pass(checkpoint, [&] { return verify_pst_consistency(file, read.value(), false); });
}

util::Status verify_recovered_item(const ltp::LtpReadReport& census, ltp::BlockSource& blocks,
                                   uint32_t nid, const std::shared_ptr<util::Workspace>& resources,
                                   const std::map<std::string, uint64_t>& expected) {
    util::ValueSpool spool(resources);
    SubsetOptions options;
    options.spool = &spool;
    options.workspace = resources;
    options.workspace_budget = std::max<uint64_t>(512ull << 20, resources->memory->limit());
    auto extracted = extract_item(census, blocks, nid, options);
    if (!extracted.ok())
        return extracted.error();
    const auto& raw = extracted.value();
    if (raw.fatal_io)
        return *raw.fatal_io;
    if (raw.workspace_error)
        return *raw.workspace_error;
    if (spool.io_error())
        return *spool.io_error();
    auto matches = [&](const char* key, uint64_t value) {
        auto it = expected.find(key);
        return it != expected.end() && it->second == value;
    };
    if (!complete_recovery_item(raw) || raw.messages.front().nid != nid || raw.messages_read != 1 ||
        raw.capped || raw.messages_without_pc || raw.recipient_table_failures ||
        raw.attachment_table_failures || raw.attachment_pc_failures || raw.subnode_walk_failures ||
        raw.subnode_walks_incomplete || raw.row_index_walks_incomplete || raw.matrix_short_blocks ||
        raw.rows_without_cells || !matches("recipients", raw.recipients_read) ||
        !matches("attachments", raw.attachments_read) ||
        !matches("embedded", raw.attachments_embedded) ||
        !matches("opaque", raw.attachments_opaque) || !matches("payload_bytes", raw.payload_bytes))
        return util::make_error(util::ErrorKind::kBadField, "population", 0, nid);
    return verify_attachment_metadata(raw.messages.front());
}
} // namespace openmailstudio::msg
