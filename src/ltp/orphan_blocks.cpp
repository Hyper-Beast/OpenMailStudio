#include "orphan_blocks.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/pc.h"
#include "openmailstudio/ltp/repair_blocks.h"
#include "openmailstudio/ltp/tc.h"
#include "openmailstudio/ndb/amap.h"
#include "openmailstudio/util/mailbox_limits.h"

namespace openmailstudio::ltp {
using namespace ndb;
using util::ByteView;
using util::Status;
namespace {
using Bytes = std::vector<uint8_t>;
using Ids = std::vector<uint32_t>;
constexpr uint32_t attachment_table = 0x671, recipient_table = 0x692;
constexpr uint64_t max_metadata = 256ull << 20;
constexpr size_t max_value = 4096;

auto failed(const char* field) {
    return util::make_error(util::ErrorKind::kUnsupported, field, 0);
}
} // namespace

// Unlike an NBT traversal, an unowned heap does not tell us whether it is
// current. Only admit extents whose entire allocation is marked in a checked
// AMap. Do this before inspecting references, including nested payloads.
util::Result<bool> allocated_extent(const util::FileReader& file, FileProfile profile,
                                    const BbtEntry& e, AMapRegion& region) {
    const auto first = amap_first_offset(profile), interval = amap_interval(profile);
    const auto unit = block_granularity(profile);
    if (e.ib < first)
        return false;
    const auto address = e.ib - (e.ib - first) % interval;
    const auto offset = e.ib - address;
    const auto end = offset + block_footprint(profile, e.cb);
    if (offset < page_size(profile) || end > interval)
        return false;
    if (address != region.ib) {
        FailureLog failures(0);
        auto r = read_amap_region(file, profile, address, failures);
        if (!r.ok()) {
            if (r.error().kind == util::ErrorKind::kIo)
                return r.error();
            return false;
        }
        region = r.take();
    }
    if (!region.ptype_ok || !region.sig_ok || !region.self_map_ok || !region.crc_ok ||
        end / unit > region.data_bytes * 8)
        return false;
    // Whole bytes are common for large attachment extents. Only the first
    // and last partial bytes need individual MSB-first bit checks.
    const auto last = end / unit;
    for (auto bit = offset / unit; bit < last;) {
        if (bit % 8 == 0 && last - bit >= 8) {
            if (region.bytes[bit / 8] != 0xff)
                return false;
            bit += 8;
        } else if (!amap_bit_set(region.bytes.data(), bit++, AMapBitOrder::kMostSignificantFirst))
            return false;
    }
    return true;
}

namespace {
Status retain_allocated(const util::FileReader& file, const LtpReadReport& index,
                        BbtIndex& allocated, const std::function<bool()>& cancel) {
    AMapRegion region;
    std::vector<BbtEntry> live;
    for (const auto& e : index.bbt_index.entries_sorted()) {
        if (cancel && cancel())
            return failed("browse.canceled");
        auto ok = allocated_extent(file, index.profile, e, region);
        if (!ok.ok())
            return ok.error();
        if (ok.value())
            live.push_back(e);
    }
    allocated = BbtIndex::from_entries(std::move(live), index.header.b_crypt_method == 1, true);
    return {};
}

// A matching subject is insufficient. Compare typed properties from a
// contents row and a separate PC, including the complete delivery timestamp.
struct MessageKey {
    Bytes subject, cls, time;
    uint32_t size = 0, flags = 0;
    auto operator<=>(const MessageKey&) const = default;
};
struct Shape {
    Ids external;
    uint64_t bytes = 0;
    bool attached = false;
    auto operator<=>(const Shape&) const = default;
};
struct Message {
    MessageKey key;
    uint32_t entry = 0;
    uint64_t data = 0;
    Shape shape;
    Bytes search;
};
struct Properties {
    std::map<uint16_t, Bytes> values;
    Ids external;
    Bytes get(uint16_t id) const {
        auto it = values.find(id);
        return it == values.end() ? Bytes{} : it->second;
    }
    std::optional<uint32_t> number(uint16_t id) const {
        auto it = values.find(id);
        if (it == values.end() || it->second.size() != 4)
            return {};
        return ByteView(it->second.data(), 4).u32(0).value();
    }
    std::optional<MessageKey> key() const {
        auto size = number(0x0e08), flags = number(0x0e07);
        if (!size || !*size || !flags || (*flags & 0x40))
            return {};
        MessageKey k{get(0x0037), get(0x001a), get(0x0e06), *size, *flags};
        if (k.cls.empty() || k.subject.empty() || k.time.size() != 8)
            return {};
        return k;
    }
};

struct Graph {
    std::vector<SlEntry> links;
    std::vector<uint64_t> leaves;
    uint64_t size = 0;
};
struct Row {
    uint32_t nid;
    size_t count;
    uint64_t table;
    Bytes search;
};
struct Folder {
    Bytes name;
    uint32_t count = 0;
    auto operator<=>(const Folder&) const = default;
};

struct Reader {
    LtpReadReport& index;
    RecoveryEvidence& evidence;
    RecoveryBlocks& blocks;
    FailureLog& failures;
    const std::function<bool()>& cancel;
    const RecoveryProgress& progress;
    const BbtIndex& allocated;
    const MissingLeaves& gaps_in_index;
    util::ByteBudget budget{max_metadata};
    LtpHeapCounters heaps;
    DataTreeCounters trees;
    std::map<std::string, uint64_t> errors;
    std::map<uint64_t, Graph> graphs;
    std::set<uint64_t> referenced, shared;
    std::map<Ids, std::vector<uint64_t>> values;
    std::map<Shape, std::vector<uint64_t>> groups;
    std::map<uint64_t, std::vector<uint64_t>> gaps;
    std::map<uint64_t, uint64_t> owner_gap;
    std::map<MessageKey, std::vector<Row>> rows;
    std::map<Folder, std::set<uint32_t>> folder_rows;
    std::map<Folder, std::vector<uint64_t>> folders;
    std::vector<Message> mails;
    std::vector<NbtEntry> names;
    uint64_t work = 0;

