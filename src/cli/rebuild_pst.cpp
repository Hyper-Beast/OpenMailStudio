#include "rebuild_pst.h"

#include <chrono>
#include <set>
#include <windows.h>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/msg/emit.h"
#include "openmailstudio/msg/pst_check.h"
#include "openmailstudio/msg/pst_consistency.h"
#include "openmailstudio/util/mailbox_limits.h"
#include "openmailstudio/writer/staged_plan.h"
#include "openmailstudio/writer/recovered_attachments.h"

#include "recovery_tree.h"
#include "../msg/recovery_check.h"

namespace openmailstudio::cli {
namespace {
class CheckedBlocks final : public ltp::BlockSource {
  public:
    CheckedBlocks(ltp::BlockSource& source, const msg::BrowseCancel& stop)
        : source_(source), stop_(stop) {}
    util::Result<ltp::BlockBytes> block(uint64_t bid) override {
        if (stop_())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        return source_.block(bid);
    }

  private:
    ltp::BlockSource& source_;
    const msg::BrowseCancel& stop_;
};

util::Status verify_image(const util::FileReader& file, uint64_t size, size_t names,
                          const msg::BrowseSession& source, const std::vector<RecoveryBranch>& tree,
                          const writer::StagingJournal& journal,
                          const std::shared_ptr<util::Workspace>& resources,
                          const msg::BrowseCancel& checkpoint) {
    auto read = msg::pst_pass(checkpoint,
                              [&] { return msg::verify_generated_pst(file, size, 8ull << 30); });
    if (!read.ok())
        return read.error();
    const auto& census = read.value();
    auto mismatch = [](const char* field, uint64_t nid) {
        return util::make_error(util::ErrorKind::kBadField, field, 0, nid);
    };
    // When the source map was lost, writer::name_id_properties emits exactly
    // one scaffold entry. No unresolved source IDs are attached to this entry.
    if (!names && source.recovery()->mode != ltp::RecoveryMode::strict)
        names = 1;
    if (census.named_properties != names)
        return mismatch("registry", names);
    std::map<uint64_t, const ltp::LtpFolder*> folders;
    uint64_t messages = 0;
    for (const auto& f : census.folders) {
        folders.emplace(f.nid, &f);
        messages += f.parent_messages;
    }
    if (messages != source.recovery()->confirmed)
        return mismatch("messages", messages);
    ndb::BlockReadCounters counters;
    ndb::FailureLog failures(1);
    ltp::FileBlockSource raw(file, census.profile, census.bbt_index, counters, failures);
    CheckedBlocks blocks(raw, checkpoint);
    // Replay the same post-order and deterministic allocation, one record at a time.
    size_t record = 0;
    uint32_t index = 65536;
    for (auto it = tree.rbegin(); it != tree.rend(); ++it) {
        const auto& s = it->folder;
        const auto folder = folders.find(s.nid);
        if (folder == folders.end())
            return mismatch("folder", s.nid);
        const auto& f = *folder->second;
        auto matches = [](const auto& values, const char* key, uint64_t value) {
            auto pos = values.find(key);
            return pos != values.end() && pos->second == value;
        };
        if (f.parent != s.parent_nid || f.children != it->children.size() ||
            f.messages != s.content_count || f.parent_messages != s.content_count || f.associated ||
            f.parent_associated)
            return mismatch("ownership", s.nid);
        if (it->source && it->source->normal) {
            auto ids = source.recovery_items(it->source->nid);
            if (!ids.ok())
                return ids.error();
            for (auto nid : ids.value()) {
                if (checkpoint())
                    return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
                auto plan = writer::read_staged_plan(journal, record++, resources);
                if (!plan.ok())
                    return plan.error();
                const auto& details = plan.value().details;
                const auto& c = details.counters;
                const auto output =
                    static_cast<uint32_t>(ltp::make_nid(++index, ltp::kNidTypeNormalMessage));
                auto node = census.nodes.node(output);
                if (!node.ok() || node.value().nid_parent != s.nid || !details.row ||
                    details.row->row_id != output || !matches(c, "source", nid) ||
                    !matches(c, "source_parent", it->source->nid) ||
                    !matches(c, "output", output) || !matches(c, "output_parent", s.nid))
                    return mismatch("mapping", output);
                auto item = msg::verify_recovered_item(census, blocks, output, resources, c);
                if (checkpoint())
                    return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
                if (!item.ok())
                    return item;
                if (failures.total())
                    return mismatch("block", output);
            }
        }
        auto plan = writer::read_staged_plan(journal, record++, resources);
        if (!plan.ok())
            return plan.error();
        const auto& c = plan.value().details.counters;
        if (!matches(c, "source", it->source ? it->source->nid : 0) ||
            !matches(c, "output", f.nid) || !matches(c, "output_parent", f.parent) ||
            !matches(c, "messages", f.messages) || !matches(c, "unread", s.unread_count) ||
            !matches(c, "children", f.children))
            return mismatch("folder_record", f.nid);
    }
    if (record + 1 != journal.records().size())
        return mismatch("records", record);
    return {};
}

// Both reading staged records and emitting the final image can take minutes.
// Observe real I/O, including the metadata pass before the first output write.
class CheckedFile final : public util::RandomAccessFile {
  public:
    CheckedFile(util::RandomAccessFile& file, const msg::BrowseCancel& check, uint64_t limit)
        : file_(file), check_(check), limit_(limit) {}
    uint64_t size() const override { return file_.size(); }
    util::Status read_at(uint64_t at, uint8_t* out, size_t n) const override {
        if (check_())
            return stopped();
        return file_.read_at(at, out, n);
    }
    util::Result<size_t> write_some(uint64_t at, util::ByteView data) override {
        if (check_())
            return stopped();
        if (at > limit_ || data.size() > limit_ - at)
            return full();
        return file_.write_some(at, data);
    }
    util::Status resize(uint64_t n) override {
        if (check_())
            return stopped();
        if (n > limit_)
            return full();
        return file_.resize(n);
    }
    util::Status flush() override {
        if (check_())
            return stopped();
        return file_.flush();
    }

