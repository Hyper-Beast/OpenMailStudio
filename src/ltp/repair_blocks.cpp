#include "openmailstudio/ltp/repair_blocks.h"

#include <algorithm>
#include <bit>
#include <set>

#include "openmailstudio/ltp/pc.h"
#include "openmailstudio/ltp/tc.h"
#include "openmailstudio/util/crc32.h"

#include "active_index.h"
#include "orphan_blocks.h"

namespace openmailstudio::ltp {
using namespace ndb;
using util::ByteView;
using util::Result;
using util::Status;

void Correction::compact() {
    if (at == UINT16_MAX)
        return;
    length = static_cast<uint16_t>(bytes.size());
    replacement = bytes.at(at);
    checksum = util::crc32(ByteView(bytes.data(), bytes.size()));
    std::vector<uint8_t>().swap(bytes);
}

Result<BlockBytes> RecoveryBlocks::block(uint64_t bid) {
    if (!corrections_.empty()) {
        auto it = corrections_.find(bid_lookup_key(bid));
        if (it != corrections_.end()) {
            const auto& c = it->second;
            // During inspection we still have the tentative bytes. Published
            // single-byte edits are replayed on the pinned input and rechecked.
            if (c.length) {
                scratch_.resize(c.length);
                auto read = input_.read_at(c.offset, scratch_.data(), c.length);
                if (!read.ok()) {
                    if (!io_error_ && read.error().kind == util::ErrorKind::kIo)
                        io_error_ = read.error();
                    return read.error();
                }
                scratch_.at(c.at) = c.replacement;
                ByteView view(scratch_.data(), scratch_.size(), c.offset);
                if (util::crc32(view) != c.checksum)
                    return util::make_error(util::ErrorKind::kBadField, "recovery.block_changed",
                                            c.offset);
                return BlockBytes{view, bid_is_internal(bid)};
            }
            return BlockBytes{ByteView(c.bytes.data(), c.bytes.size(), c.offset),
                              bid_is_internal(bid)};
        }
    }
    auto result = FileBlockSource::block(bid);
    if (!result.ok() && !io_error_ && result.error().kind == util::ErrorKind::kIo)
        io_error_ = result.error();
    return result;
}

namespace {
constexpr auto pst = FileProfile::kPst;
using Proposal = std::optional<Correction>;
using Links = std::vector<SlEntry>;

// Only flat Unicode leaf directories can be inferred. Reject duplicate,
// unordered or truncated entries, including a nonzero upper half of a local NID.
bool directory(ByteView b, Links& links) {
    auto header = decode_subnode_block_header(b);
    if (!header.ok() || header.value().c_level || !header.value().c_ent)
        return false;
    const auto& h = header.value();
    for (size_t i = 0; i < h.c_ent; ++i) {
        auto raw = b.sub(h.entries_ib + i * h.entry_size, h.entry_size);
        if (!raw.ok())
            return false;
        auto entry = decode_sl_entry(raw.value());
        if (!entry.ok())
            return false;
        auto e = entry.take();
        e.bid_data = bid_lookup_key(e.bid_data);
        e.bid_sub = bid_lookup_key(e.bid_sub);
        if (!e.nid || e.nid > UINT32_MAX || !e.bid_data ||
            (!links.empty() && links.back().nid >= e.nid))
            return false;
        links.push_back(e);
    }
    return true;
}

// Dense slots in the existing sorted index, followed by the (usually very
// few) damaged entries. Never use a possibly sparse 64-bit BID as an offset.
const BbtEntry* locate(const BbtIndex& scanned, const BbtIndex& missing, uint64_t bid,
                       size_t& slot) {
    if (auto e = scanned.lookup(bid)) {
        slot = static_cast<size_t>(e - scanned.entries_sorted().data());
        return e;
    }
    if (auto e = missing.lookup(bid)) {
        slot = scanned.entries() + static_cast<size_t>(e - missing.entries_sorted().data());
        return e;
    }
    return nullptr;
}
} // namespace

const BbtEntry* RepairIndex::exclusive(uint64_t bid, bool orphan) const {
    if (!ready_ || !bid || orphan != (bid == orphan_data_ || bid == orphan_sub_))
        return nullptr;
    size_t slot;
    auto entry = locate(*scanned_, missing_, bid, slot);
    return entry && exclusive_[slot] ? entry : nullptr;
}

Status RepairIndex::prepare(const util::FileReader& file, RecoveryPages pages,
                            const LtpReadReport& index, const std::function<bool()>& cancel) {
    attempted_ = true;
    if (pages.empty() || index.profile != pst || index.header.b_crypt_method ||
        index.header.w_ver != 23 || index.header.root.ib_file_eof != file.size())
        return {};
    const auto& scanned = index.bbt_index;
    const auto& entries = scanned.entries_sorted();
    // Decrement the declared cRef for each incoming edge. Zero means an
    // inactive carved extent. Only one bit per slot survives verification.
    std::vector<uint16_t> remaining(entries.size());
    std::vector<BbtEntry> missing;
    AMapRegion region;
    uint64_t last_nid = 0, last_bid = 0, nodes = 0;
    size_t cursor = 0;
    auto reject = [] {
        return util::make_error(util::ErrorKind::kBadField, "recovery.ownership", 0);
    };
    auto node = [&](const NbtEntry& entry) -> Status {
        auto n = index.nodes.node(entry.nid);
        if (entry.nid <= last_nid || !n.ok() || n.value().bid_data != entry.bid_data ||
            n.value().bid_sub != entry.bid_sub || n.value().nid_parent != entry.nid_parent)
            return reject();
        last_nid = entry.nid;
        ++nodes;
        return {};
    };
    auto block = [&](const BbtEntry& entry) -> Status {
        const auto id = bid_lookup_key(entry.bid);
        if (id <= last_bid || entry.c_ref < 2 || !entry.cb || entry.ib % block_granularity(pst) ||
            block_footprint(pst, entry.cb) > block_max_size(pst))
            return reject();
        last_bid = id;
        auto live = allocated_extent(file, pst, entry, region);
        if (!live.ok())
            return live.error();
        if (!live.value())
            return reject();
        while (cursor < entries.size() && bid_lookup_key(entries[cursor].bid) < id)
            ++cursor;
        if (cursor == entries.size() || bid_lookup_key(entries[cursor].bid) != id) {
            if (bid_is_internal(id))
                return reject();
            missing.push_back(entry);
        } else {
            const auto& e = entries[cursor];
            if (e.cb != entry.cb || e.ib != entry.ib)
                return reject();
            remaining[cursor++] = entry.c_ref;
        }
        return {};
    };
    RecoveryEvidence check;
    auto result = walk_recovery_pages(file, index, pages, check, cancel, {}, node, block);
    pages.clear();
    if (!result.ok()) {
        if (result.error().kind == util::ErrorKind::kIo ||
            result.error().field == "browse.canceled")
            return result.error();
        return {};
    }
    if (check.missing_pages || check.ambiguous_pages || check.ambiguous || check.bad_blocks ||
        nodes != index.nodes.size())
        return {};
    auto damaged = BbtIndex::from_entries(std::move(missing), false, true);
    remaining.resize(entries.size() + damaged.entries());
    for (size_t i = 0; i < damaged.entries(); ++i)
        remaining[entries.size() + i] = damaged.entries_sorted()[i].c_ref;
    std::vector<bool> single(remaining.size());
    for (size_t i = 0; i < remaining.size(); ++i)
        single[i] = remaining[i] == 2;
    auto add = [&](uint64_t bid) {
        if (!bid)
            return true;
        size_t slot;
        if (!locate(scanned, damaged, bid, slot) || remaining[slot] < 2)
            return false;
        --remaining[slot];
        return true;
    };
    for (const auto& entry : index.nodes.entries()) {
        if (cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        if (!add(entry.bid_data) || !add(entry.bid_sub))
            return {};
    }
    // Count actual incoming edges. A stale cRef alone cannot establish that a
    // payload is exclusively owned, or that a detached subtree is unclaimed.
    BlockReadCounters counts;
    FailureLog errors(0);
    FileBlockSource blocks(file, pst, scanned, counts, errors);
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        if (!(i % 1024) && cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        if (!remaining[i] || !bid_is_internal(entry.bid))
            continue;
        auto raw = blocks.block(entry.bid);
        if (!raw.ok()) {
            if (raw.error().kind == util::ErrorKind::kIo)
                return raw.error();
            return {};
        }
        auto b = raw.value().view;
        if (auto jump = decode_block_jump_table(b); jump.ok()) {
            for (auto id : jump.value().bids)
                if (!add(id))
                    return {};
        } else {
            Links links;
            if (!directory(b, links))
                return {};
            for (const auto& e : links)
                if (!add(e.bid_data) || !add(e.bid_sub))
                    return {};
        }
    }
    if (errors.total())
        return {};
    for (size_t i = 0; i < remaining.size(); ++i) {
        if (!(i % 4096) && cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        if (remaining[i] <= 1)
            continue;
        const auto& e =
            i < entries.size() ? entries[i] : damaged.entries_sorted()[i - entries.size()];
        const auto bid = bid_lookup_key(e.bid);
        auto& orphan = bid_is_internal(bid) ? orphan_sub_ : orphan_data_;
        if (orphan || !single[i])
            return {};
        orphan = bid;
    }
    ready_ = (orphan_data_ == 0) == (orphan_sub_ == 0);
    if (ready_) {
        scanned_ = &scanned;
        missing_ = std::move(damaged);
        exclusive_ = std::move(single);
    }
    return {};
}

namespace {
// [MS-PST] 5.3. For the reflected CRC, a flipped last bit contributes
// kCrc32Polynomial. Advance this difference once for each earlier bit.
// Require exactly one possible bit and an exact recheck with the stored CRC.
// CRC cannot exclude every multi-bit error. Always label a result as inferred.
bool correct_bit(std::vector<uint8_t>& data, uint32_t expected, bool message_header,
                 uint16_t& at) {
    auto checksum = [&] { return util::crc32(ByteView(data.data(), data.size())); };
    const uint32_t difference = expected ^ checksum();
    if (!difference || std::has_single_bit(difference))
        return false; // a damaged trailer CRC is also possible
    uint32_t effect = util::kCrc32Polynomial;
    std::optional<size_t> bit;
    for (size_t i = data.size() * 8; i-- > 0;) {
        if (effect == difference) {
            if (bit)
                return false;
            bit = i;
        }
        effect = (effect >> 1) ^ ((effect & 1) ? util::kCrc32Polynomial : 0);
    }
    if (!bit || (message_header && *bit / 8 != 3))
        return false;
    at = static_cast<uint16_t>(*bit / 8);
    data[at] ^= static_cast<uint8_t>(1u << (*bit % 8));
    return checksum() == expected &&
           (!message_header || (data[2] == 0xec && data[3] == kClientSigPc));
}

struct AttachmentRow {
    uint32_t nid = 0, size = 0, position = 0;
};

struct Inspect {
    const util::FileReader& file;
    const LtpReadReport& index;
    const RepairIndex& active;
    const std::function<bool()>& cancel;
    BlockReadCounters counts;
    FailureLog failures{0};
    Corrections changes;
    RecoveryBlocks blocks{file, index, counts, failures, changes};
    std::optional<util::DataError> error;
    std::set<uint64_t> seen;
    uint64_t bytes = 0;

    // Each attempt may replace exactly one block. Every other block must
    // survive the ordinary reader. Shared extents are never patched.
    bool change(uint64_t bid, bool bit, bool message_header = false) {
        const auto* e = active.exclusive(bid);
        if (!changes.empty() || !e || (index.bbt_index.lookup(bid) != nullptr) == bit ||
            (bit && bid_is_internal(bid)))
            return false;
        BlockReadCounters c;
        FailureLog log(0);
        auto raw = read_indexed_block(file, pst, *e, false, c, log);
        if (!raw.ok()) {
            if (raw.error().kind == util::ErrorKind::kIo)
                error = raw.error();
            return false;
        }
        if (c.crc_failed != unsigned(bit) || log.total() != unsigned(bit))
            return false;
        auto block = raw.take();
        auto& data = block.data;
        uint16_t at = UINT16_MAX;
        if (bit) {
            constexpr auto tail = block_trailer_size(pst);
            std::array<uint8_t, tail> trailer{};
            const auto offset = e->ib + block.footprint - tail;
            auto io = file.read_at(offset, trailer.data(), tail);
            if (!io.ok()) {
                error = io.error();
                return false;
            }
            auto t = decode_block_trailer(ByteView(trailer.data(), tail, offset), pst);
            if (!t.ok() || !correct_bit(data, t.value().dw_crc, message_header, at))
                return false;
        }
        changes.emplace(bid, Correction{bid, e->ib, std::move(data), bit, at});
        return true;
    }
    bool take(uint64_t bid, bool orphan = false) {
        const auto* e = active.exclusive(bid, orphan);
        if (!e || seen.size() >= data_tree_max_blocks(pst) || !seen.insert(bid).second ||
            (cancel && cancel()))
            return false;
        if (!bid_is_internal(bid))
            bytes += e->cb;
        return true;
    }
    bool links(uint64_t bid, Links& out, bool orphan = false) {
        if (!bid_is_internal(bid) || !take(bid, orphan))
            return false;
        auto block = blocks.block(bid);
        return block.ok() && directory(block.value().view, out);
    }
    // [MS-PST] 2.2.2.8.3.2. A subnode can be a single external block, an
    // XBLOCK or an XXBLOCK. Reconcile every subtotal before accepting a leaf.
    bool stream(uint64_t bid, bool payload, bool under_xx = false) {
        const auto start = bytes;
        if (!take(bid))
            return false;
        if (!bid_is_internal(bid))
            return !under_xx && (index.bbt_index.lookup(bid) || (payload && change(bid, true)));
        auto b = blocks.block(bid);
        if (!b.ok()) {
            if (b.error().kind == util::ErrorKind::kIo)
                error = b.error();
            return false;
        }
        auto tree = decode_block_jump_table(b.value().view);
        if (!tree.ok() || (under_xx && tree.value().c_level != kJumpTableLevelXblock))
            return false;
        const bool xx = tree.value().c_level == kJumpTableLevelXxblock;
        for (auto raw : tree.value().bids) {
            auto child = bid_lookup_key(raw);
            if (bid_is_internal(child) != xx || !stream(child, payload, xx))
                return false;
        }
        return bytes - start == tree.value().lcb_total;
    }

    bool heap(uint64_t bid, NodeHeap& node, uint8_t signature) {
        if (bid_is_internal(bid))
            return false;
        LtpHeapCounters heaps;
        DataTreeCounters trees;
        std::map<std::string, uint64_t> errors;
        return open_node(blocks, pst, 0, bid, node, heaps, trees, errors, nullptr, failures) ==
                   NodeOpen::kOk &&
               node.source && node.page_map_ok && node.header.b_client_sig == signature;
    }

    static bool valid(const BthStats& stats) {
        return !stats.stopped_early && !stats.skipped_records && !stats.trailing_bytes;
    }

    // Match the embedded EntryID against the current NBT and the folder
    // contents index (checked by the caller), never just a subject line.
    bool message(uint64_t bid, uint32_t nid, uint32_t& size, bool& attached) {
        if (!take(bid) || (!index.bbt_index.lookup(bid) && !change(bid, true, true)))
            return false;
        NodeHeap node;
        if (!heap(bid, node, kClientSigPc))
            return false;
        bool matches = false, normal = false;
        BthStats stats;
        auto status = read_pc(
            node.header, pst, *node.source,
            [&](const PcRecord& r) {
                if (r.prop_id == 0x0fff && r.prop_type == 0x102 && r.value_in_heap) {
                    auto id = node.source->heap(r.value_hnid);
                    matches =
                        id.ok() && id.value().size() == 24 && id.value().u32(20).value() == nid;
                }
                if (r.prop_id == 0x0e08 && r.prop_type == 3)
                    size = r.value_hnid;
                if (r.prop_id == 0x0e07 && r.prop_type == 3) {
                    normal = !(r.value_hnid & 0x40);
                    attached = (r.value_hnid & 0x10) != 0;
                }
                return true;
            },
            stats, failures);
        return status.ok() && valid(stats) && matches && size && normal;
    }

    // [MS-PST] 2.3.4.3-4, 2.4.6.2. Match the RowIndex to the actual row
    // and its subnode ID. Neither row order nor the attachment name is a key.
    using Rows = std::map<uint32_t, AttachmentRow>;
    bool table(uint64_t bid, Rows& rows) {
        NodeHeap node;
        if (!heap(bid, node, kClientSigTc))
            return false;
        auto decoded = read_tc(node.header, *node.source);
        if (!decoded.ok())
            return false;
        const auto& tc = decoded.value();
        const auto width = tc_row_size(tc.info);
        if (!width || !tc.info.hnid_rows || nid_type(tc.info.hnid_rows))
            return false;
        auto matrix = node.source->heap(tc.info.hnid_rows);
        if (!matrix.ok() || matrix.value().empty() || matrix.value().size() % width)
            return false;
        const auto count = matrix.value().size() / width;
        std::set<uint32_t> positions;
        BthStats stats;
        auto walk = walk_tc_row_index(
            tc, pst, *node.source,
            [&](const TcRowId& r) {
                if (r.row_index >= count || nid_type(r.row_id) != kNidTypeAttachment ||
                    !positions.insert(r.row_index).second)
                    return false;
                const auto slice = matrix.value().sub(uint64_t(r.row_index) * width, width);
                AttachmentRow row{r.row_id};
                return slice.ok() && read_row(tc, slice.value(), row) &&
                       rows.emplace(r.row_id, row).second;
            },
            stats, failures);
        return walk.ok() && valid(stats) && stats.leaf_records == count && rows.size() == count &&
               positions.size() == count;
    }
    static bool read_row(const auto& tc, ByteView slice, AttachmentRow& row) {
        std::map<uint32_t, uint32_t> cells;
        for (const auto& col : tc.columns) {
            if (static_cast<uint16_t>(col.tag) != 3)
                continue;
            auto cell = tc_column_cell(tc, col, slice);
            if (!cell.ok())
                return false;
            if (cell.value().exists) {
                auto value = cell.value().value.u32(0);
                if (!value.ok() || !cells.emplace(col.tag, value.value()).second)
                    return false;
            }
        }
        if (cells[0x67f20003] != row.nid || cells[0x37050003] != 1 || !cells[0x0e200003] ||
            !cells.contains(0x370b0003))
            return false;
        row.size = cells.at(0x0e200003);
        row.position = cells.at(0x370b0003);
        return true;
    }

    // Require a single by-value stream. Account for every stored property
    // byte in PidTagAttachSize and every leaf in PidTagMessageSize.
    bool attachment(const SlEntry& e, const AttachmentRow& row, bool orphan) {
        Links data;
        if (!take(e.bid_data, orphan) || (orphan && !e.bid_sub))
            return false;
        if (e.bid_sub && (!links(e.bid_sub, data, orphan) || data.size() != 1 ||
                           data.front().bid_sub || nid_type(data.front().nid) != kNidTypeLtp))
            return false;
        NodeHeap node;
        if (!heap(e.bid_data, node, kClientSigPc))
            return false;
        BthStats stats;
        bool named = false, found = false;
        uint64_t offset = 0, property_bytes = 0;
        std::map<uint16_t, uint32_t> numbers;
        // read_pc treats a callback stop as success. Even a rejected final
        // property invalidates the byte and ownership checks for this PC.
        auto reject = [&] {
            stats.stopped_early = true;
            return false;
        };
        auto status = read_pc(
            node.header, pst, *node.source,
            [&](const PcRecord& r) {
                if (r.prop_id == 0x3700 || r.prop_id == 0x3701) {
                    if (found || r.prop_type != 0x102)
                        return reject();
                    found = true;
                    // Small, intact siblings can be heap-resident. Never
                    // reinterpret a heap value as a missing external stream.
                    if (data.empty()) {
                        if (!r.value_in_heap || r.prop_id != 0x3701)
                            return reject();
                        auto v = node.source->heap(r.value_hnid);
                        if (!v.ok() || v.value().empty())
                            return reject();
                        property_bytes += v.value().size();
                        return true;
                    }
                    if (!r.value_in_subnode || r.value_hnid != data.front().nid)
                        return reject();
                    if (r.prop_id == 0x3700)
                        offset = r.offset;
                    return true;
                }
                if (r.prop_type == 3 && r.value_inline) {
                    property_bytes += 4;
                    if (!numbers.emplace(r.prop_id, r.value_hnid).second)
                        return reject();
                    return true;
                }
                if (!r.value_in_heap)
                    return reject();
                auto v = node.source->heap(r.value_hnid);
                if (!v.ok())
                    return reject();
                property_bytes += v.value().size();
                if (r.prop_id == 0x3707 && r.prop_type == 0x1f && !v.value().empty())
                    named = true;
                return true;
            },
            stats, failures);
        if (!status.ok() || !valid(stats) || !named || !found || numbers[0x3705] != 1 ||
            numbers[0x0e20] != row.size || !numbers.contains(0x370b) ||
            numbers[0x370b] != row.position)
            return false;
        const auto start = bytes;
        if ((!data.empty() && !stream(data.front().bid_data, true)) ||
            bytes - start + property_bytes != row.size)
            return false;
        if (offset) {
            // [MS-PST] 2.4.6.2.1. Only restore the low bit of the property
            // identifier for the sole external binary field. No empty stream
            // or alternative legal field is substituted for missing data.
            if (orphan || !change(e.bid_data, false))
                return false;
            auto& c = changes.begin()->second;
            const auto pos = offset - c.offset;
            if (pos >= c.bytes.size() || c.bytes.size() - pos < 8 || c.bytes[pos] != 0 ||
                c.bytes[pos + 1] != 0x37)
                return false;
            c.at = static_cast<uint16_t>(pos);
            c.bytes[pos] = 1;
        }
        return true;
    }

    // A long physical run often crosses AMaps ([MS-PST] 2.2.2.7.2-5).
    // Allow only the unusable, unallocated tail of the previous region
    // followed by checked map pages. Never jump over another data extent.
    bool adjacent(const BbtEntry& previous, const BbtEntry& next) {
        const auto end = previous.ib + block_footprint(pst, previous.cb);
        if (end == next.ib)
            return true;
        constexpr auto page = page_size(pst), interval = amap_interval(pst);
        constexpr auto first = amap_first_offset(pst), unit = block_granularity(pst);
        const auto start = previous.ib - (previous.ib - first) % interval;
        const auto boundary = start + interval;
        if (end > boundary || boundary - end >= block_footprint(pst, next.cb) ||
            next.ib < boundary + page || next.ib > boundary + 4 * page ||
            (next.ib - boundary) % page)
            return false;
        FailureLog log(0);
        auto region = read_amap_region(file, pst, start, log);
        if (!region.ok()) {
            if (region.error().kind == util::ErrorKind::kIo)
                error = region.error();
            return false;
        }
        // The active-index pass has already checked both AMaps on this
        // pinned file and the full extents of both adjacent blocks.
        if (log.total() || region.value().data_bytes * 8 < interval / unit)
            return false;
        for (auto pos = end; pos < boundary; pos += unit)
            if (amap_bit_set(region.value().bytes.data(), (pos - start) / unit,
                             AMapBitOrder::kMostSignificantFirst))
                return false;
        std::set<uint8_t> types;
        for (auto pos = boundary + page; pos < next.ib; pos += page) {
            std::array<uint8_t, page> buf{};
            auto io = file.read_at(pos, buf.data(), buf.size());
            if (!io.ok()) {
                error = io.error();
                return false;
            }
            constexpr auto bytes_before_trailer = bt_trailer_offset(pst);
            auto t = decode_page_trailer(ByteView(buf.data() + bytes_before_trailer,
                                                  page - bytes_before_trailer,
                                                  pos + bytes_before_trailer),
                                         pst);
            if (!t.ok() || t.value().bid != pos || t.value().w_sig ||
                t.value().ptype != t.value().ptype_repeat ||
                t.value().dw_crc != util::crc32(ByteView(buf.data(), bytes_before_trailer)))
                return false;
            const auto type = t.value().ptype;
            if ((type != kPageTypePMap && type != kPageTypeFMap && type != kPageTypeFPMap) ||
                !types.insert(type).second)
                return false;
        }
        return true;
    }

    bool relink(uint64_t bid, const Links& links, const SlEntry& missing) {
        // Require the detached PC and payload to complete a single physical
        // run of consecutive external BIDs. Proximity alone has no weight.
        const BbtEntry* previous = nullptr;
        for (auto id : seen) {
            if (bid_is_internal(id))
                continue;
            auto current = index.bbt_index.lookup(id);
            if (!current)
                return false;
            if (previous &&
                (id != bid_lookup_key(previous->bid) + 4 || !adjacent(*previous, *current)))
                return false;
            previous = current;
        }
        if (!change(bid, false))
            return false;
        auto& b = changes.begin()->second.bytes;
        // [MS-PST] 2.2.2.8.3.3.1.1-2. There must be room for exactly one
        // zeroed Unicode SLENTRY in the existing SLBLOCK.
        const auto count = links.size() + 1;
        if (b.size() != 8 + 24 * count ||
            !std::all_of(b.end() - 24, b.end(), [](uint8_t v) { return v == 0; }))
            return false;
        size_t pos = 8;
        for (const auto& link : links)
            if (link.nid < missing.nid)
                pos += 24;
        std::move_backward(b.begin() + pos, b.end() - 24, b.end());
        for (uint64_t v : {missing.nid, missing.bid_data, missing.bid_sub})
            for (unsigned i = 0; i < 8; ++i)
                b[pos++] = static_cast<uint8_t>(v >> (8 * i));
        b[2] = static_cast<uint8_t>(count);
        b[3] = static_cast<uint8_t>(count >> 8);
        return true;
    }

    bool inspect(const NodeRef& node, uint64_t orphan_data, uint64_t orphan_sub) {
        const auto sub = bid_lookup_key(node.bid_sub);
        uint32_t size = 0;
        Links children;
        bool attached = false;
        if (!message(bid_lookup_key(node.bid_data), static_cast<uint32_t>(node.nid), size,
                     attached) || (sub && !links(sub, children)))
            return false;
        Rows rows;
        for (const auto& e : children) {
            if (nid_type(e.nid) == kNidTypeAttachment)
                continue;
            if (e.bid_sub || !stream(e.bid_data, false))
                return false;
            if (e.nid == 0x671 && !table(e.bid_data, rows))
                return false;
        }
        if (attached != !rows.empty())
            return false;
        for (const auto& e : children) {
            if (nid_type(e.nid) != kNidTypeAttachment)
                continue;
            auto row = rows.find(static_cast<uint32_t>(e.nid));
            if (row == rows.end() || !attachment(e, row->second, false))
                return false;
            rows.erase(row);
        }
        if (!rows.empty()) {
            if (rows.size() != 1 || !orphan_data || !orphan_sub || !changes.empty())
                return false;
            const auto& row = rows.begin()->second;
            SlEntry missing{row.nid, orphan_data, orphan_sub};
            if (!attachment(missing, row, true) || bytes != size || !relink(sub, children, missing))
                return false;
        }
        return bytes == size && changes.size() == 1 && !failures.total();
    }
};
} // namespace

Result<Proposal> RepairIndex::propose(const util::FileReader& file, RecoveryPages& pages,
                                      const LtpReadReport& index, uint32_t nid,
                                      const std::function<bool()>& cancel) {
    if (!attempted_) {
        auto status = prepare(file, std::move(pages), index, cancel);
        if (!status.ok())
            return status.error();
    }
    if (!ready_)
        return Proposal{};
    auto node = index.nodes.node(nid);
    if (!node.ok())
        return Proposal{};
    Inspect inspect{file, index, *this, cancel};
    if (inspect.inspect(node.value(), orphan_data_, orphan_sub_)) {
        auto& correction = inspect.changes.begin()->second;
        correction.compact();
        return Proposal{std::move(correction)};
    }
    if (inspect.error)
        return *inspect.error;
    if (inspect.blocks.io_error())
        return *inspect.blocks.io_error();
    if (cancel && cancel())
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    return Proposal{};
}
} // namespace openmailstudio::ltp
