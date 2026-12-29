#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <type_traits>

#include "openmailstudio/msg/browse.h"

#include "browse_snapshot.h"
#include "center_addresses.h"
#include "inline_images.h"
#include "search_decode.h"
#include "search_header_cache.h"
#include "source_text.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <windows.h>
#include <wrl/client.h>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/node_value.h"
#include "openmailstudio/ltp/repair_blocks.h"
#include "openmailstudio/ltp/tc.h"
#include "openmailstudio/ndb/crc.h"

namespace openmailstudio::msg::browse_detail {
using util::ErrorKind;
using util::Result;
using util::Status;

struct SearchTimer {
    using Clock = std::chrono::steady_clock;
    uint64_t* counter;
    Clock::time_point start;
    explicit SearchTimer(uint64_t* c) : counter(c), start(c ? Clock::now() : Clock::time_point{}) {}
    ~SearchTimer() {
        if (counter)
            *counter +=
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
    }
};
struct ListKey {
    uint32_t nid = 0, flag = 0, importance = 1;
    uint64_t date = 0;
    std::optional<uint32_t> size;
    std::optional<bool> read, attachment;
    bool attachment_resolved = false;
    std::string text;
};
struct SearchProperties {
    uint64_t sent = 0, modified = 0, expires = 0;
    unsigned sensitivity = 0;
};
Result<std::string> attachment_cid(std::string value);
util::DataError failure(const char* field, uint64_t value = 0);
bool canceled(const BrowseCancel& cancel);
Result<std::string> text_value(const std::vector<uint8_t>& bytes, uint16_t type, bool truncated);
void limit_attachment_name(std::string& name, BrowseAttachment& attachment);
std::optional<uint64_t> date_ms(uint64_t filetime);
uint16_t text_property(const std::string& by);
std::string collate(const std::string& utf8, bool subject);
BrowseItem::Excerpt snippet(const std::string& t, size_t pos, size_t len, SearchField field,
                            bool possible = false);
} // namespace openmailstudio::msg::browse_detail