    uint64_t length(const BbtEntry& e) const {
        return index.profile == FileProfile::kOst ? e.c_ref : e.cb;
    }
    bool reserve(uint64_t size) { return budget.reserve(size, "recovery.index_limit").ok(); }
    void reference(uint64_t id) {
        if (!referenced.insert(id).second && !gaps_in_index.empty())
            shared.insert(id);
    }
    void internal(uint64_t bid, ByteView b) {
        if (!reserve(256 + 16 * b.size()))
            return;
        Graph g;
        if (auto jump = decode_block_jump_table(b); jump.ok()) {
            g.size = jump.value().lcb_total;
            for (auto child : jump.value().bids) {
                reference(bid_lookup_key(child));
                g.leaves.push_back(bid_lookup_key(child));
            }
        } else {
            auto decoded = decode_subnode_block_header(b);
            if (!decoded.ok())
                return;
            const auto& h = decoded.value();
            if (h.c_ent > kMaxSubnodeEntries)
                return;
            for (size_t i = 0; i < h.c_ent; ++i) {
                auto raw = b.sub(h.entries_ib + i * h.entry_size, h.entry_size);
                if (!raw.ok())
                    return;
                if (h.c_level) {
                    auto si = decode_si_entry(raw.value());
                    if (si.ok())
                        reference(bid_lookup_key(si.value().bid));
                    continue; // Split subnode directories need their original owner.
                }
                auto leaf = decode_sl_entry(raw.value());
                if (!leaf.ok())
                    return;
                auto e = leaf.take();
                e.nid = subnode_nid_key(e.nid);
                e.bid_data = bid_lookup_key(e.bid_data);
                e.bid_sub = bid_lookup_key(e.bid_sub);
                if (!e.nid || !e.bid_data || (!g.links.empty() && e.nid <= g.links.back().nid))
                    return;
                reference(e.bid_data);
                if (e.bid_sub)
                    reference(e.bid_sub);
                g.links.push_back(e);
            }
        }
        graphs.emplace(bid, std::move(g));
    }

