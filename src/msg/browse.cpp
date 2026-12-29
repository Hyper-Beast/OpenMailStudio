#include "openmailstudio/msg/pst_check.h"
#include "openmailstudio/util/win32_path.h"

#include "browse_impl.h"
#include "eml_address_resolution.h"
#include "export_content_budget.h"
#include "item_name_map.h"
#include "msg_contents_revision.h"
#include "recovery_check.h"
#include "recovery_embedded.h"

namespace openmailstudio::msg {
BrowseSession::BrowseSession(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
BrowseSession::~BrowseSession() = default;
void BrowseSession::worker_memory_budget(uint64_t bytes) {
    const auto budget = viewer_limits::sort_key_budget(bytes);
    if (impl_->list.textBytes > budget)
        impl_->list = {};
    impl_->metrics.sort_key_budget = budget;
}
Status BrowseSession::check_item(uint32_t nid) const {
    if ((impl_->recovered || impl_->preview) && !impl_->recovery_visible.contains(nid))
        return failure(impl_->recovered ? "recovery.not_confirmed" : "recovery.not_visible");
    return check_source();
}
bool BrowseSession::is_pst() const {
    return impl_->index.profile == ndb::FileProfile::kPst &&
           impl_->index.header.w_magic_client == std::array<uint8_t, 2>{'S', 'M'};
}
bool BrowseSession::can_export_msg() const {
    return is_pst() || impl_->index.header.w_magic_client == std::array<uint8_t, 2>{'S', 'O'};
}
const std::string& BrowseSession::snapshot() const {
    return impl_->digest;
}
const std::vector<BrowseFolder>& BrowseSession::folders() const {
    return impl_->folders;
}
const BrowseMetrics& BrowseSession::metrics() const {
    return impl_->metrics;
}
void BrowseSession::decode_threads(unsigned count) {
    count = std::clamp(count, 1u, 8u);
    if (impl_->decode_threads == count)
        return;
    // Worker commands run between search steps; no jobs outlive a step.
    impl_->decoder.reset();
    impl_->decode_threads = count;
}
Status BrowseSession::check_pst(BrowseCancel cancel,
                                const std::function<void(const char*)>& progress) const {
    if (!is_pst() || index_preview() || recovery())
        return util::make_error(ErrorKind::kUnsupported, "pst_check.session", 0);
    if (impl_->index.header.b_crypt_method)
        return util::make_error(ErrorKind::kUnsupported, "pst_check.permute", 0);
    auto stable = check_source();
    if (!stable.ok())
        return stable;
    auto result = check_existing_pst(impl_->file, cancel, progress);
    stable = check_source();
    return stable.ok() ? result : stable;
}
Status BrowseSession::check_source() const {
    auto identity = impl_->file.identity();
    if (!identity.ok())
        return identity.error();
    const auto& expected = impl_->identity;
    const auto& actual = identity.value();
    if (!actual.same_file(expected) || actual.size != expected.size ||
        actual.last_write != expected.last_write)
        return failure("browse.source_changed");
    return {};
}
Result<std::unique_ptr<BrowseSession>>
BrowseSession::open(const std::wstring& path, BrowseCancel cancel, BrowseOpenProgress progress,
                    bool auto_preview, const ltp::RecoveryProgress& preview_progress) {
    return open_impl(path, std::move(cancel), std::move(progress), false, preview_progress,
                     auto_preview);
}
Result<std::unique_ptr<BrowseSession>>
BrowseSession::recover(const std::wstring& path, BrowseCancel cancel, BrowseOpenProgress progress,
                       const ltp::RecoveryProgress& recovery_progress,
                       ltp::RecoveryOptions options) {
    return open_impl(path, std::move(cancel), std::move(progress), true, recovery_progress, false,
                     options);
}
const ltp::RecoveryEvidence* BrowseSession::recovery() const {
    return impl_->recovered ? &*impl_->recovered : nullptr;
}
Result<std::string> BrowseSession::recovery_subject(size_t position, BrowseCancel cancel) {
    if (!recovery() || position >= recovery()->review.size())
        return failure("browse.page_offset");
    // Only a listed diagnostic may expose a subject. A skipped message is
    // never inserted in recovery_visible or made eligible for normal export.
    auto preview = impl_->read_item(recovery()->review[position].nid, false, cancel);
    if (canceled(cancel))
        return failure("browse.canceled");
    if (!preview.ok()) {
        if (preview.error().kind == ErrorKind::kIo)
            return preview.error();
        return std::string{};
    }
    auto subject = preview.take().subject;
    if (subject.size() > 256) {
        size_t end = 256;
        while (end && (static_cast<unsigned char>(subject[end]) & 0xc0) == 0x80)
            --end;
        subject.resize(end);
        subject += "…";
    }
    return subject;
}
const BrowseIndexPreview* BrowseSession::index_preview() const {
    return impl_->preview ? &*impl_->preview : nullptr;
}
Result<std::span<const uint32_t>> BrowseSession::recovery_items(uint32_t folder) const {
    if (!recovery())
        return failure("recovery.session");
    const auto it = impl_->items.find({folder, false});
    if (it == impl_->items.end())
        return failure("recovery.folder_changed", folder);
    return std::span<const uint32_t>(it->second);
}
static Result<std::vector<writer::NamedProperty>>
recovery_registry_names(const ltp::NameIdMap& map) {
    std::vector<writer::NamedProperty> result;
    std::set<std::tuple<std::vector<uint8_t>, bool, std::u16string, uint32_t>> seen;
    std::set<uint16_t> ids;
    for (const auto& e : map.entries) {
        if (!ids.insert(e.npid).second)
            return failure("mailbox.named_identity", e.npid);
        if (!seen.emplace(e.guid, e.name_is_string, e.name_is_string ? e.name : std::u16string{},
                          e.name_is_string ? 0 : e.numeric_name)
                 .second)
            continue;
        result.push_back({e.name, e.name_is_string, e.numeric_name, e.guid});
    }
    return result;
}
Result<std::vector<writer::NamedProperty>> BrowseSession::recovery_names() const {
    if (!recovery())
        return failure("recovery.session");
    return recovery_registry_names(impl_->index.name_id_map);
}
// A missing or interrupted contents table is not evidence that an individual
// message was deleted. Only compare with a fully readable RowIndex.
static std::optional<std::set<uint32_t>> recovery_rows(const ltp::LtpReadReport& index,
                                                       ltp::BlockSource& blocks, uint32_t parent,
                                                       const BrowseCancel& cancel) {
    auto ref = index.nodes.sibling(parent, ltp::kNidTypeContentsTable);
    if (!ref.ok())
        return {};
    ltp::NodeHeap heap;
    ltp::LtpHeapCounters heaps;
    ltp::DataTreeCounters trees;
    ndb::FailureLog failures(0);
    std::map<std::string, uint64_t> errors;
    util::ByteBudget budget(kBrowseNodeBudget);
    auto opened = ltp::open_node(blocks, index.profile, ref.value().nid, ref.value().bid_data, heap,
                                 heaps, trees, errors, nullptr, failures, &budget);
    if (opened != ltp::NodeOpen::kOk || !heap.page_map_ok || !heap.source ||
        heap.header.b_client_sig != ltp::kClientSigTc)
        return {};
    auto table = ltp::read_tc(heap.header, *heap.source);
    if (!table.ok())
        return {};
    std::set<uint32_t> rows;
    std::vector<bool> positions;
    ltp::BthStats bth;
    auto walked = ltp::walk_tc_row_index(
        table.value(), index.profile, *heap.source,
        [&](const ltp::TcRowId& row) {
            // walk_tc_row_index already bounds row_index by kTcMaxRows.
            if (row.row_index >= positions.size())
                positions.resize(row.row_index + 1);
            if (canceled(cancel) || rows.size() >= util::mailbox_limits::nodes ||
                ltp::nid_type(row.row_id) != ltp::kNidTypeNormalMessage ||
                positions[row.row_index] || !rows.insert(row.row_id).second)
                return false;
            positions[row.row_index] = true;
            return true;
        },
        bth, failures);
    // A false callback ends a BTH walk successfully. Never treat a prefix
    // as the whole listing, or an empty index as evidence against a populated
    // Row Matrix ([MS-PST] 2.3.4.1, 2.3.4.3, 2.4.4.5.2).
    if (!walked.ok() || bth.stopped_early || bth.skipped_records || bth.trailing_bytes ||
        failures.total() || budget.error() || bth.leaf_records != rows.size() ||
        rows.empty() != (table.value().info.hnid_rows == 0))
        return {};
    return rows;
}
// The partial projection has no attachment or recipient tables. Use a new report
// so an unreadable stream can never become a fabricated empty attachment.
static Result<MessageExportView> recover_body(ltp::LtpReadReport& index, ltp::BlockSource& blocks,
                                              uint32_t nid, util::ValueSpool& spool,
                                              const BrowseCancel& cancel) {
    SubsetOptions options;
    options.spool = &spool;
    options.workspace_budget = kExportMetadataBytes;
    options.max_notes = 1;
    options.max_embedded_depth = kExportEmbeddedDepth;
    auto raw = extract_item(index, blocks, nid, options);
    if (!raw.ok())
        return raw.error();
    const auto& report = raw.value();
    if (report.fatal_io)
        return *report.fatal_io;
    if (spool.io_error())
        return *spool.io_error();
    if (canceled(cancel))
        return failure("browse.canceled");
    if (report.workspace_error || report.capped || report.messages.size() != 1 ||
        !report.messages.front().pc_read || report.messages.front().nid != nid)
        return failure("recovery.not_confirmed", nid);
    MessageExportView result;
    auto& item = result.raw.messages.emplace_back();
    item.nid = nid;
    item.pc_read = true;
    item.subnodes_complete = true;
    bool body = false;
    for (auto& v : raw.value().messages.front().values) {
        if (!v.readable || v.absent || v.named || v.prop_type == 0x000d)
            continue;
        const bool text = v.prop_type == 0x001f || v.prop_type == 0x001e;
        const bool content = (v.prop_id == 0x1000 && text) ||
                             (v.prop_id == 0x1013 && (v.prop_type == 0x0102 || text));
        if (content)
            body |= v.byte_count() > 0;
        else if (!(v.prop_id == 0x001a || v.prop_id == 0x0037 || v.prop_id == 0x0039 ||
                   v.prop_id == 0x007d || v.prop_id == 0x0c1a || v.prop_id == 0x0c1e ||
                   v.prop_id == 0x0c1f || v.prop_id == 0x0e06 || v.prop_id == 0x0e07 ||
                   v.prop_id == 0x1035 || v.prop_id == 0x3fde || v.prop_id == 0x3ffd ||
                   v.prop_id == 0x5d01))
            continue;
        item.values.push_back(std::move(v));
    }
    ExportContentBudget budget;
    if (!body || !budget.add_message(item))
        return failure("recovery.not_confirmed", nid);
    result.logical_bytes = budget.used();
    return result;
}
Result<MessageExportView> BrowseSession::recovered_item(uint32_t nid, util::ValueSpool& spool,
                                                        BrowseCancel cancel,
                                                        writer::RecoveredAttachments* originals) {
    if (originals)
        *originals = {};
    if (!recovery())
        return failure("recovery.session");
    if (!impl_->recovery_visible.contains(nid))
        return failure("recovery.not_confirmed");
    auto valid = check_source();
    if (!valid.ok())
        return valid.error();
    ndb::FailureLog failures(0);
    ndb::BlockReadCounters counters;
    ltp::RecoveryBlocks blocks(impl_->file, impl_->index, counters, failures, impl_->corrections);
    if (impl_->recovery_partial.contains(nid))
        return recover_body(impl_->index, blocks, nid, spool, cancel);
    auto view = read_export_view(impl_->index, blocks, nid, spool, cancel);
    if (!view.ok())
        return view.error();
    if (failures.total())
        return failure("recovery.block");
    if (!complete_recovery_item(view.value().raw))
        return failure("recovery.not_confirmed", nid);
    if (originals && is_pst() && view.value().raw.attachments_embedded) {
        auto status =
            preserve_embedded(impl_->index, blocks, failures, view.value().raw.messages.front(),
                              *originals, cancel, recovery()->mode == ltp::RecoveryMode::deep);
        if (!status.ok())
            return status.error();
    }
    return view;
}
Result<std::unique_ptr<BrowseSession>>
BrowseSession::open_impl(const std::wstring& path, BrowseCancel cancel, BrowseOpenProgress progress,
                         bool recoveryMode, const ltp::RecoveryProgress& recovery_progress,
                         bool auto_preview, ltp::RecoveryOptions recovery_options) {
    const bool advanced = recoveryMode && recovery_options.mode != ltp::RecoveryMode::strict;
    const bool deleted = recovery_options.mode == ltp::RecoveryMode::deleted;
    ltp::RecoveryCandidates candidates;
    auto state = std::make_unique<Impl>();
    auto file = util::FileReader::open_stable(util::win32_path(path));
    if (!file.ok())
        return file.error();
    state->file = file.take();
    auto identity = state->file.identity();
    if (!identity.ok())
        return identity.error();
    state->identity = identity.value();
    std::vector<uint8_t> header(
        static_cast<size_t>(std::min(state->file.size(), ndb::kHeaderSize)));
    auto io = state->file.read_at(0, header.data(), header.size());
    if (!io.ok())
        return io.error();
    // [MS-PST] 2.2.2.1: identify the common prefix before interpreting a Unicode CRC.
    const util::ByteView prefix(header.data(), header.size());
    const auto magic = prefix.u32(ndb::kDwMagicOffset);
    if (!advanced && magic.ok() && magic.value() != ndb::kDwMagicValue)
        return util::make_error(ErrorKind::kUnsupported, "HEADER.dwMagic", ndb::kDwMagicOffset,
                                magic.value());
    const auto version = prefix.u16(ndb::kWVerOffset);
    if (version.ok() && (version.value() < ndb::kMinUnicodeVer || version.value() == ndb::kWipVer))
        return util::make_error(ErrorKind::kUnsupported, "HEADER.wVer", ndb::kWVerOffset,
                                version.value());
    auto crc = ndb::verify_header_crcs(prefix);
    if (!crc.ok())
        return crc.error();
    if (!advanced && (!crc.value().partial_ok || !crc.value().full_ok))
        return util::make_error(ErrorKind::kBadCrc, "browse.header_crc", 0);
    auto snapshot = browse_snapshot(state->file, cancel, progress);
    if (!snapshot.ok())
        return snapshot.error();
    state->digest = snapshot.take();
    if (progress)
        progress(0, 0);
    cancel = [stop = std::move(cancel), progress,
              next = std::chrono::steady_clock::now() + std::chrono::seconds(2)]() mutable {
        if (stop && stop())
            return true;
        if (progress && std::chrono::steady_clock::now() >= next) {
            progress(0, 0);
            next = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        }
        return false;
    };
    ltp::LtpReadOptions options;
    options.cancel = [&] { return cancel(); };
    options.indices_only = true;
    options.allow_permuted_pst = true;
    options.index_workspace_budget = kBrowseIndexBudget;
    options.bounded_mailbox_counts = true;
    if (recoveryMode)
        state->recovered.emplace().mode = recovery_options.mode;
    auto indexed = advanced       ? ltp::scan_recovery_index(state->file, prefix, *state->recovered,
                                                             candidates, cancel, recovery_progress)
                   : recoveryMode ? ltp::recover_pst_index(state->file, prefix, *state->recovered,
                                                           cancel, recovery_progress)
                                  : ltp::read_ltp(state->file, options);
    if (auto_preview) {
        const auto h = ndb::decode_header(prefix);
        const bool eligible = h.ok() && h.value().w_ver == 23 &&
                              h.value().w_magic_client == std::array<uint8_t, 2>{'S', 'M'} &&
                              ndb::validate_header_refusals(h.value(), true).ok();
        // Only retry structural index failures. Reuse the pinned handle and digest;
        // discard even a partly built normal index before allocating the replacement.
        const bool damaged =
            indexed.ok()
                ? !indexed.value().refusal && indexed.value().profile == ndb::FileProfile::kPst &&
                      (!indexed.value().clean ||
                       indexed.value().header.root.ib_file_eof != state->file.size())
                : indexed.error().kind == ErrorKind::kBadField ||
                      indexed.error().kind == ErrorKind::kBadCrc ||
                      indexed.error().kind == ErrorKind::kBadSignature ||
                      indexed.error().kind == ErrorKind::kTruncated ||
                      indexed.error().field == "BTPAGE.pageTrailer";
        if (eligible && damaged) {
            if (cancel())
                return failure("browse.canceled");
            auto& preview = state->preview.emplace();
            if (!indexed.ok()) {
                preview.field = indexed.error().field;
                preview.offset = indexed.error().offset;
            } else if (!indexed.value().failures.empty()) {
                preview.field = indexed.value().failures.front().field;
                preview.offset = indexed.value().failures.front().offset;
            } else if (indexed.value().header.root.ib_file_eof != state->file.size()) {
                preview.field = "ROOT.ibFileEof";
                preview.offset = ndb::kRootOffset + ndb::kRootIbFileEofOffset;
            } else
                preview.field = "NBTENTRY.nid";
            indexed = failure("browse.index");
            indexed = ltp::recover_pst_index(state->file, prefix, preview.index, cancel,
                                             recovery_progress, ltp::BlockVerification::on_access);
        }
    }
    if (!indexed.ok())
        return indexed.error();
    state->index = indexed.take();
    if (state->index.refusal)
        return *state->index.refusal;
    if (state->index.header.w_magic_client == std::array<uint8_t, 2>{'S', 'M'} &&
        state->index.profile != ndb::FileProfile::kPst)
        return util::make_error(ErrorKind::kUnsupported, "browse.pst_profile", 0);
    if (!recoveryMode && !state->preview &&
        (!state->index.clean || state->index.header.root.ib_file_eof != state->file.size()))
        return failure("browse.index");
    state->metrics.index_builds = 1;
    state->metrics.index_bytes = state->index.index_workspace_bytes;
    // The LTP index allowance includes identity copies. A second conservative charge limits UI
    // keys.
    if (state->index.nodes.size() > util::mailbox_limits::nodes)
        return util::make_error(ErrorKind::kUnsupported, "browse.item_limit", 0,
                                state->index.nodes.size());
    // A PST EntryID carries its local NID; an Exchange folder EntryID carries a
    // database GUID + global counter, also present in that folder's source key.
    struct FolderMeta {
        bool hidden = false, nonmail = false, explicit_mail = false;
        uint32_t cached_role = 0;
        std::vector<uint8_t> key, entry;
        std::set<std::vector<uint8_t>> special_refs;
    };
    // In an Exchange cache the Inbox can carry the default calendar, contact,
    // journal, notes, tasks and drafts EntryIDs even when the store omits its IPM root.
    auto special_ref = [](uint16_t id) { return (id >= 0x36d0 && id <= 0x36d4) || id == 0x36d7; };
    std::map<uint32_t, FolderMeta> meta;
    std::vector<uint8_t> ipmEntry, storeKey, wastebasketEntry, sentEntry;
    // [MS-PST] 2.4.3.1 PidTagIpmWastebasketEntryId, PT_BINARY.
    constexpr uint16_t wastebasketProperty = 0x35e3;
    auto storeProperties = state->properties(
        static_cast<uint32_t>(ltp::kNidMessageStore),
        [recoveryMode](const auto& r) {
            // [MS-OXPROPS] 2.779 PidTagMailboxOwnerEntryId and MAPI PidTagIpmSentMailEntryId.
            return r.prop_id == 0x35e0 || r.prop_id == 0x0ff9 || r.prop_id == 0x35e4 ||
                   r.prop_id == 0x661b || (recoveryMode && r.prop_id == wastebasketProperty);
        },
        [&](const auto& r, ltp::ValueSource& values) -> Status {
            if (r.prop_type != 0x0102)
                return {};
            auto v = state->read_value(r, values, 0, r.prop_id == 0x661b ? kBrowseHeaderBytes : 256,
                                       cancel);
            if (v.ok() && !v.value().more) {
                if (r.prop_id == 0x661b || r.prop_id == 0x35e4) {
                    if (v.value().bytes.size() >= 20)
                        (r.prop_id == 0x661b ? state->owner_entry : sentEntry) = v.take().bytes;
                    return {};
                }
                auto& dest = r.prop_id == 0x35e0                ? ipmEntry
                             : r.prop_id == wastebasketProperty ? wastebasketEntry
                                                                : storeKey;
                dest = v.take().bytes;
            }
            return {};
        },
        cancel);
    if (canceled(cancel))
        return failure("browse.canceled");
    if (!storeProperties.ok()) {
        state->owner_entry.clear();
        sentEntry.clear();
        ipmEntry.clear();
        wastebasketEntry.clear();
    }
    for (const auto& node : state->index.nodes.entries()) {
        if (canceled(cancel))
            return failure("browse.canceled");
        const auto type = ltp::nid_type(node.nid);
        if (type == ltp::kNidTypeNormalFolder) {
            // An index reconstructed from blocks can have a synthetic root
            // for extraction. Keep it out of the visible folder map so its
            // messages are explicitly grouped under "Uncertain origin".
            if (advanced && state->recovered->reconstructed && node.nid == ltp::kNidRootFolder &&
                !node.bid_data)
                continue;
            if (state->folders.size() == util::mailbox_limits::folders)
                return util::make_error(ErrorKind::kUnsupported, "browse.folder_limit", 0,
                                        state->folders.size());
            BrowseFolder folder;
            folder.nid = static_cast<uint32_t>(node.nid);
            folder.parent = node.nid_parent;
            folder.normal = state->index.nodes.children(folder.nid, ltp::kNidTypeNormalMessage);
            folder.associated = state->index.nodes.children(folder.nid, ltp::kNidTypeAssocMessage);
            auto& m = meta[folder.nid];
            unsigned class_records = 0;
            auto read = state->properties(
                folder.nid,
                [&](const ltp::PcRecord& r) {
                    return r.prop_id == 0x3001 || r.prop_id == 0x3613 || r.prop_id == 0x10f4 ||
                           r.prop_id == 0x10f5 || r.prop_id == 0x65e0 || r.prop_id == 0x0fff ||
                           r.prop_id == 0x123a || special_ref(r.prop_id);
                },
                [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
                    const auto cap = recoveryMode && r.prop_id == 0x3613 ? kDetailHeaderBytes
                                                                         : kBrowseHeaderBytes;
                    auto bytes = state->read_value(r, values, 0, cap, cancel);
                    if (!bytes.ok())
                        return bytes.error();
                    const auto& b = bytes.value().bytes;
                    if (r.prop_id == 0x123a) {
                        if (r.prop_type == 0x0003 && b.size() == 4)
                            m.cached_role = util::ByteView(b.data(), b.size()).u32(0).value();
                        return {};
                    }
                    if (special_ref(r.prop_id)) {
                        if (r.prop_type == 0x0102 && !bytes.value().more &&
                            (b.size() == 24 || b.size() == 46))
                            m.special_refs.insert(b);
                        return {};
                    }
                    if (r.prop_id == 0x10f4 || r.prop_id == 0x10f5) {
                        if (r.prop_type == 0x000b && !b.empty())
                            m.hidden |= b.front() != 0;
                        return {};
                    }
                    if (r.prop_id == 0x65e0 || r.prop_id == 0x0fff) {
                        if (r.prop_type == 0x0102 && !bytes.value().more && b.size() <= 256)
                            (r.prop_id == 0x65e0 ? m.key : m.entry) = b;
                        return {};
                    }
                    auto name = text_value(bytes.value().bytes, r.prop_type, bytes.value().more);
                    if (r.prop_id == 0x3613) {
                        ++class_records;
                        if (name.ok()) {
                            auto cls = name.take();
                            if (recoveryMode && r.prop_type == 0x001f && !bytes.value().more &&
                                !cls.empty() && !r.value_absent)
                                folder.recovery_class = b;
                            for (auto& c : cls)
                                if (c >= 'A' && c <= 'Z')
                                    c += ('a' - 'A');
                            // No class is normal for a user-created mail folder.
                            m.nonmail = !cls.empty() && cls != "ipf.note" &&
                                        !cls.starts_with("ipf.note.") && cls != "ipf.post" &&
                                        !cls.starts_with("ipf.post.");
                            m.explicit_mail = cls == "ipf.note";
                            if (cls == "ipf.contact" || cls.starts_with("ipf.contact."))
                                folder.module = "people";
                            if (cls == "ipf.appointment" || cls.starts_with("ipf.appointment."))
                                folder.module = "calendar";
                        }
                        return {};
                    }
                    if (!name.ok())
                        return name.error();
                    folder.name = name.take();
                    if (bytes.value().more)
                        folder.state = "truncated";
                    return {};
                },
                cancel);
            if (!read.ok())
                folder.state = node.bid_data ? "corrupt" : "missing";
            if (!read.ok() || class_records != 1)
                folder.recovery_class.clear();
            state->folders.push_back(std::move(folder));
        } else if (type == ltp::kNidTypeNormalMessage || type == ltp::kNidTypeAssocMessage)
            state->items[{node.nid_parent, type == ltp::kNidTypeAssocMessage}].push_back(
                static_cast<uint32_t>(node.nid));
    }
    // Preserve orphan/cyclic folders visibly; never invent ownership from display names.
    std::map<uint32_t, uint32_t> parents;
    for (const auto& folder : state->folders)
        parents[folder.nid] = folder.parent;
    // [MS-PST] 2.4.3.2, EntryID. Require an exact provider match before
    // coalescing any source directory with the output store's built-in folder.
    uint32_t wastebasket = 0;
    if (wastebasketEntry.size() == 24 && storeKey.size() == 16 &&
        std::equal(storeKey.begin(), storeKey.end(), wastebasketEntry.begin() + 4)) {
        const util::ByteView entry(wastebasketEntry.data(), wastebasketEntry.size());
        if (entry.u32(0).value() == 0)
            wastebasket = entry.u32(20).value();
    }
    uint32_t ipm = 0;
    if (sentEntry.size() == 24 && storeKey.size() == 16 &&
        std::equal(storeKey.begin(), storeKey.end(), sentEntry.begin() + 4)) {
        const util::ByteView entry(sentEntry.data(), sentEntry.size());
        if (entry.u32(0).value() == 0 && parents.contains(entry.u32(20).value()))
            state->sent_folder = entry.u32(20).value();
    } else if (sentEntry.size() == 46) {
        for (const auto& [id, m] : meta) {
            if (m.entry != sentEntry &&
                !(m.key.size() == 22 &&
                  std::equal(m.key.begin(), m.key.end(), sentEntry.begin() + 22)))
                continue;
            if (state->sent_folder) {
                state->sent_folder = 0;
                break;
            }
            state->sent_folder = id;
        }
    }
    if (ipmEntry.size() == 24 &&
        (storeKey.empty() || (storeKey.size() == 16 && std::equal(storeKey.begin(), storeKey.end(),
                                                                  ipmEntry.begin() + 4)))) {
        auto id = util::ByteView(ipmEntry.data(), ipmEntry.size()).u32(20).value();
        if (parents.count(id))
            ipm = id;
    }
    if (!ipm && !ipmEntry.empty())
        for (const auto& [id, m] : meta) {
            if (m.entry == ipmEntry ||
                (ipmEntry.size() == 46 && m.key.size() == 22 &&
                 std::equal(m.key.begin(), m.key.end(), ipmEntry.begin() + 22))) {
                if (ipm) {
                    ipm = 0;
                    break;
                }
                ipm = id;
            }
        }
    uint32_t inbox = 0;
    for (const auto& f : state->folders) {
        const auto& m = meta.at(f.nid);
        if (!m.explicit_mail || m.hidden || m.special_refs.size() < 3 || f.state != "ok" ||
            !parents.count(f.parent) || f.parent == f.nid || f.parent == ltp::kNidRootFolder ||
            (ipm && f.parent != ipm))
            continue;
        if (inbox) {
            inbox = 0;
            break;
        } // Multiple stores or conflicting metadata: do not guess.
        inbox = f.nid;
    }
    if (!ipm && inbox)
        ipm = parents.at(inbox);
    // Exchange's cached 0x123A role is provider-specific. Require the complete
    // known layout: independently identified Inbox (5), one sibling Sync Issues
    // (14) and its three distinct Conflicts/Local/Server Failures children (13/15/16).
    // Never hide a branch from its localized name or a role number alone.
    if (inbox && meta.at(inbox).cached_role == 5) {
        uint32_t sync = 0;
        for (const auto& f : state->folders) {
            if (f.parent != ipm || meta.at(f.nid).cached_role != 14)
                continue;
            if (sync) {
                sync = 0;
                break;
            }
            sync = f.nid;
        }
        if (sync) {
            std::multiset<uint32_t> roles;
            for (const auto& f : state->folders)
                if (f.parent == sync && meta.at(f.nid).cached_role)
                    roles.insert(meta.at(f.nid).cached_role);
            if (roles == std::multiset<uint32_t>{13, 15, 16})
                meta.at(sync).hidden = true;
        }
    }
    // Cache completed paths; a deeply nested mailbox must not rewalk every ancestor
    // once per descendant. Cycles and missing parents remain explicit in the full tree.
    enum class Ancestry { visiting, valid, cycle, orphan };
    std::map<uint32_t, Ancestry> ancestry{{0, Ancestry::valid}};
    if (auto root = parents.find(ltp::kNidRootFolder);
        root != parents.end() && root->second == root->first)
        ancestry[root->first] = Ancestry::valid;
    std::map<uint32_t, bool> visible;
    if (ipm)
        visible[ipm] = true;
    else {
        visible[0] = true;
        visible[ltp::kNidRootFolder] = true;
    }
    for (auto& folder : state->folders) {
        folder.ipm_root = ipm && folder.nid == ipm;
        folder.wastebasket = wastebasket && folder.nid == wastebasket;
        if (canceled(cancel))
            return failure("browse.canceled");
        std::vector<uint32_t> ancestors;
        auto n = folder.nid;
        while (!ancestry.contains(n) && parents.contains(n)) {
            ancestry[n] = Ancestry::visiting;
            ancestors.push_back(n);
            n = parents.at(n);
        }
        auto end = ancestry.contains(n) ? ancestry.at(n) : Ancestry::orphan;
        if (end == Ancestry::visiting)
            end = Ancestry::cycle;
        for (auto id : ancestors)
            ancestry[id] = end;
        if (end == Ancestry::cycle)
            folder.state = "cycle";
        if (end == Ancestry::orphan)
            folder.state = "orphan";
        // Visibility is a separate projection; the IPM subtree can be visible
        // even if an ancestor outside that subtree has missing metadata.
        ancestors.clear();
        n = folder.nid;
        while (!visible.contains(n) && meta.contains(n) && !meta.at(n).hidden &&
               !meta.at(n).nonmail) {
            visible[n] = false; // also terminates a path that loops back on itself
            ancestors.push_back(n);
            n = parents.at(n);
        }
        const bool show = visible.contains(n) && visible.at(n);
        for (auto id : ancestors)
            visible[id] = show;
        if (folder.nid != ipm && folder.nid != ltp::kNidRootFolder && show) {
            folder.mail_visible = true;
            folder.inbox = folder.nid == inbox;
        }
    }
    if (state->preview) {
        for (auto& [scope, ids] : state->items) {
            if (scope.second || !parents.contains(scope.first)) {
                ids.clear();
                continue;
            }
            for (auto nid : ids) {
                if (cancel())
                    return failure("browse.canceled");
                state->recovery_visible.insert(nid);
            }
        }
        state->preview->found = state->recovery_visible.size();
        if (!state->preview->found || !state->index.bbt_index.entries())
            return failure("browse.index");
        for (auto& folder : state->folders) {
            folder.normal = state->items[{folder.nid, false}].size();
            folder.associated = 0;
            folder.mail_visible = true;
        }
    } else if (recoveryMode) {
        std::error_code ec;
        const auto scratch = std::filesystem::temp_directory_path(ec);
        if (ec)
            return util::make_error(ErrorKind::kIo, "recovery.scratch", 0, ec.value());
        ndb::BlockReadCounters counters;
        ndb::FailureLog failures(0);
        ltp::RecoveryBlocks blocks(state->file, state->index, counters, failures,
                                   state->corrections);
        ltp::RepairIndex repairs;
        using Reason = ltp::RecoveryEvidence::Reason;
        auto& review = state->recovered->review;
        const auto& evidence = *state->recovered;
        const bool allow_correction = advanced && !deleted && !evidence.header_damaged &&
                                      !evidence.missing_pages && !evidence.ambiguous_pages &&
                                      !evidence.conflicts && !evidence.detached &&
                                      !evidence.ambiguous && !evidence.reconstructed;
        std::optional<EmitRegistry> registry;
        std::map<std::string, std::vector<uint32_t>> separated;
        uint64_t checked_mail = 0, total_mail = 0;
        if (recovery_progress) {
            for (const auto& [scope, ids] : state->items)
                if (!scope.second)
                    total_mail += ids.size();
            recovery_progress(ltp::RecoveryStep::check_mail, 0, total_mail);
        }
        for (auto& [scope, ids] : state->items) {
            if (scope.second) {
                ids.clear();
                continue;
            }
            std::optional<std::set<uint32_t>> rows;
            if (advanced && !ids.empty() && parents.contains(scope.first)) {
                auto before = failures.total();
                rows = recovery_rows(state->index, blocks, scope.first, cancel);
                if (blocks.io_error())
                    return *blocks.io_error();
                if (before != failures.total())
                    rows.reset();
            }
            std::vector<uint32_t> accepted;
            for (auto nid : ids) {
                if (recovery_progress)
                    recovery_progress(ltp::RecoveryStep::check_mail, checked_mail++, total_mail);
                if (canceled(cancel))
                    return failure("browse.canceled");
                const bool historical = candidates.historical.contains(nid);
                const bool unlisted = rows && !rows->contains(nid);
                if (advanced && (historical || unlisted) != deleted)
                    continue;
                if (!advanced && !parents.contains(scope.first)) {
                    ++state->recovered->ambiguous;
                    continue;
                }
                util::ValueSpool spool(scratch.wstring());
                auto before = failures.total();
                auto item = read_export_view(state->index, blocks, nid, spool, cancel);
                if (!item.ok() && item.error().kind == ErrorKind::kIo)
                    return item.error();
                if (canceled(cancel))
                    return failure("browse.canceled");
                auto complete = [&] {
                    return item.ok() && failures.total() == before &&
                           complete_recovery_item(item.value().raw);
                };
                uint64_t corrected = 0;
                bool intact = complete();
                if (!intact && allow_correction && rows && rows->contains(nid)) {
                    auto proposed = repairs.propose(state->file, candidates.repair_pages,
                                                    state->index, nid, cancel);
                    if (!proposed.ok())
                        return proposed.error();
                    if (auto c = proposed.take(); c && !state->corrections.contains(c->bid)) {
                        corrected = c->bid;
                        state->corrections.emplace(corrected, std::move(*c));
                        before = failures.total();
                        item = read_export_view(state->index, blocks, nid, spool, cancel);
                        if (!item.ok() && item.error().kind == ErrorKind::kIo)
                            return item.error();
                        if (canceled(cancel))
                            return failure("browse.canceled");
                        intact = complete();
                        if (!intact) {
                            state->corrections.erase(corrected);
                            corrected = 0;
                        }
                    }
                }
                bool partial = false;
                if (!intact) {
                    if (advanced && recovery_options.keep_partial) {
                        item = recover_body(state->index, blocks, nid, spool, cancel);
                        if (!item.ok() && item.error().kind == ErrorKind::kIo)
                            return item.error();
                        partial = item.ok();
                    }
                    if (!partial) {
                        review.push_back({nid, Reason::unreadable});
                        ++state->recovered->unreadable;
                        continue;
                    }
                }
                // read_export_view loads the store's NameID mapping on first use.
                if (!registry) {
                    auto names = recovery_registry_names(state->index.name_id_map);
                    if (!names.ok())
                        return names.error();
                    auto built = EmitRegistry::build(names.take());
                    if (!built.ok())
                        return built.error();
                    registry.emplace(built.take());
                }
                auto prepared = recovery_content(item.value().raw.messages.front(), *registry);
                if (canceled(cancel))
                    return failure("browse.canceled");
                if (!prepared.ok()) {
                    if (prepared.error().kind == ErrorKind::kIo)
                        return prepared.error();
                    if (corrected)
                        state->corrections.erase(corrected);
                    review.push_back({nid, Reason::write});
                    ++state->recovered->unreadable;
                    continue;
                }
                if (corrected) {
                    if (state->corrections.at(corrected).single_bit)
                        ++state->recovered->corrected_bits;
                    else
                        ++state->recovered->repaired_attachments;
                }
                state->recovered->confirmed_bytes += item.value().logical_bytes;
                if (partial) {
                    ++state->recovered->partial;
                    state->recovery_partial.insert(nid);
                    separated[deleted ? "Possibly deleted - body only" : "Partial - body only"]
                        .push_back(nid);
                } else if (deleted)
                    separated["Possibly deleted"].push_back(nid);
                else if (advanced &&
                         (!parents.contains(scope.first) || candidates.uncertain.contains(nid)))
                    separated["Uncertain origin"].push_back(nid);
                else
                    accepted.push_back(nid);
                state->recovery_visible.insert(nid);
                if (corrected)
                    review.push_back({nid, state->corrections.at(corrected).single_bit
                                               ? Reason::bit : Reason::link});
                else if (partial)
                    review.push_back({nid, Reason::body});
                else if (candidates.supplemented.contains(nid))
                    review.push_back({nid, Reason::index});
                ++state->recovered->confirmed;
            }
            ids = std::move(accepted);
        }
        if (recovery_progress)
            recovery_progress(ltp::RecoveryStep::check_mail, checked_mail, total_mail);
        if (deleted) {
            state->folders.clear();
            state->items.clear();
        }
        uint32_t group = 0xffffffe2u;
        for (auto& [label, ids] : separated) {
            if (state->folders.size() >= util::mailbox_limits::folders)
                return failure("browse.folder_limit");
            while (parents.contains(group) || state->items.contains({group, false}))
                group -= 32;
            BrowseFolder folder;
            folder.name = label;
            folder.nid = group;
            folder.parent = ltp::kNidRootFolder;
            for (const auto& f : state->folders)
                if (f.ipm_root)
                    folder.parent = f.nid;
            state->folders.push_back(std::move(folder));
            for (auto nid : ids)
                state->recovery_group.emplace(nid, group);
            state->items[{group, false}] = std::move(ids);
        }
        for (auto& f : state->folders) {
            f.normal = state->items[{f.nid, false}].size();
            f.associated = 0;
            f.mail_visible = true;
        }
    }
    auto session = std::unique_ptr<BrowseSession>(new BrowseSession(std::move(state)));
    auto stable = session->check_source();
    if (!stable.ok())
        return stable.error();
    return session;
}

Result<MessageExportView> BrowseSession::export_view(uint32_t nid, util::ValueSpool& spool,
                                                     BrowseCancel cancel) {
    return export_view_impl(nid, spool, std::move(cancel), true);
}
Result<MessageExportView> BrowseSession::raw_export_view(uint32_t nid, util::ValueSpool& spool,
                                                         BrowseCancel cancel) {
    return export_view_impl(nid, spool, std::move(cancel), false);
}
Result<MessageExportView> BrowseSession::export_view_impl(uint32_t nid, util::ValueSpool& spool,
                                                          BrowseCancel cancel,
                                                          bool resolve_addresses) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    // Do not reuse preview's per-request block/value ceilings. A 1 GiB item can stream
    // to scratch; total source work is separately capped (including metadata/repeated reads).
    ndb::BlockReadCounters counters;
    ndb::FailureLog failures(1);
    struct ExportBlocks final : ltp::BlockSource {
        ltp::RecoveryBlocks source;
        BrowseCancel cancel;
        uint64_t read_bytes = 0;
        std::optional<util::DataError> error;
        ExportBlocks(Impl& s, ndb::BlockReadCounters& c, ndb::FailureLog& f, BrowseCancel stop)
            : source(s.file, s.index, c, f, s.corrections), cancel(std::move(stop)) {}
        Result<ltp::BlockBytes> block(uint64_t bid) override {
            if (error)
                return *error;
            if (canceled(cancel)) {
                error = failure("browse.canceled");
                return *error;
            }
            auto data = source.block(bid);
            if (!data.ok()) {
                error = data.error();
                return *error;
            }
            if (data.value().view.size() > 2 * kExportContentBytes - read_bytes) {
                error = util::make_error(ErrorKind::kUnsupported, "export.read_limit", 0);
                return *error;
            }
            read_bytes += data.value().view.size();
            return data;
        }
    } blocks(*impl_, counters, failures, cancel);
    auto view = read_export_view(impl_->index, blocks, nid, spool, cancel);
    if (!view.ok())
        return view.error();
    auto exported = view.take();
    if (!resolve_addresses) {
        if (exported.raw.messages.size() != 1)
            return failure("candidate.one_message");
        auto revisions =
            msg_contents_revision(impl_->index, blocks, exported.raw.messages.front(), cancel);
        if (blocks.error)
            return *blocks.error;
        if (!revisions.ok())
            return revisions.error();
        exported.contents_revisions = revisions.take();
        exported.msg_source_ost =
            impl_->index.header.w_magic_client == std::array<uint8_t, 2>{'S', 'O'};
        if (exported.msg_source_ost) {
            exported.msg_account_ids = msg_account_name_ids(impl_->index);
            exported.msg_correlator_id = msg_correlator_name_id(impl_->index);
        }
    }
    std::vector<uint32_t> address_candidates;
    std::set<eml_address::Key> address_targets;
    if (resolve_addresses)
        for (const auto& message : exported.raw.messages)
            eml_address::targets(message, address_targets);
    if (!address_targets.empty()) {
        for (const auto& [scope, ids] : impl_->items)
            if (!scope.second) {
                if (ids.size() >
                    kExportMetadataBytes / sizeof(uint32_t) - address_candidates.size())
                    return failure("export.address_resolution_limit");
                address_candidates.insert(address_candidates.end(), ids.begin(), ids.end());
            }
        // Address discovery is optional for ordinary mail. Isolate findings in
        // other PCs from the selected item's mandatory content checks, while
        // retaining the cumulative source-read ceiling and cancellation.
        ndb::BlockReadCounters address_counters;
        ndb::FailureLog address_failures(1);
        ExportBlocks address_blocks(*impl_, address_counters, address_failures, cancel);
        address_blocks.read_bytes = blocks.read_bytes;
        auto resolved = eml_address::resolve(impl_->index, address_blocks,
                                             std::move(address_candidates), exported, cancel);
        if (address_blocks.error && (address_blocks.error->kind == ErrorKind::kIo ||
                                     address_blocks.error->field == "browse.canceled" ||
                                     address_blocks.error->field == "export.read_limit"))
            return *address_blocks.error;
        if (!resolved.ok() && resolved.error().field != "export.address_resolution_source")
            return resolved.error();
        if (!resolved.ok() || address_blocks.error || address_failures.total()) {
            exported.resolved_addresses.clear();
            exported.address_resolution_incomplete = true;
        }
    }
    if (blocks.error)
        return *blocks.error;
    if (failures.total())
        return failure("export.source_findings");
    stable = check_source();
    if (!stable.ok())
        return stable.error();
    return exported;
}
} // namespace openmailstudio::msg