namespace openmailstudio::msg {
using browse_detail::attachment_cid;
using browse_detail::canceled;
using browse_detail::collate;
using browse_detail::date_ms;
using browse_detail::failure;
using browse_detail::limit_attachment_name;
using browse_detail::ListKey;
using browse_detail::SearchProperties;
using browse_detail::SearchTimer;
using browse_detail::snippet;
using browse_detail::text_property;
using browse_detail::text_value;
using util::ErrorKind;
using util::Result;
using util::Status;

struct BrowseSession::Impl {
    util::FileReader file;
    util::FileIdentity identity;
    ltp::LtpReadReport index;
    std::optional<ltp::RecoveryEvidence> recovered;
    std::optional<BrowseIndexPreview> preview;
    std::set<uint32_t> recovery_visible;
    std::set<uint32_t> recovery_partial;
    ltp::Corrections corrections;
    std::map<uint32_t, uint32_t> recovery_group;
    std::string digest;
    std::vector<BrowseFolder> folders;
    std::map<std::pair<uint32_t, bool>, std::vector<uint32_t>> items;
    // Per-source list hints only. Never shared with search predicates, export or licensing.
    std::vector<uint8_t> owner_entry;
    uint32_t sent_folder = 0;
    struct Correspondent {
        std::string ex, smtp;
        bool conflict = false;
        void add(const std::string& address) {
            auto value = eml_address::lower(address);
            const bool directory = value.starts_with("/o=") && value.find("/cn=") != value.npos;
            if (!directory && !CenterAddresses::mailbox(value))
                return;
            auto& field = directory ? ex : smtp;
            if (!field.empty() && field != value)
                conflict = true;
            field = std::move(value);
        }
        bool empty() const { return ex.empty() && smtp.empty(); }
        bool matches(const Correspondent& other) const {
            if (conflict || other.conflict ||
                (!smtp.empty() && !other.smtp.empty() && smtp != other.smtp))
                return false;
            if (!ex.empty() && !other.ex.empty())
                return ex == other.ex;
            return !smtp.empty() && smtp == other.smtp;
        }
    };
    std::optional<Correspondent> delivery_owner;
    struct Scan {
        CenterAddresses addresses;
        bool invalidated = false;
        size_t folder = 0, checked = 0, next = 0, scanned = 0, bad = 0, eligible = 0;
        bool ordered = false;
        std::vector<std::pair<uint64_t, uint32_t>> order;
    } scan;
    bool visible(uint32_t nid) const {
        return (!recovered && !preview) || recovery_visible.contains(nid);
    }
    struct ListCache {
        uint64_t token = 0;
        uint32_t folder = 0;
        bool associated = false;
        uint16_t textTag = 0;
        std::vector<ListKey> rows;
        std::vector<uint32_t> order;
        std::optional<ListView> view;
        size_t textBytes = 0, orderedRows = 0;
    } list;
    Result<BrowsePage> ordered_page(std::span<const uint32_t> ids, uint32_t folder, bool associated,
                                    uint64_t token, uint64_t offset, size_t count,
                                    BrowseCancel cancel, const ListView& view, uint32_t anchor = 0);
    BrowseMetrics metrics;
    // Scoped to the stable source handle. Bound raw blocks separately from decoded
    // search text; a long sequential scan must not evict its whole useful prefix.
    struct RawBlock {
        uint64_t bid, base;
        bool internal, compressed;
        uint16_t uncompressed_cb;
        std::vector<uint8_t> bytes;
    };
    std::array<std::shared_ptr<RawBlock>, 64> hot_blocks{};
    bool scanning = false;
    // This object lives on the search-loop stack for exactly one item. NodeHeap's
    // sources borrow its members; never move it or keep callback-owned ByteViews.
    struct SearchPc {
        uint32_t nid;
        ltp::NodeHeap heap;
        std::vector<ltp::PcRecord> records;
        bool ready = false;
    };
    SearchPc* active_pc = nullptr;
    std::unordered_map<uint32_t, BodyText> body_cache;
    std::unique_ptr<search_decode::Pool> decoder;
    unsigned decode_threads = 2;
    struct Roster {
        uint32_t nid = 0;
        bool partial = false;
        size_t bytes = 0;
        std::vector<BrowseRecipient> rows;
        bool add(BrowseRecipient row) {
            const auto n = row.name.size() + row.address.size();
            if (!n) {
                partial = true;
                return true;
            }
            if (n > 128 * 1024 || bytes + n + sizeof(row) > kBrowseNodeBudget ||
                rows.size() >= 262144) {
                partial = true;
                return false;
            }
            bytes += n + sizeof(row);
            rows.push_back(std::move(row));
            return true;
        }
    } roster;
    struct Search {
        MailQuery query;
        SearchCriteria criteria;
        std::array<MailQuery, SearchFieldCount> fields;
        MailSearchProgress progress;
        uint32_t folder = 0;
        std::set<uint32_t> scope;
        bool contains(uint32_t parent) const { return !folder || scope.count(parent); }
        bool include_body = false;
        size_t cursor = 0;
        std::vector<uint32_t> candidates;
        std::vector<uint32_t> results;
        struct HitOffset {
            size_t pos, len;
            bool possible;
        };
        std::unordered_map<uint32_t, HitOffset> excerpts;
    } search;
    SearchHeaderCache headerCache;
    struct Hits {
        const Search& s;
        std::vector<bool> general;
        std::array<std::vector<bool>, SearchFieldCount> terms{};
        SearchHeaderCache::Capture* capture = nullptr;
        std::optional<BrowseItem::Excerpt>* page_excerpt = nullptr;
        bool general_match() const { return !s.query.size() || s.query.matched(general); }
        bool match(SearchField f) const {
            if (f == Body && s.criteria.subject_or_body && match(Subject))
                return true;
            return !s.fields[f].size() || s.fields[f].matched(terms[f]);
        }
        void field(SearchField f, const std::string& value) {
            if (s.fields[f].size() && !match(f))
                s.fields[f].field(value, terms[f]);
        }
        void cached(SearchField f, const std::string& value) {
            std::optional<std::pair<size_t, size_t>> hit;
            if (!general_match())
                hit = s.query.field(value, general);
            if (f != SearchFieldCount && !match(f)) {
                auto specific = s.fields[f].field(value, terms[f]);
                if (!hit)
                    hit = specific;
            }
            if (page_excerpt && !*page_excerpt && hit)
                *page_excerpt = snippet(value, hit->first, hit->second, f);
        }
        void header(SearchField f, std::string value) {
            cached(f, value);
            if (capture)
                capture->add(f, std::move(value)); // preserve source spelling for snippets
        }
    };
    using Findings = std::map<std::string, uint64_t>;
    Findings* staged_findings = nullptr;
    struct FindingScope {
        Impl& impl;
        FindingScope(Impl& i, Findings& f) : impl(i) { impl.staged_findings = &f; }
        ~FindingScope() { impl.staged_findings = nullptr; }
    };
    void search_finding(const std::string& code) {
        auto& target = staged_findings ? *staged_findings : metrics.search_findings;
        if (target.size() < 64 || target.count(code))
            ++target[code];
    }

