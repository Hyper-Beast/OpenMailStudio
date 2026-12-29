#include <algorithm>
#include <array>
#include <map>

#include "openmailstudio/ltp/recovery.h"
#include "openmailstudio/util/crc32.h"
#include "openmailstudio/util/mailbox_limits.h"
#include "openmailstudio/util/sig.h"

#include "orphan_blocks.h"

namespace openmailstudio::ltp {
using namespace ndb;
using util::ByteView;

namespace {
enum class Allocation { unknown, free, allocated };
struct Page {
    uint64_t offset;
    Allocation allocation;
    bool reachable = false;
};
struct Choice {
    NbtEntry entry;
    int rank;
    bool tied = false;
    bool conflict = false;
};
} // namespace

// Scan the actual file, including unreferenced extents. The header only selects a
// supported layout. Neither its EOF nor the BBT is needed to locate a block.
util::Result<LtpReadReport> scan_recovery_index(const util::FileReader& file, ByteView header,
                                                RecoveryEvidence& evidence,
                                                RecoveryCandidates& candidates,
                                                const std::function<bool()>& cancel,
                                                const RecoveryProgress& progress) {
    auto error = [](const char* field, uint64_t at = 0) {
        return util::make_error(util::ErrorKind::kUnsupported, field, at);
    };
    auto decoded = decode_header(header);
    if (!decoded.ok())
        return decoded.error();
    LtpReadReport out;
    out.header = decoded.take();
    const auto& h = out.header;
    // The first four bytes are outside both Unicode header CRC ranges.
    // For an explicit deep scan only, test the remaining header independently.
    // Require both exact, signed index roots below before accepting this case.
    const bool lost_magic = h.dw_magic != kDwMagicValue;
    auto layout = h;
    layout.dw_magic = kDwMagicValue;
    auto valid = validate_header_refusals(layout, true);
    if (!valid.ok())
        return valid.error();
    if (h.w_ver != 23 && !(h.w_ver == 36 && h.w_magic_client[1] == 'O'))
        return error("recovery.profile");
    auto crc = verify_header_crcs(header);
    if (!crc.ok())
        return crc.error();
    const bool invalid_crc = !crc.value().partial_ok || !crc.value().full_ok;
    if (lost_magic && (invalid_crc || h.root.ib_file_eof != file.size()))
        return error("HEADER.dwMagic");
    evidence.header_damaged = lost_magic || invalid_crc;
    bool nbt_root = false, bbt_root = false;
    const auto profile = out.profile = h.w_ver == 36 ? FileProfile::kOst : FileProfile::kPst;
    // Collect the same signed index pages as strict repair during the
    // existing physical pass. An optional correction must never rescan
    // the whole mailbox just to rediscover these locations.
    bool collect = evidence.mode == RecoveryMode::deep && !evidence.header_damaged &&
                   h.w_ver == 23 && h.w_magic_client == std::array<uint8_t, 2>{'S', 'M'} &&
                   !h.b_crypt_method && h.root.ib_file_eof == file.size();
    const auto size = page_size(profile), trailer = bt_trailer_offset(profile);
    const auto unit = block_granularity(profile), tail = block_trailer_size(profile);
    const auto overlap = block_max_size(profile);
    constexpr size_t step = 1 << 20;
    std::vector<uint8_t> chunk(step + overlap);
    std::vector<BbtEntry> blocks;
    std::multimap<uint64_t, Page> pages;
    std::vector<uint8_t> bitmap;
    const auto first = amap_first_offset(profile);
    const auto interval = amap_interval(profile);
    if (progress)
        progress(RecoveryStep::locate_pages, 0, file.size());
    for (uint64_t base = 0; base < file.size();) {
        if (cancel && cancel())
            return error("browse.canceled");
        const auto length = std::min<uint64_t>(step, file.size() - base);
        auto* data = chunk.data() + overlap;
        auto io = file.read_at(base, data, length);
        if (!io.ok())
            return io.error();
        for (uint64_t i = 0; i + size <= length; i += size) {
            const auto pos = base + i;
            if (pos < first)
                continue;
            const auto* p = data + i;
            const auto type = p[trailer];
            const auto region = (pos - first) % interval;
            if (!region)
                bitmap.clear();
            if ((type != kPageTypeNBT && type != kPageTypeAMap &&
                 !(type == kPageTypeBBT &&
                   (collect || (lost_magic && pos == h.root.bbt_bref.ib)))) ||
                p[trailer + 1] != type)
                continue;
            auto t =
                decode_page_trailer(ByteView(p + trailer, size - trailer, pos + trailer), profile);
            if (!t.ok() || !t.value().bid || util::crc32(ByteView(p, trailer)) != t.value().dw_crc)
                continue;
            if (type == kPageTypeAMap) {
                if (!region && !t.value().w_sig && t.value().bid == pos)
                    bitmap.assign(p, p + trailer);
                continue;
            }
            if (t.value().w_sig != util::compute_sig(pos, t.value().bid))
                continue;
            if (collect) {
                auto& locations = candidates.repair_pages;
                const auto key = std::make_pair(type, t.value().bid);
                if (!locations.emplace(key, pos).second)
                    locations.at(key) = UINT64_MAX;
                if (locations.size() > util::mailbox_limits::pages) {
                    collect = false;
                    locations.clear();
                }
                if (type == kPageTypeBBT)
                    continue;
            }
            if (lost_magic) {
                const auto& root = type == kPageTypeNBT ? h.root.nbt_bref : h.root.bbt_bref;
                if (pos == root.ib && t.value().bid == root.bid) {
                    auto f = decode_bt_page_footer(ByteView(p, size, pos), profile);
                    if (f.ok() && f.value().c_level <= 16 && f.value().c_ent &&
                        f.value().cb_ent == (f.value().c_level      ? kBtEntrySize
                                             : type == kPageTypeNBT ? kNbtEntrySize
                                                                    : kBbtEntrySize))
                        (type == kPageTypeNBT ? nbt_root : bbt_root) = true;
                }
                if (type == kPageTypeBBT)
                    continue;
            }
            // Both Unicode layouts use eight allocation units per page. Mixed
            // masks are inconclusive. Never use the bitmap to validate payloads.
            Allocation allocation = Allocation::unknown;
            if (region / size < bitmap.size()) {
                const auto mask = bitmap[region / size];
                if (!mask || mask == 255)
                    allocation = mask ? Allocation::allocated : Allocation::free;
            }
            if (pages.size() >= util::mailbox_limits::pages)
                return error("recovery.index_limit", pos);
            pages.emplace(t.value().bid, Page{pos, allocation});
        }
        // [MS-PST] 2.2.2.8.1. Retain a window for blocks spanning chunk boundaries.
        for (uint64_t i = unit; i <= length; i += unit) {
            const auto end = base + i;
            const auto* p = data + i - tail;
            if ((!p[0] && !p[1]) || end <= first)
                continue;
            auto result = decode_block_trailer(ByteView(p, tail, end - tail), profile);
            if (!result.ok())
                continue;
            const auto& t = result.value();
            const auto span = block_footprint(profile, t.cb);
            if (!bid_lookup_key(t.bid) || span > overlap || span > end - first ||
                t.w_sig != util::compute_sig(end - span, t.bid))
                continue;
            if (util::crc32(ByteView(data + i - span, t.cb)) != t.dw_crc) {
                ++evidence.bad_blocks;
                continue;
            }
            if (blocks.size() >= util::mailbox_limits::blocks)
                return error("recovery.index_limit", end);
            blocks.push_back({t.bid, end - span, t.cb, t.ost_uncompressed_cb});
        }
        if (length == step)
            std::copy_n(data + step - overlap, overlap, chunk.data());
        base += length;
        if (progress)
            progress(RecoveryStep::locate_pages, base, file.size());
    }

    // Establish current ownership before considering old copies of a leaf.
    // Duplicate page identifiers cannot establish a unique path from the root.
    struct Ref {
        BRef ref;
        int level;
        uint64_t lo = 0, hi = UINT64_MAX;
    };
    MissingLeaves gaps;
    std::vector<Ref> stack;
    if (lost_magic && !(nbt_root && bbt_root))
        return error("HEADER.dwMagic");
    if (!invalid_crc)
        stack.push_back({h.root.nbt_bref, -1});
    std::vector<uint8_t> bytes(size);
    uint64_t walked = 0;
    if (progress)
        progress(RecoveryStep::walk_pages, 0, pages.size() * 2);
    std::set<uint64_t> visited;
    while (!stack.empty()) {
        if (cancel && cancel())
            return error("browse.canceled");
        const auto [ref, level, lo, hi] = stack.back();
        stack.pop_back();
        if (!visited.insert(ref.bid).second) {
            ++evidence.ambiguous_pages;
            continue;
        }
        auto it = pages.lower_bound(ref.bid);
        if (it == pages.end() || it->first != ref.bid) {
            ++evidence.missing_pages;
            if (level == 0 && lo < hi && ref.bid)
                gaps.emplace(lo, hi);
            continue;
        }
        if (std::next(it) != pages.end() && std::next(it)->first == ref.bid) {
            ++evidence.ambiguous_pages;
            continue;
        }
        auto& page = it->second;
        auto io = file.read_at(page.offset, bytes.data(), size);
        if (!io.ok())
            return io.error();
        ByteView view(bytes.data(), size, page.offset);
        auto f = decode_bt_page_footer(view, profile);
        if (!f.ok() || (level >= 0 && level != f.value().c_level) || f.value().c_level > 16 ||
            f.value().cb_ent != (f.value().c_level ? kBtEntrySize : kNbtEntrySize)) {
            ++evidence.missing_pages;
            continue;
        }
        if (ref.ib != page.offset)
            ++evidence.relocated_pages;
        if (progress && ++walked % 256 == 0)
            progress(RecoveryStep::walk_pages, walked, pages.size() * 2);
        if (!f.value().c_level) {
            page.reachable = true;
            continue;
        }
        auto children = decode_bt_entries(view, f.value());
        if (!children.ok() || children.value().empty()) {
            ++evidence.missing_pages;
            continue;
        }
        if (visited.size() + stack.size() + children.value().size() > util::mailbox_limits::pages)
            return error("recovery.index_limit", page.offset);
        // Only a strictly ordered parent can delimit the missing range. Never
        // discard readable siblings just because a key is unusable for this.
        const auto& branch = children.value();
        bool ordered = lo < hi;
        for (size_t i = 0; i < branch.size(); ++i) {
            auto key = branch[i].bt_key;
            ordered &= key >= lo && key < hi && (!i || branch[i - 1].bt_key < key);
        }
        for (size_t i = 0; i < branch.size(); ++i) {
            const auto& child = branch[i];
            const auto end = i + 1 < branch.size() ? branch[i + 1].bt_key : hi;
            stack.push_back(
                {{child.bid, child.ib}, f.value().c_level - 1, child.bt_key, ordered ? end : 0});
        }
    }
    std::sort(blocks.begin(), blocks.end(), [](const auto& a, const auto& b) {
        return bid_lookup_key(a.bid) < bid_lookup_key(b.bid);
    });
    auto available = [&](uint64_t id) {
        auto key = bid_lookup_key(id);
        auto it = std::lower_bound(blocks.begin(), blocks.end(), key,
                                   [](const BbtEntry& block, uint64_t value) {
                                       return bid_lookup_key(block.bid) < value;
                                   });
        return it != blocks.end() && bid_lookup_key(it->bid) == key &&
               (std::next(it) == blocks.end() || bid_lookup_key(std::next(it)->bid) != key);
    };
    auto intact = [&](const NbtEntry& e) {
        return available(e.bid_data) && (!e.bid_sub || available(e.bid_sub));
    };
    std::map<uint32_t, Choice> nodes;
    walked = pages.size();
    for (const auto& [bid, page] : pages) {
        if (cancel && cancel())
            return error("browse.canceled");
        if (progress && ++walked % 256 == 0)
            progress(RecoveryStep::walk_pages, walked, pages.size() * 2);
        auto io = file.read_at(page.offset, bytes.data(), size);
        if (!io.ok())
            return io.error();
        ByteView view(bytes.data(), size, page.offset);
        auto f = decode_bt_page_footer(view, profile);
        if (!f.ok() || f.value().c_level || f.value().cb_ent != kNbtEntrySize)
            continue;
        auto entries = decode_nbt_entries(view, f.value());
        if (!entries.ok()) {
            if (page.reachable)
                ++evidence.missing_pages;
            continue;
        }
        const int rank = page.reachable                             ? 3
                         : page.allocation == Allocation::allocated ? 2
                         : page.allocation == Allocation::unknown   ? 1
                                                                    : 0;
        for (const auto& e : entries.value()) {
            if (!e.nid || e.nid > UINT32_MAX)
                continue;
            auto [it, added] = nodes.emplace(static_cast<uint32_t>(e.nid), Choice{e, rank});
            if (nodes.size() > util::mailbox_limits::nodes)
                return error("recovery.index_limit", page.offset);
            if (added)
                continue;
            auto& old = it->second;
            const bool differs = old.entry.bid_data != e.bid_data ||
                                 old.entry.bid_sub != e.bid_sub ||
                                 old.entry.nid_parent != e.nid_parent;
            old.conflict |= differs;
            // At equal confidence only an intact direct reference can break a
            // tie. Do not choose by BID magnitude, physical position or date.
            if (rank > old.rank ||
                (rank == old.rank && differs && rank < 3 && intact(e) && !intact(old.entry)))
                old = {e, rank, false, old.conflict};
            else if (rank == old.rank && differs && (rank == 3 || intact(e) == intact(old.entry)))
                old.tied = true;
        }
    }
    const bool complete = !invalid_crc && !evidence.missing_pages && !evidence.ambiguous_pages;
    const bool no_index = nodes.empty() && !lost_magic;
    for (const auto& [nid, choice] : nodes) {
        if (cancel && cancel())
            return error("browse.canceled");
        if (choice.conflict)
            ++evidence.conflicts;
        const bool mail = nid_type(nid) == kNidTypeNormalMessage;
        if (choice.tied) {
            if (mail)
                ++evidence.ambiguous;
            continue;
        }
        if (choice.rank < 3) {
            // Never replace current store metadata (including NameID mappings)
            // with data from a released page.
            if (!mail && (complete || !choice.rank))
                continue;
            if (mail) {
                ++evidence.detached;
                if (complete || !choice.rank)
                    candidates.historical.insert(nid);
                else if (choice.rank == 1)
                    candidates.uncertain.insert(nid);
            }
        }
        out.nodes.add(choice.entry);
    }
    if (progress)
        progress(RecoveryStep::walk_pages, pages.size() * 2, pages.size() * 2);
    pages.clear();
    nodes.clear();
    const uint64_t scanned = blocks.size();
    const bool supplement = evidence.mode == RecoveryMode::deep && !no_index && !gaps.empty() &&
                            profile == FileProfile::kPst && !evidence.header_damaged &&
                            !evidence.ambiguous_pages && !evidence.conflicts &&
                            !evidence.detached && !evidence.ambiguous;
    const bool reconstruct = no_index || supplement;
    const uint64_t checks = reconstruct ? scanned * 3 : scanned;
    if (progress)
        progress(RecoveryStep::check_blocks, 0, checks);
    size_t kept = 0;
    size_t checkpoint = 0;
    for (size_t i = 0; i < blocks.size();) {
        if (i >= checkpoint) {
            checkpoint = i + 4096;
            if (cancel && cancel())
                return error("browse.canceled");
            if (progress)
                progress(RecoveryStep::check_blocks, i, checks);
        }
        const auto start = i++;
        while (i < blocks.size() &&
               bid_lookup_key(blocks[i].bid) == bid_lookup_key(blocks[start].bid))
            ++i;
        if (i != start + 1)
            ++evidence.bad_blocks;
        else
            blocks[kept++] = blocks[start];
    }
    if (progress)
        progress(RecoveryStep::check_blocks, scanned, checks);
    blocks.resize(kept);
    evidence.scanned_blocks = kept;
    out.bbt_index = BbtIndex::from_entries(std::move(blocks), h.b_crypt_method == 1, true);
    if (reconstruct && kept) {
        auto status = recover_orphan_blocks(
            file, out, evidence, cancel,
            [&](RecoveryStep phase, uint64_t done, uint64_t total) {
                if (progress)
                    progress(phase, scanned + (total ? (checks - scanned) * done / total : 0),
                             checks);
            },
            gaps, candidates);
        if (!status.ok())
            return status.error();
    }
    return out;
}
} // namespace openmailstudio::ltp