  private:
    static util::DataError stopped() {
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    }
    static util::DataError full() {
        return util::make_error(util::ErrorKind::kUnsupported, "export.output_limit", 0);
    }
    util::RandomAccessFile& file_;
    const msg::BrowseCancel& check_;
    uint64_t limit_;
};
} // namespace

util::Status rebuild_pst(msg::BrowseSession& source, util::RandomAccessFile& data,
                         util::RandomAccessFile& log, util::RandomAccessFile& image,
                         const std::wstring& scratch, msg::BrowseCancel cancel,
                         const RebuildProgress& progress, const OpenCandidate& open_candidate) {
    auto refuse = [](const char* field) {
        return util::make_error(util::ErrorKind::kUnsupported, field, 0);
    };
    auto names = source.recovery_names();
    if (!names.ok())
        return names.error();
    auto registry = msg::EmitRegistry::build(names.take());
    if (!registry.ok())
        return registry.error();
    uint32_t folderIndex = 1027, itemIndex = 65536;
    auto tree = recovery_tree(source.folders(), folderIndex);
    uint64_t completed = 0, total = 0;
    for (const auto& b : tree)
        if (b.source)
            total += b.source->normal;
    if (!total)
        return refuse("recovery.no_messages");
    const auto records_needed = 1 + total + tree.size();
    if (records_needed > util::mailbox_limits::nodes)
        return refuse("recovery.record_limit");
    if (progress && total)
        progress(0, total);
    auto next = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    msg::BrowseCancel checkpoint = [&] {
        // A synchronous read-back pass may still be draining after cancellation.
        // Keep the host's deadline alive until the pinned reader can be closed.
        if (progress && std::chrono::steady_clock::now() >= next) {
            progress(completed, total);
            next = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        }
        return cancel && cancel();
    };
    CheckedFile staged(data, checkpoint, UINT64_MAX),
        target(image, checkpoint, util::mailbox_limits::pst_output);
    uint64_t cache = std::min<uint64_t>(
        512ull << 20, util::automatic_memory_limit(util::available_physical_memory()));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job{};
    if (QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &job, sizeof(job),
                                  nullptr) &&
        (job.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY))
        // The source BBT stays available for cancellation/retry, and the writer
        // needs space outside the managed pool for generated blocks and layout.
        cache = std::min<uint64_t>(cache, job.ProcessMemoryLimit / 3);
    auto resources = std::make_shared<util::Workspace>(scratch, cache);
    resources->monitor_pressure = true;
    auto opened =
        writer::StagingJournal::create(staged, log, {}, static_cast<size_t>(records_needed));
    if (!opened.ok())
        return opened.error();
    auto journal = opened.take();
    auto stage = [&](const writer::StorePlan& plan, writer::StagedDetails details) {
        util::Sha256Digest key{};
        const auto i = journal.records().size() + 1;
        std::memcpy(key.data(), &i, sizeof i);
        return writer::stage_plan(journal, key, writer::StagedOutcome::kConverted, plan, details,
                                  {}, resources);
    };
    std::vector<writer::FolderSummary> roots;
    // Post-order ensures the parent hierarchy table receives its children's final counts.
    for (auto it = tree.rbegin(); it != tree.rend(); ++it) {
        if (checkpoint())
            return refuse("browse.canceled");
        writer::FolderPlanRequest f;
        f.workspace = resources;
        auto& s = it->folder;
        for (auto ch : it->children)
            f.children.push_back(tree[ch].folder);
        s.has_subfolders = !f.children.empty();
        std::vector<size_t> records;
        std::span<const uint32_t> ids;
        if (it->source && it->source->normal) {
            auto found = source.recovery_items(it->source->nid);
            if (!found.ok())
                return found.error();
            ids = found.value();
            if (ids.size() != it->source->normal)
                return refuse("recovery.folder_changed");
        }
        for (auto nid : ids) {
            if (checkpoint())
                return refuse("browse.canceled");
            util::ValueSpool spool(resources);
            writer::RecoveredAttachments originals;
            auto view = source.recovered_item(nid, spool, checkpoint, &originals);
            if (!view.ok())
                return view.error();
            auto content = msg::recovery_content(view.value().raw.messages.at(0), registry.value());
            if (!content.ok())
                return content.error();
            const auto output =
                static_cast<uint32_t>(ltp::make_nid(++itemIndex, ltp::kNidTypeNormalMessage));
            auto plan = writer::build_item_plan(content.value(), output, s.nid,
                                                registry.value().entries().size(), resources,
                                                false, &originals);
            if (!plan.ok())
                return plan.error();
            auto p = plan.take();
            if (p.content.report.values_dropped)
                return refuse("recovery.property_loss");
            const auto& raw = view.value().raw;
            const auto& written = p.content.report;
            const auto& nodes = p.content.plan.nodes;
            if (raw.messages.front().nid != nid || nodes.size() != 1 ||
                nodes.front().nid != output || nodes.front().nid_parent != s.nid ||
                p.row.row_id != output || written.messages != 1 + raw.attachments_embedded ||
                written.recipients != raw.recipients_read ||
                written.attachments != raw.attachments_read ||
                written.embedded_messages != raw.attachments_embedded ||
                written.opaque_objects != raw.attachments_opaque ||
                written.attachment_bytes != raw.payload_bytes)
                return refuse("recovery.item_mismatch");
            // Keep the source expectations on disk with each item, not in a
            // second mailbox-sized in-memory index. No mail content or names.
            writer::StagedDetails details;
            details.counters = {{"source", nid},
                                {"source_parent", it->source->nid},
                                {"output", output},
                                {"output_parent", s.nid},
                                {"recipients", raw.recipients_read},
                                {"attachments", raw.attachments_read},
                                {"embedded", raw.attachments_embedded},
                                {"opaque", raw.attachments_opaque},
                                {"payload_bytes", raw.payload_bytes}};
            details.row = std::move(p.row);
            records.push_back(journal.records().size());
            auto ok = stage(p.content.plan, std::move(details));
            if (!ok.ok())
                return ok;
            ++s.content_count;
            ++completed;
            if (progress)
                progress(completed, total);
            if (p.unread)
                ++s.unread_count;
        }
        writer::StagedRows rows(journal, std::move(records), resources);
        if (it->source && !it->source->recovery_class.empty()) {
            f.properties.push_back({0x3613, 0x001f, it->source->recovery_class});
            auto summary = writer::reconcile_folder_summary(s, f.properties, false);
            if (!summary.ok())
                return summary.error();
            s = summary.take();
        }
        f.folder = s;
        f.normal_rows = &rows;
        auto plan = writer::build_folder_plan(f, registry.value().entries().size());
        if (!plan.ok())
            return plan.error();
        writer::StagedDetails folder;
        folder.counters = {{"source", it->source ? it->source->nid : 0},
                           {"output", s.nid},
                           {"output_parent", s.parent_nid},
                           {"messages", s.content_count},
                           {"unread", s.unread_count},
                           {"children", f.children.size()}};
        auto ok = stage(plan.value().plan, std::move(folder));
        if (!ok.ok())
            return ok;
        if (it->parent == SIZE_MAX)
            roots.push_back(s);
    }
    std::reverse(roots.begin(), roots.end());
    if (roots.empty())
        return refuse("recovery.no_messages");
    if (completed != total || !source.recovery() || completed != source.recovery()->confirmed)
        return refuse("recovery.folder_changed");
    auto scaffold = writer::build_scaffold_plan(registry.value().entries(), roots, folderIndex,
                                                itemIndex, 32768, resources);
    if (!scaffold.ok())
        return scaffold.error();
    auto ok = stage(scaffold.value().plan, {});
    if (!ok.ok())
        return ok;
    if (cancel && cancel())
        return refuse("browse.canceled");
    writer::StagedAssemblyOptions options;
    options.workspace = resources;
    // Allocate each recovered stream extent separately. A repeated body chunk in
    // the acceptance corpus otherwise appears twice in the same XBLOCK; classic
    // Outlook failed to read the following extent although libpff read it.
    options.sharing_entries = 0;
    auto assembled = writer::assemble_staged(journal, target, options);
    if (!assembled.ok())
        return assembled.error();
    auto flushed = target.flush();
    if (!flushed.ok())
        return flushed;
    auto reader = open_candidate();
    if (!reader.ok())
        return reader.error();
    auto verified = verify_image(reader.value(), assembled.value().file_bytes,
                                 registry.value().entries().size(), source, tree, journal,
                                 resources, checkpoint);
    if (!verified.ok()) {
        auto error = verified.error();
        if (error.kind != util::ErrorKind::kIo && error.field != "browse.canceled")
            error.field = "recovery.verify_" + error.field;
        return error;
    }
    return source.check_source();
}
} // namespace openmailstudio::cli