    // Count and interrupt at the actual block boundary, including PC and subnode reads.
    struct Blocks : ltp::BlockSource {
        ltp::RecoveryBlocks source;
        Impl& owner;
        BrowseCancel cancel;
        ndb::FailureLog& log;
        std::shared_ptr<RawBlock> held;
        static constexpr uint64_t normal_limit = 16384;
        uint64_t reads = 0, limit = normal_limit;
        Blocks(Impl& state, ndb::BlockReadCounters& counts, ndb::FailureLog& failures,
               BrowseCancel stop)
            : source(state.file, state.index, counts, failures, state.corrections), owner(state),
              cancel(std::move(stop)), log(failures) {}
        Result<ltp::BlockBytes> block(uint64_t bid) override {
            if (canceled(cancel))
                return failure("browse.canceled");
            if (++reads > limit)
                return util::make_error(ErrorKind::kUnsupported, "browse.block_limit", 0, reads);
            auto& slot = owner.hot_blocks[(bid >> 2) % owner.hot_blocks.size()];
            if (owner.scanning && slot && slot->bid == bid) {
                held = slot;
                ++owner.metrics.block_cache_hits;
                return ltp::BlockBytes{{held->bytes.data(), held->bytes.size(), held->base},
                                       held->internal,
                                       held->compressed,
                                       held->uncompressed_cb};
            }
            ++owner.metrics.block_reads;
            auto prior = log.total();
            auto block = source.block(bid);
            if (owner.scanning && block.ok() && log.total() == prior) {
                const auto& b = block.value();
                if (b.view.size() && b.view.size() <= 65536)
                    slot = std::make_shared<RawBlock>(
                        RawBlock{bid,
                                 b.view.base(),
                                 b.internal,
                                 b.compressed,
                                 b.uncompressed_cb,
                                 {b.view.data(), b.view.data() + b.view.size()}});
            }
            return block;
        }
    };