    // Validate the whole tree, including XBLOCK totals. Refuse cycles,
    // missing blocks, duplicates and implausibly expensive shared subtrees.
    bool measure(uint64_t bid, std::set<uint64_t>& seen, uint64_t& bytes, unsigned depth = 0) {
        if (depth > 32 || seen.size() >= 65536 || ++work > util::mailbox_limits::blocks * 4 ||
            !seen.insert(bid).second || (cancel && cancel()))
            return false;
        auto* e = allocated.lookup(bid);
        if (!e)
            return false;
        if (!bid_is_internal(bid)) {
            bytes += length(*e);
            return true;
        }
        auto it = graphs.find(bid);
        if (it == graphs.end())
            return false;
        const auto& g = it->second;
        if (!g.leaves.empty()) {
            const auto start = bytes;
            for (auto child : g.leaves)
                if (!measure(child, seen, bytes, depth + 1))
                    return false;
            return bytes - start == g.size;
        }
        for (const auto& link : g.links) {
            // A cached OST change-tracking node is outside PidTagMessageSize.
            uint64_t ignored = 0;
            auto& total = index.profile == FileProfile::kOst && link.nid == 0x6b6 ? ignored : bytes;
            if (!measure(link.bid_data, seen, total, depth + 1) ||
                (link.bid_sub && !measure(link.bid_sub, seen, total, depth + 1)))
                return false;
        }
        return !g.links.empty();
    }

    void directory(uint64_t bid, const Graph& g) {
        if (g.links.empty() || referenced.contains(bid))
            return;
        Shape shape;
        bool recipients = false, attachments = false;
        for (const auto& e : g.links) {
            if (nid_type(e.nid) == kNidTypeLtp && !e.bid_sub)
                shape.external.push_back(static_cast<uint32_t>(e.nid));
            else if (e.nid == recipient_table)
                recipients = true;
            else if (e.nid == attachment_table)
                attachments = true;
            else if (nid_type(e.nid) == kNidTypeAttachment)
                shape.attached = true;
            else if (index.profile != FileProfile::kOst || e.nid != 0x6b6)
                return;
        }
        std::set<uint64_t> seen;
        if (!measure(bid, seen, shape.bytes))
            return;
        if (shape.external.size() == g.links.size())
            values[shape.external].push_back(bid);
        if (!recipients || shape.attached != attachments)
            return;
        groups[shape].push_back(bid);
        // Some PST writers allocate all leaves of one message as a single
        // run, with the message PC between its tables and external body.
        // A completely covered run with exactly one interior hole can
        // disambiguate equal-sized messages. Never choose a nearest BID.
        uint64_t previous = 0, hole = 0;
        for (auto id : seen) {
            if (bid_is_internal(id))
                continue;
            if (previous && id != previous + 4) {
                if (hole || id != previous + 8)
                    return;
                hole = previous + 4;
            }
            previous = id;
        }
        if (hole && !referenced.contains(hole) && allocated.lookup(hole)) {
            gaps[hole].push_back(bid);
            owner_gap.emplace(bid, hole);
        }
    }

    static bool wanted(uint16_t tag, uint16_t type) {
        switch (tag) {
        case 0x0037:
        case 0x001a:
        case 0x3001:
            return type == 0x1f;
        case 0x0e06:
            return type == 0x40;
        case 0x0001:
        case 0x0e08:
        case 0x0e07:
        case 0x3602:
            return type == 3;
        case 0x0fff:
        case 0x300b:
            return type == 0x102;
        default:
            return false;
        }
    }