    // Select PC properties before resolving any HNID. This never visits attachment/recipient
    // tables.
    struct NoFinish {
        Status operator()(ltp::ValueSource&) const { return {}; }
    };
    template <typename Select, typename Visit, typename Finish = NoFinish>
    Status properties(uint32_t nid, Select select, Visit visit, BrowseCancel cancel,
                      Finish finish = {}, const std::function<bool(uint16_t)>& keys = {}) {
        auto ref = index.nodes.node(nid);
        if (!ref.ok() || !ref.value().bid_data)
            return failure("browse.missing", nid);
        return properties(ref.value(), select, visit, std::move(cancel), finish, keys);
    }
    template <typename Select, typename Visit, typename Finish = NoFinish>
    Status properties(const ltp::NodeRef& ref, Select select, Visit visit, BrowseCancel cancel,
                      Finish finish = {}, const std::function<bool(uint16_t)>& keys = {},
                      uint64_t block_limit = Blocks::normal_limit) {
        const auto nid = static_cast<uint32_t>(ref.nid);
        if (!ref.bid_data)
            return failure("browse.missing", nid);
        ndb::FailureLog failures(8);
        ndb::BlockReadCounters counts;
        Blocks blocks(*this, counts, failures, std::move(cancel));
        blocks.limit = block_limit;
        auto* pin = active_pc && active_pc->nid == ref.nid ? active_pc : nullptr;
        ltp::NodeHeap local_heap;
        auto& heap = pin ? pin->heap : local_heap;
        ltp::LtpHeapCounters heaps;
        ltp::DataTreeCounters trees;
        std::map<std::string, uint64_t> errors;
        util::ByteBudget budget(kBrowseNodeBudget);
        const bool reuse = pin && pin->ready && heap.bid == ref.bid_data;
        if (!reuse)
            ++metrics.pc_reads;
        else
            ++metrics.pc_reuses;
        auto opened = reuse ? ltp::NodeOpen::kOk
                            : ltp::open_node(blocks, index.profile, nid, ref.bid_data, heap, heaps,
                                             trees, errors, nullptr, failures, &budget);
        if (canceled(blocks.cancel))
            return failure("browse.canceled");
        if (budget.error())
            return *budget.error();
        if (opened != ltp::NodeOpen::kOk || !heap.page_map_ok ||
            heap.header.b_client_sig != ltp::kClientSigPc) {
            if (failures.failures().empty())
                return failure("browse.pc", nid);
            const auto& finding = failures.failures().front();
            return util::make_error(ErrorKind::kBadField, finding.field, finding.offset,
                                    finding.value);
        }
        ltp::SubnodeStats subnodes;
        ltp::NodeValueSource values(*heap.source, ref.bid_sub, index.profile, blocks, subnodes,
                                    trees, failures);
        ltp::BthStats stats;
        Status status;
        auto apply = [&](const ltp::PcRecord& record) {
            if (canceled(blocks.cancel)) {
                status = failure("browse.canceled");
                return false;
            }
            if ((!pin && keys) || select(record))
                status = visit(record, values);
            return status.ok();
        };
        Status pc;
        bool capture = pin && !reuse;
        if (pin && reuse) {
            for (const auto& stored : pin->records) {
                auto record = stored;
                const uint8_t raw[]{uint8_t(record.value_hnid), uint8_t(record.value_hnid >> 8),
                                    uint8_t(record.value_hnid >> 16),
                                    uint8_t(record.value_hnid >> 24)};
                if (record.value_inline)
                    record.value = util::ByteView(raw, 4, record.offset + 4);
                if (!apply(record))
                    break;
            }
        } else {
            if (pin) {
                pin->records.clear();
                pin->ready = false;
            }
            pc = ltp::read_pc(
                heap.header, index.profile, *heap.source,
                [&](const ltp::PcRecord& record) {
                    if (capture) {
                        if (pin->records.size() == 512) {
                            capture = false;
                            pin->records.clear();
                        } else {
                            pin->records.push_back(record);
                            pin->records.back().value = {};
                        }
                    }
                    return apply(record);
                },
                stats, failures, pin ? std::function<bool(uint16_t)>{} : keys);
        }
        if (!status.ok())
            return status;
        if (!pc.ok())
            return pc;
        // Resolve selected HNIDs while the checked heap and its ValueSource are
        // still alive. A later codepage tag or body preference needs no second PC walk.
        auto checked = [&]() -> Status {
            for (const auto& finding : failures.failures())
                if (finding.field != "browse.range_end")
                    return util::make_error(ErrorKind::kBadField, finding.field, finding.offset,
                                            finding.value);
            return {};
        };
        if constexpr (!std::is_same_v<Finish, NoFinish>) {
            status = checked();
            if (!status.ok())
                return status;
            status = finish(values);
            if (!status.ok())
                return status;
        }
        auto verified = checked();
        if (pin && capture && verified.ok() && !failures.total())
            pin->ready = true;
        return verified;
    }

    Result<BrowseResource> read_value(const ltp::PcRecord& record, ltp::ValueSource& values,
                                      uint64_t offset, size_t cap, BrowseCancel cancel) {
        BrowseResource result;
        result.property_type = record.prop_type;
        result.offset = offset;
        ++metrics.value_reads;
        if (record.value_absent)
            return result;
        uint64_t position = 0;
        auto consume = [&](util::ByteView bytes) -> Status {
            if (canceled(cancel))
                return failure("browse.canceled");
            const auto skip =
                std::min<uint64_t>(bytes.size(), offset > position ? offset - position : 0);
            const auto available = bytes.size() - static_cast<size_t>(skip);
            const auto take = std::min(available, cap - result.bytes.size());
            result.bytes.insert(result.bytes.end(), bytes.data() + skip,
                                bytes.data() + skip + take);
            position += bytes.size();
            if (available > take) {
                result.more = true;
                // Intentional bounded stop; distinguished from a source error below.
                return failure("browse.range_end");
            }
            return {};
        };
        if (record.value_inline) {
            auto status = consume(record.value);
            if (!status.ok() && !result.more)
                return status.error();
        } else {
            auto read = values.stream(record.value_hnid, consume);
            if (!read.ok() && !(result.more && read.error().field == "browse.range_end"))
                return read.error();
        }
        return result;
    }