    void property_context(NodeHeap& node, uint64_t bid, uint64_t cb) {
        Properties p;
        BthStats stats;
        unsigned streams = 0;
        auto status = read_pc(
            node.header, index.profile, *node.source,
            [&](const PcRecord& r) {
                if (r.value_in_subnode)
                    p.external.push_back(r.value_hnid);
                if (r.prop_id >= 2 && r.prop_id <= 4 && r.prop_type == 0x102)
                    ++streams;
                if (!wanted(r.prop_id, r.prop_type))
                    return true;
                auto v = r.value;
                if (r.value_in_heap) {
                    auto b = node.source->heap(r.value_hnid);
                    if (!b.ok()) {
                        // A callback stop alone leaves read_pc's status OK.
                        stats.stopped_early = true;
                        return false;
                    }
                    v = b.value();
                }
                if (!v.empty() && v.size() <= max_value)
                    p.values.emplace(r.prop_id, Bytes(v.data(), v.data() + v.size()));
                return true;
            },
            stats, failures);
        if (!status.ok() || stats.stopped_early || stats.skipped_records || stats.trailing_bytes)
            return;
        std::sort(p.external.begin(), p.external.end());
        if (streams == 3 && p.number(1).value_or(0) > 0) {
            uint64_t sub = 0;
            if (!p.external.empty()) {
                auto it = values.find(p.external);
                if (it == values.end() || it->second.size() != 1)
                    return;
                sub = it->second.front();
            }
            names.push_back({kNidNameToIdMap, bid, sub, 0});
            return;
        }
        if (auto count = p.number(0x3602); count && *count && !p.get(0x3001).empty()) {
            auto name = p.get(0x3001);
            if (reserve(192 + name.size()))
                folders[{std::move(name), *count}].push_back(bid);
            return;
        }
        auto key = p.key();
        if (!key || key->size < cb)
            return;
        uint32_t nid = 0;
        const auto entry = p.get(0x0fff);
        if (entry.size() == 24 && index.profile == FileProfile::kPst) {
            nid = ByteView(entry.data(), entry.size()).u32(20).value();
            if (nid_type(nid) != kNidTypeNormalMessage)
                return;
        }
        Shape shape{std::move(p.external), key->size - cb, (key->flags & 0x10) != 0};
        auto search = p.get(0x300b);
        if (reserve(512 + key->subject.size() + key->cls.size() + shape.external.size() * 8 +
                    search.size()))
            mails.push_back({std::move(*key), nid, bid, std::move(shape), std::move(search)});
    }

    // The table's index alone is not enough. Each physical row must also
    // contain that same ID. This can identify a detached external matrix
    // even when several tables used the same local HNID.
    void table(NodeHeap& node, uint64_t bid) {
        auto decoded = read_tc(node.header, *node.source);
        if (!decoded.ok())
            return;
        const auto& tc = decoded.value();
        if (!tc.info.hnid_rows)
            return;
        auto has = [&](uint32_t tag) {
            return std::any_of(tc.columns.begin(), tc.columns.end(),
                               [=](auto c) { return c.tag == tag; });
        };
        const bool contents = has(0x0e080003) && has(0x0037001f) && has(0x0e060040);
        const bool hierarchy = has(0x36020003) && has(0x3001001f);
        if ((!contents && !hierarchy) || !has(0x67f20003))
            return;
        std::vector<TcRowId> ids;
        BthStats stats;
        auto walk = walk_tc_row_index(
            tc, index.profile, *node.source,
            [&](const TcRowId& r) {
                if (ids.size() >= util::mailbox_limits::nodes || !reserve(sizeof(TcRowId) * 2))
                    return false;
                ids.push_back(r);
                return true;
            },
            stats, failures);
        if (!walk.ok() || ids.empty() || stats.leaf_records != ids.size() || stats.stopped_early ||
            stats.skipped_records || stats.trailing_bytes)
            return;
        const auto width = tc_row_size(tc.info);
        if (width < 4)
            return;
        auto consistent = [&](ByteView matrix) {
            for (const auto& r : ids) {
                auto key = matrix.u32(width * r.row_index);
                if (!key.ok() || key.value() != r.row_id ||
                    !matrix.in_range(width * r.row_index, width))
                    return false;
            }
            return true;
        };
        const auto m = tc.info.hnid_rows;
        ByteView matrix;
        Bytes copy;
        if (nid_type(m) == kNidTypeLtp) {
            auto candidates = values.find({m});
            if (candidates == values.end() || candidates->second.size() > 256)
                return;
            for (auto sub : candidates->second) {
                const auto data = graphs.at(sub).links.front().bid_data;
                const auto* record = allocated.lookup(data);
                if (!record || bid_is_internal(data) || length(*record) < ids.size() * width)
                    continue;
                if (!reserve(length(*record)))
                    return;
                auto block = blocks.block(data);
                if (!block.ok()) {
                    if (blocks.io_error())
                        return;
                    continue;
                }
                auto plain = read_hn_block(block.value().view, block.value());
                if (!plain.ok() || !consistent(plain.value().bytes()))
                    continue;
                if (!copy.empty())
                    return;
                const auto v = plain.value().bytes();
                copy.assign(v.data(), v.data() + v.size());
            }
            if (copy.empty())
                return;
            matrix = ByteView(copy.data(), copy.size());
        } else {
            auto b = node.source->heap(m);
            if (!b.ok() || !consistent(b.value()))
                return;
            matrix = b.value();
        }
        for (const auto& r : ids) {
            if (cancel && cancel())
                return;
            auto row = matrix.sub(r.row_index * width, width).value();
            Properties p;
            for (const auto& c : tc.columns) {
                const auto tag = static_cast<uint16_t>(c.tag >> 16);
                const auto type = static_cast<uint16_t>(c.tag);
                if (!wanted(tag, type))
                    continue;
                auto cell = tc_column_cell(tc, c, row);
                if (!cell.ok() || !cell.value().exists)
                    continue;
                auto v = cell.value().value;
                if (!prop_type_is_tc_inline(type)) {
                    auto id = v.u32(0);
                    if (!id.ok() || !id.value() || nid_type(id.value()))
                        continue;
                    auto text = node.source->heap(id.value());
                    if (!text.ok())
                        continue;
                    v = text.value();
                }
                if (!v.empty() && v.size() <= max_value)
                    p.values.emplace(tag, Bytes(v.data(), v.data() + v.size()));
            }
            if (contents && nid_type(r.row_id) == kNidTypeNormalMessage) {
                auto key = p.key();
                auto search = p.get(0x300b);
                if (key && reserve(384 + key->subject.size() + key->cls.size() + search.size()))
                    rows[std::move(*key)].push_back({r.row_id, ids.size(), bid, std::move(search)});
            } else if (hierarchy && nid_type(r.row_id) == kNidTypeNormalFolder) {
                const auto count = p.number(0x3602);
                auto name = p.get(0x3001);
                if (count && *count && !name.empty() && reserve(192 + name.size()))
                    folder_rows[{std::move(name), *count}].insert(r.row_id);
            }
        }
    }

    Status scan() {
        const auto& all = allocated.entries_sorted();
        // First collect incoming links. Never mistake a nested attachment
        // or a page of a larger heap for a top-level message.
        size_t done = 0;
        for (bool internal_pass : {true, false}) {
            for (const auto& e : all) {
                if (cancel && cancel())
                    return failed("browse.canceled");
                if (budget.error() || work > util::mailbox_limits::blocks * 4)
                    return failed("recovery.index_limit");
                if (progress && !(done++ % 1024))
                    progress(RecoveryStep::check_blocks, done, 2 * all.size());
                const auto bid = bid_lookup_key(e.bid);
                if (bid_is_internal(bid) != internal_pass ||
                    (!internal_pass && referenced.contains(bid)))
                    continue;
                auto b = blocks.block(bid);
                if (!b.ok()) {
                    if (b.error().kind == util::ErrorKind::kIo)
                        return b.error();
                    continue;
                }
                auto plain = read_hn_block(b.value().view, b.value());
                if (!plain.ok())
                    continue;
                auto view = plain.value().bytes();
                if (internal_pass) {
                    internal(bid, view);
                    continue;
                }
                if (view.size() < 12 || view.data()[2] != 0xec ||
                    (view.data()[3] != kClientSigPc && view.data()[3] != kClientSigTc))
                    continue;
                const auto size = view.size();
                NodeHeap node;
                auto opened = open_node(blocks, index.profile, 0, bid, node, heaps, trees, errors,
                                        nullptr, failures);
                if (blocks.io_error())
                    return *blocks.io_error();
                if (opened != NodeOpen::kOk || !node.page_map_ok || !node.source)
                    continue;
                if (node.header.b_client_sig == kClientSigPc)
                    property_context(node, bid, size);
                else {
                    table(node, bid);
                    if (blocks.io_error())
                        return *blocks.io_error();
                }
            }
            if (internal_pass)
                for (const auto& [bid, g] : graphs) {
                    if (cancel && cancel())
                        return failed("browse.canceled");
                    directory(bid, g);
                }
        }
        if (progress)
            progress(RecoveryStep::check_blocks, 2 * all.size(), 2 * all.size());
        if (budget.error() || mails.size() > util::mailbox_limits::nodes)
            return failed("recovery.index_limit");
        return {};
    }