    // A heap field is already contiguous and checked. Its borrowed view is valid only
    // until the next ValueSource call. External values still take the bounded streaming path.
    Result<util::ByteView> header_view(const ltp::PcRecord& record, ltp::ValueSource& values,
                                       BrowseResource& scratch, const BrowseCancel& cancel) {
        if (record.value_absent || ltp::hid_type(record.value_hnid) == ltp::kHidTypeHid) {
            ++metrics.value_reads;
            if (canceled(cancel))
                return failure("browse.canceled");
            if (record.value_absent)
                return util::ByteView{};
            auto view = values.value(record.value_hnid);
            if (!view.ok())
                return view.error();
            const auto& data = view.value();
            scratch.more = data.size() > kSearchFieldBytes;
            return util::ByteView(data.data(), std::min(data.size(), kSearchFieldBytes),
                                  data.base());
        }
        auto owned = read_value(record, values, 0, kSearchFieldBytes, cancel);
        if (!owned.ok())
            return owned.error();
        scratch = owned.take();
        return util::ByteView(scratch.bytes.data(), scratch.bytes.size());
    }

    Result<MailDocument> read_document(uint32_t nid, size_t limit, BrowseCancel cancel,
                                       bool allow_plain = false);
    // Immutable mailbox; remember only decisions made after examining the full attachment list.
    std::map<uint32_t, std::set<uint32_t>> inline_cache;
    struct CidPart {
        ltp::NodeRef ref;
        std::string cid, disposition, mime;
        bool ambiguous = false, image = false;
    };
    Status classify_images(uint32_t message, BrowseItem& item, std::vector<CidPart>& parts,
                           BrowseCancel cancel);
    std::string embedded_title(const ltp::SubnodeRef& entry, Blocks& blocks, BrowseCancel cancel);
    Status attachment_metadata(const ltp::NodeRef& ref, BrowseItem& item, BrowseCancel cancel,
                               bool visibility_only = false, uint32_t message_cp = 0,
                               bool center = false);
    static std::optional<bool> visible_files(const BrowseItem& item);
    Status resolve_attachment(ListKey& row, BrowseCancel cancel);
    Status recipient_fields(uint32_t nid, uint32_t cp, Hits* hits, Roster* detail, bool& complete,
                            BrowseCancel cancel);
    Status load_roster(uint32_t nid, BrowseCancel cancel);
    Status search_headers(uint32_t nid, Hits& hits, bool& complete, BrowseCancel cancel);
    Result<search_decode::Packet> acquire_body(uint32_t nid, size_t cap, BrowseCancel cancel,
                                               bool diagnose);
    Result<BodyText> read_body(uint32_t nid, size_t cap, BrowseCancel cancel, bool diagnose = false,
                               bool contact = false);
    Result<const BodyText*> search_text(uint32_t nid, BrowseCancel cancel, BodyText& scratch);
    const BodyText& keep_text(uint32_t nid, BodyText& scratch);
    Status structured_detail(BrowseItem& item, uint32_t cp, uint32_t day, BrowseCancel cancel);
    Status prepare_list_owner(const BrowseCancel& cancel);
    Result<BrowseItem> read_item(uint32_t nid, bool body, BrowseCancel cancel,
                                 ListKey* key = nullptr, uint16_t textTag = 0,
                                 SearchProperties* extra = nullptr, uint32_t window_day = 0,
                                 bool agenda_only = false, bool center = false,
                                 CenterAddresses::Fields* identities = nullptr);
    Result<BrowseItem> summary(uint32_t nid, BrowseCancel cancel, ListKey* cached = nullptr);
};
} // namespace openmailstudio::msg