    Status join(RecoveryCandidates& candidates) {
        const bool supplement = !index.nodes.empty();
        std::map<uint64_t, uint32_t> contents;
        std::set<uint64_t> owned;
        if (supplement) {
            // Existing nodes are authoritative, including hidden and associated
            // items. A detached PC must never alias one of their root blocks.
            if (!reserve(192ull * index.nodes.size()))
                return {};
            for (const auto& n : index.nodes.entries()) {
                if (cancel && cancel())
                    return failed("browse.canceled");
                const auto data = bid_lookup_key(n.bid_data);
                owned.insert(data);
                if (n.bid_sub)
                    owned.insert(bid_lookup_key(n.bid_sub));
                if (nid_type(n.nid) != kNidTypeContentsTable)
                    continue;
                auto parent = index.nodes.sibling(n.nid, kNidTypeNormalFolder);
                if (!parent.ok() || n.nid_parent != parent.value().nid ||
                    !allocated.lookup(parent.value().bid_data))
                    continue;
                if (!contents.emplace(data, n.nid_parent).second)
                    contents[data] = 0;
            }
        }
        // Resolve a nonempty folder only if both a folder PC and a hierarchy
        // row identify it uniquely and only one contents population fits.
        std::map<uint32_t, std::vector<NbtEntry>> by_count;
        for (const auto& [f, ids] : folder_rows) {
            auto it = folders.find(f);
            if (ids.size() == 1 && it != folders.end() && it->second.size() == 1)
                by_count[f.count].push_back({*ids.begin(), it->second.front(), 0, kNidRootFolder});
        }
        if (!supplement && names.size() == 1)
            index.nodes.add(names.front());
        std::map<uint32_t, NbtEntry> picked;
        std::map<uint32_t, size_t> populations;
        std::map<uint64_t, std::set<uint32_t>> listed;
        std::set<uint32_t> conflicting;
        std::map<uint64_t, uint32_t> owner;
        std::set<uint32_t> disputed_parents;
        for (const auto& m : mails) {
            if (cancel && cancel())
                return failed("browse.canceled");
            auto match = rows.find(m.key);
            if (match == rows.end() || match->second.empty())
                continue;
            uint32_t id = 0;
            size_t population = 0;
            bool different_counts = false;
            for (const auto& row : match->second) {
                if (++work > util::mailbox_limits::blocks * 4)
                    return failed("recovery.index_limit");
                if (m.entry && m.entry != row.nid)
                    continue;
                if (!row.search.empty() && row.search != m.search)
                    continue;
                if (id && id != row.nid) {
                    id = 0;
                    ++evidence.ambiguous;
                    break;
                }
                if (id && population != row.count)
                    different_counts = true;
                id = row.nid;
                population = row.count;
            }
            if (!id)
                continue;
            uint32_t parent = 0;
            if (supplement) {
                auto gap = gaps_in_index.upper_bound(id);
                if (!m.entry || m.entry != id || gap == gaps_in_index.begin() ||
                    id >= std::prev(gap)->second || index.nodes.node(id).ok() ||
                    owned.contains(m.data))
                    continue;
                for (const auto& row : match->second) {
                    auto folder = contents.find(row.table);
                    if (row.nid != id || folder == contents.end() || !folder->second ||
                        (!row.search.empty() && row.search != m.search))
                        continue;
                    if (parent && parent != folder->second)
                        disputed_parents.insert(id);
                    parent = folder->second;
                }
                if (!parent || disputed_parents.contains(id))
                    continue;
            }
            uint64_t sub = 0;
            if (m.shape.bytes || m.shape.attached || !m.shape.external.empty()) {
                auto g = groups.find(m.shape);
                if (g != groups.end()) {
                    const auto& options = g->second;
                    auto gap = gaps.find(m.data);
                    if (m.entry && gap != gaps.end() && gap->second.size() == 1 &&
                        std::binary_search(options.begin(), options.end(), gap->second.front()))
                        sub = gap->second.front();
                    else if (options.size() == 1 && (!owner_gap.contains(options.front()) ||
                                                     owner_gap.at(options.front()) == m.data))
                        sub = options.front();
                }
                if (!sub) {
                    ++evidence.ambiguous;
                    continue;
                }
                if (supplement) {
                    // Include nested streams in the ownership check. A new
                    // directory can still point into a surviving message.
                    std::set<uint64_t> seen;
                    uint64_t bytes = 0;
                    if (!measure(sub, seen, bytes) || bytes != m.shape.bytes ||
                        std::any_of(seen.begin(), seen.end(), [&](auto id) {
                            return owned.contains(id) || shared.contains(id);
                        })) {
                        ++evidence.ambiguous;
                        continue;
                    }
                }
                if (auto [it, ok] = owner.emplace(sub, id); !ok) {
                    conflicting.insert(it->second);
                    conflicting.insert(id);
                }
            }
            if (!picked.emplace(id, NbtEntry{id, m.data, sub, parent}).second)
                conflicting.insert(id);
            populations[id] = different_counts ? 0 : population;
            for (const auto& row : match->second)
                if (row.nid == id && (row.search.empty() || row.search == m.search))
                    listed[row.table].insert(id);
        }
        std::map<size_t, size_t> counts;
        for (const auto& [id, n] : populations)
            if (!conflicting.contains(id))
                ++counts[n];
        std::set<uint32_t> corroborated;
        for (const auto& [table, ids] : listed)
            for (const auto id : ids)
                if (populations.at(id) == ids.size())
                    corroborated.insert(id);
        std::set<uint64_t> added;
        for (auto& [id, entry] : picked) {
            if (conflicting.contains(id) || disputed_parents.contains(id)) {
                ++evidence.ambiguous;
                continue;
            }
            auto n = populations.at(id);
            const auto folder = by_count.find(static_cast<uint32_t>(n));
            if (!supplement && counts[n] == n && corroborated.contains(id) &&
                folder != by_count.end() && folder->second.size() == 1) {
                const auto& f = folder->second.front();
                if (added.insert(f.nid).second)
                    index.nodes.add(f);
                entry.nid_parent = static_cast<uint32_t>(f.nid);
            }
            // extract_item needs a folder node. This is an in-memory anchor
            // only. No source folder identity is asserted for these messages.
            if (!entry.nid_parent) {
                if (added.insert(kNidRootFolder).second)
                    index.nodes.add({kNidRootFolder, 0, 0, kNidRootFolder});
                entry.nid_parent = kNidRootFolder;
            }
            index.nodes.add(entry);
            if (supplement)
                candidates.supplemented.insert(id);
            evidence.reconstructed = true;
            ++evidence.detached;
        }
        return {};
    }
};
} // namespace

util::Status recover_orphan_blocks(const util::FileReader& file, LtpReadReport& index,
                                   RecoveryEvidence& evidence, const std::function<bool()>& cancel,
                                   const RecoveryProgress& progress, const MissingLeaves& gaps,
                                   RecoveryCandidates& candidates) {
    BbtIndex allocated;
    const bool supplement = !index.nodes.empty();
    auto retained = retain_allocated(file, index, allocated, cancel);
    if (!retained.ok())
        return retained;
    ndb::BlockReadCounters counters;
    ndb::FailureLog failures(0);
    const Corrections none;
    RecoveryBlocks blocks(file, index.profile, allocated, counters, failures, none);
    Reader reader{index, evidence, blocks, failures, cancel, progress, allocated, gaps};
    auto scanned = reader.scan();
    if (!scanned.ok()) {
        if (supplement && scanned.error().field == "recovery.index_limit")
            return {}; // Resource limits on filling a gap must not hide intact messages.
        return scanned;
    }
    auto joined = reader.join(candidates);
    if (!supplement)
        index.bbt_index = std::move(allocated);
    return joined;
}
} // namespace openmailstudio::ltp
